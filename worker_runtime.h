#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>

extern char **environ;

typedef struct WorkerProcess WorkerProcess;
struct WorkerProcess {
    WorkerProcess *next;
    int64_t id, state;
    pid_t pid;
    int socket;
    int pending, exit_status;
};

static WorkerProcess *worker_processes;
static int64_t next_worker_id;
static int worker_cleanup_registered;
static const char worker_ready[] = "NORN-WORKER-1\n";
enum { WORKER_INTEGER_PENDING = 1, WORKER_TEXT_PENDING = 2, WORKER_TEXT_LIMIT = 65536 };

/* Cache the exit status without discarding a reply already in the socket. */
static int worker_observe(WorkerProcess *worker) {
    if (worker->pid == 0) return 0;
    int status;
    pid_t result;
    do {
        result = waitpid(worker->pid, &status, WNOHANG);
    } while (result < 0 && errno == EINTR);
    if (result < 0) return errno;
    if (result > 0 && (WIFEXITED(status) || WIFSIGNALED(status))) {
        worker->exit_status = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        worker->pid = 0;
    }
    return 0;
}

static void worker_stop(WorkerProcess *worker) {
    close(worker->socket);
    if (worker->pid == 0) return;
    const struct timespec delay = {0, 10000000};
    for (int attempt = 0; attempt < 10; ++attempt) {
        pid_t status = waitpid(worker->pid, NULL, WNOHANG);
        if (status == worker->pid || (status < 0 && errno != EINTR)) return;
        nanosleep(&delay, NULL);
    }
    kill(worker->pid, SIGKILL);
    while (waitpid(worker->pid, NULL, 0) < 0 && errno == EINTR) {}
}

static void worker_remove(WorkerProcess **slot) {
    WorkerProcess *worker = *slot;
    *slot = worker->next;
    worker_stop(worker);
    free(worker);
}

static void close_worker_processes(void) {
    while (worker_processes) worker_remove(&worker_processes);
}

static int worker_write(int fd, const char *text, size_t length) {
    while (length) {
        ssize_t count = write(fd, text, length);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return count < 0 ? errno : EPIPE;
        text += count;
        length -= (size_t)count;
    }
    return 0;
}

static int64_t worker_milliseconds(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int worker_line(int fd, char *line, size_t capacity, size_t *length, int timeout_ms,
                       int chunked) {
    int64_t start = worker_milliseconds();
    if (start < 0) return errno;
    *length = 0;
    while (*length < capacity) {
        int64_t now = worker_milliseconds();
        if (now < 0) return errno;
        int64_t remaining = start + timeout_ms - now;
        if (remaining <= 0) return ETIMEDOUT;
        struct pollfd input = {fd, POLLIN, 0};
        int ready = poll(&input, 1, (int)remaining);
        if (ready == 0) return ETIMEDOUT;
        if (ready < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        char *start_of_chunk = line + *length;
        ssize_t count = read(fd, start_of_chunk, chunked ? capacity - *length : 1);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) return count < 0 ? errno : EPIPE;
        *length += (size_t)count;
        const char *newline = memchr(start_of_chunk, '\n', (size_t)count);
        if (newline) return newline == line + *length - 1 ? 0 : EPROTO;
    }
    return EPROTO;
}

static int worker_text_write(int fd, const char *text) {
    size_t count = strlen(text);
    if (count > WORKER_TEXT_LIMIT) return EMSGSIZE;
    if (memchr(text, '\n', count)) return EINVAL;
    int64_t start = worker_milliseconds();
    if (start < 0) return errno;
    for (size_t sent = 0; sent <= count;) {
        int64_t now = worker_milliseconds();
        if (now < 0) return errno;
        int64_t remaining = start + 5000 - now;
        if (remaining <= 0) return ETIMEDOUT;
        struct pollfd output = {fd, POLLOUT, 0};
        int ready = poll(&output, 1, (int)remaining);
        if (ready < 0 && errno == EINTR) continue;
        if (ready <= 0) return ready == 0 ? ETIMEDOUT : errno;
        ssize_t written = send(fd, sent == count ? "\n" : text + sent,
                               sent == count ? 1 : count - sent, MSG_DONTWAIT);
        if (written < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (written <= 0) return written == 0 ? EPIPE : errno;
        sent += (size_t)written;
    }
    return 0;
}

static int worker_text_stdout(const char *text) {
    int type;
    socklen_t size = sizeof(type);
    if (getsockopt(STDOUT_FILENO, SOL_SOCKET, SO_TYPE, &type, &size) == 0)
        return worker_text_write(STDOUT_FILENO, text);
    if (errno != ENOTSOCK) return errno;
    size_t count = strlen(text);
    if (count > WORKER_TEXT_LIMIT) return EMSGSIZE;
    if (memchr(text, '\n', count)) return EINVAL;
    int code = worker_write(STDOUT_FILENO, text, count);
    return code ? code : worker_write(STDOUT_FILENO, "\n", 1);
}

static int worker_spawn(WorkerProcess *worker, const char *path) {
    int pair[2];
    if (!*path) return EINVAL;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair) < 0) return errno;
    int code = 0;
    posix_spawn_file_actions_t actions;
    int actions_ready = 0;
    for (int i = 0; i < 2 && !code; ++i) {
        int no_signal = 1;
        if (pair[i] <= STDERR_FILENO) code = EBADF;
        else if (fcntl(pair[i], F_SETFD, FD_CLOEXEC) < 0 ||
                 setsockopt(pair[i], SOL_SOCKET, SO_NOSIGPIPE, &no_signal, sizeof(no_signal)) < 0)
            code = errno;
    }
    if (!code) {
        code = posix_spawn_file_actions_init(&actions);
        actions_ready = !code;
    }
    if (!code) code = posix_spawn_file_actions_adddup2(&actions, pair[1], STDIN_FILENO);
    if (!code) code = posix_spawn_file_actions_adddup2(&actions, pair[1], STDOUT_FILENO);
    if (!code) {
        char *const argv[] = {(char *)path, NULL};
        code = posix_spawn(&worker->pid, path, &actions, NULL, argv, environ);
    }
    if (actions_ready) posix_spawn_file_actions_destroy(&actions);
    close(pair[1]);
    if (code) {
        close(pair[0]);
        return code;
    }
    worker->socket = pair[0];
    char greeting[sizeof(worker_ready) - 1];
    size_t length;
    code = worker_line(worker->socket, greeting, sizeof(greeting), &length, 5000, 0);
    if (!code && (length != sizeof(greeting) || memcmp(greeting, worker_ready, length))) code = EPROTO;
    if (code) worker_stop(worker);
    return code;
}

static int worker_number(const char **cursor, int64_t *value) {
    const char *end = strchr(*cursor, ' ');
    if (!end || token_integer((const unsigned char *)*cursor, (size_t)(end - *cursor), value) <= 0)
        return 0;
    *cursor = end + 1;
    return 1;
}

static WorkerProcess **worker_slot(int64_t id) {
    WorkerProcess **slot = &worker_processes;
    while (*slot && (*slot)->id != id) slot = &(*slot)->next;
    return slot;
}

static int worker_dispatch(char op, int64_t id, int64_t value, const char *path, int64_t *result) {
    char buffer[64];
    if (op == 'h') return worker_write(STDOUT_FILENO, worker_ready, sizeof(worker_ready) - 1);
    if (op == 'O') return worker_text_stdout(path);
    if (op == 'o') {
        int length = snprintf(buffer, sizeof(buffer), "%" PRId64 "\n", value);
        return worker_write(STDOUT_FILENO, buffer, (size_t)length);
    }
    if (op == 's') {
        if (next_worker_id == INT64_MAX) return EOVERFLOW;
        if (!worker_cleanup_registered) {
            if (atexit(close_worker_processes) != 0) return ENOMEM;
            worker_cleanup_registered = 1;
        }
        WorkerProcess *worker = calloc(1, sizeof(*worker));
        if (!worker) return ENOMEM;
        int code = worker_spawn(worker, path);
        if (code) { free(worker); return code; }
        worker->next = worker_processes;
        worker->id = ++next_worker_id;
        worker->state = value;
        worker_processes = worker;
        *result = worker->id;
        return 0;
    }

    WorkerProcess **slot = worker_slot(id);
    WorkerProcess *worker = *slot;
    if (!worker) return ESRCH;
    if (op == 'i') {
        int code = worker_observe(worker);
        if (!code) *result = worker->pid ? 256 : worker->exit_status;
        return code;
    }
    if (op == 'k') {
        if (worker->pid && kill(worker->pid, SIGKILL) < 0 && errno != ESRCH) return errno;
        worker_remove(slot);
        return 0;
    }
    if (op == 'q') {
        worker_remove(slot);
        return 0;
    }
    if (op == 'r') {
        if (worker->pending) return EBUSY;
        WorkerProcess replacement = {0};
        int code = worker_spawn(&replacement, path);
        if (code) return code;
        worker_stop(worker);
        worker->pid = replacement.pid;
        worker->socket = replacement.socket;
        *result = worker->state;
        return 0;
    }
    if (op == 'T') {
        if (worker->pending) return EBUSY;
        if (!worker->pid) return ESRCH;
        int code = worker_text_write(worker->socket, path);
        if (code) {
            if (code != EMSGSIZE && code != EINVAL) worker_remove(slot);
            return code;
        }
        worker->pending = WORKER_TEXT_PENDING;
        return 0;
    }
    if (op == 't') {
        if (worker->pending) return EBUSY;
        if (!worker->pid) return ESRCH;
        int length = snprintf(buffer, sizeof(buffer), "%" PRId64 " %" PRId64 "\n",
                              worker->state, value);
        int code = worker_write(worker->socket, buffer, (size_t)length);
        if (code) { worker_remove(slot); return code; }
        worker->pending = WORKER_INTEGER_PENDING;
        return 0;
    }
    if (op == 'v' || op == 'w') {
        if (worker->pending != WORKER_INTEGER_PENDING) return EINVAL;
        if (op == 'w' && (value <= 0 || value > INT_MAX)) return EINVAL;
        size_t length;
        int timeout_ms = op == 'v' ? 5000 : (int)value;
        int code = worker_line(worker->socket, buffer, sizeof(buffer), &length, timeout_ms, 0);
        if (!code && token_integer((const unsigned char *)buffer, length - 1, result) <= 0)
            code = EPROTO;
        if (code) { worker_remove(slot); return code; }
        worker->pending = 0;
        worker->state = *result;
        return 0;
    }
    return EINVAL;
}

FileResult nr_worker_text_request(const NornString *word, const char *signature) {
    const char *text = string_text(word);
    size_t length = string_length(word);
    const char *cursor = length >= 2 ? text + 2 : text;
    int64_t id, timeout;
    int code = EINVAL;
    const NornString *result = NULL;
    if (length >= 2 && text[0] == 'V' && text[1] == ' ' && !memchr(text, 0, length) &&
        worker_number(&cursor, &id) && worker_number(&cursor, &timeout) &&
        !*cursor && timeout > 0 && timeout <= INT_MAX) {
        WorkerProcess **slot = worker_slot(id);
        if (!*slot) code = ESRCH;
        else if ((*slot)->pending == WORKER_TEXT_PENDING) {
            char *buffer = malloc(WORKER_TEXT_LIMIT + 1);
            if (!buffer) {
                code = ENOMEM;
                worker_remove(slot);
            }
            else {
                size_t received;
                code = worker_line((*slot)->socket, buffer, WORKER_TEXT_LIMIT + 1,
                                   &received, (int)timeout, 1);
                if (!code && memchr(buffer, 0, received)) code = EPROTO;
                if (code) worker_remove(slot);
                else {
                    (*slot)->pending = 0;
                    result = string_word(copy_string_bytes(buffer, received - 1));
                }
                free(buffer);
            }
        }
    }
    nr_release_string(word);
    if (code) return file_failure("worker-process", code, signature);
    return (FileResult){0, (uintptr_t)result};
}

FileResult nr_worker_request(const NornString *word, const char *signature) {
    const char *text = string_text(word);
    size_t length = string_length(word);
    int64_t id, value, result = 0;
    const char *cursor = length >= 2 ? text + 2 : text;
    int code = EINVAL;
    if (length >= 2 && text[1] == ' ' && !memchr(text, 0, length) &&
        worker_number(&cursor, &id) && worker_number(&cursor, &value))
        code = worker_dispatch(text[0], id, value, cursor, &result);
    nr_release_string(word);
    if (code) return file_failure("worker-process", code, signature);
    return (FileResult){0, (uint64_t)result};
}
