#define _POSIX_C_SOURCE 200809L
#include "norn_runtime.h"

extern void norn_entry(Env *);

#ifdef NORN_COMPILER_DRIVER
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

static Value *box(Value value) {
    Value *result = allocate(sizeof(*result));
    *result = value;
    return result;
}

Value *nr_nil(void) { return box(nil()); }
Value *nr_integer(int64_t n) { return box(integer(n)); }
Value *nr_symbol(const char *s) { return box(symbol(s)); }
Value *nr_string(const char *s) { return box(string(s)); }
const char *nr_unbox_string(Value *value) {
    if (value->tag != STR) fail("expected a string");
    return value->as.string;
}
const char *nr_unbox_symbol(Value *value) {
    if (value->tag == NIL) return NULL;
    if (value->tag != SYM) fail("expected a symbol");
    return value->as.symbol;
}
int64_t nr_divide_integer(int64_t x, int64_t y) { return checked_divide(x, y); }
int nr_string_equal(const char *left, const char *right) { return strcmp(left, right) == 0; }
Value *nr_box_symbol(const char *value) { return value ? nr_symbol(value) : nr_nil(); }
/* The low bit distinguishes an existing typed-list view from a mixed
   pair. A checked sexp can lend either spine without copying elements. */
static struct Pair *list_view(Value value) {
    if (value.tag == NIL) return NULL;
    if (value.tag == PAIR) return value.as.pair;
    if (value.tag == TYPED_LIST)
        return (struct Pair *)((uintptr_t)value.as.typed_list | 1);
    fail("expected a list");
}

static Value list_as_sexp(struct Pair *list) {
    if (!list) return nil();
    uintptr_t bits = (uintptr_t)list;
    if (bits & 1)
        return (Value){.tag = TYPED_LIST, .as.typed_list = (struct TypedList *)(bits & ~(uintptr_t)1)};
    return (Value){.tag = PAIR, .as.pair = list};
}

struct Pair *nr_print_mixed_list(struct Pair *list) {
    print_value(list_as_sexp(list));
    return list;
}

struct Pair *nr_unbox_list(Value *value) { return list_view(*value); }
Value *nr_check_sexp_list(Value *value) {
    (void)list_view(*value);
    return value;
}
int nr_is_end(Value *value) { return value->tag == END; }
Value *nr_box_list(struct Pair *list) { return box(list_as_sexp(list)); }
int nr_is_integer(Value *value) { return value->tag == INT; }
int nr_is_string(Value *value) { return value->tag == STR; }
int nr_is_pair(Value *value) { return value->tag == PAIR || value->tag == TYPED_LIST; }
int nr_equal_sexp(Value *left, Value *right) {
    return truth(prim_eql((Value[]){*left, *right}));
}
Value *nr_list_car(struct Pair *list) {
    static Value empty = {.tag = NIL};
    if (!list) return &empty;
    if (!((uintptr_t)list & 1)) return &list->first;
    Value value = list_as_sexp(list);
    return box(prim_car(&value));
}
struct Pair *nr_list_cdr(struct Pair *list) {
    if (!list) return NULL;
    if (!((uintptr_t)list & 1)) return list_view(list->rest);
    Value value = list_as_sexp(list);
    return list_view(prim_cdr(&value));
}
struct Pair *nr_list_cons(Value *head, struct Pair *tail) {
    return cons(*head, list_as_sexp(tail)).as.pair;
}
_Noreturn void nr_scalar_error(const char *message) { fail(message ? message : "nil"); }
struct WordPair *nr_checked_list(Value *value, uint64_t element_type) {
    return copy_checked_list(*value, element_type, NULL);
}
struct WordPair *nr_word_cons(uint64_t head, struct WordPair *tail) {
    struct WordPair *pair = allocate(sizeof(*pair));
    *pair = (struct WordPair){head, tail};
    return pair;
}
uint64_t nr_word_car(struct WordPair *list) {
    if (!list) fail("car of an empty typed list");
    return list->head;
}
struct WordPair *nr_word_cdr(struct WordPair *list) {
    return list ? list->tail : NULL;
}
Value *nr_box_word_list(struct WordPair *list, uint64_t element_type) {
    return box(typed_list(list, element_type));
}
struct WordPair *nr_unbox_word_list(Value *value, uint64_t element_type) {
    if (value->tag == NIL) return NULL;
    if (value->tag != TYPED_LIST || value->as.typed_list->element_type != element_type)
        fail("typed list does not match parameter type");
    return value->as.typed_list->head;
}
struct Pair *nr_list_cons_integer(int64_t head, struct Pair *tail) {
    return cons(integer(head), list_as_sexp(tail)).as.pair;
}
Value *nr_read_sexp(void) { return box(prim_read(NULL)); }
struct Pair *nr_expand_program_word(struct Pair *forms) {
    return list_view(expand_program(list_as_sexp(forms)));
}
void nr_print_sexp(Value *value) { print_value(*value); }
uint64_t nr_print_word(uint64_t word, uint64_t type) {
    print_value(unpack_word(word, type));
    return word;
}
void nr_finish_line(void) { putchar('\n'); }
void nr_emit_symbol(const char *text) {
    if (!text) fail("emit expects a symbol");
    fputs(text, stdout);
}
Value *nr_cons(Value *head, Value *tail) { return box(cons(*head, *tail)); }
Value *nr_builtin(const char *name) { return box(builtin(name)); }
int nr_truth(Value *value) { return truth(*value); }
int64_t nr_unbox_integer(Value *value) { return number(*value); }
int64_t nr_unbox_boolean(Value *value) {
    if (value->tag == NIL) return 0;
    if (value->tag == SYM && strcmp(value->as.symbol, "t") == 0) return 1;
    fail("expected a boolean");
}
Value *nr_boolean(int64_t value) { return box(boolean(value != 0)); }
_Noreturn void nr_overflow(void) { fail("integer overflow"); }
_Noreturn void nr_uninitialized(void) { fail("global used before initialization"); }


Env *nr_bind(Env *env, int id, Value *value) { return bind(env, id, *value); }

Value *nr_local(Env *env, int id, int mode) {
    (void)mode;
    return box(lookup(env, id));
}
Value *nr_global(Value **address, int mode) {
    (void)mode;
    if (!*address) nr_uninitialized();
    return *address;
}
Value *nr_assign(Env *env, int id, Value *value) {
    *slot(env, id) = *value;
    return value;
}
Value *nr_global_assign(Value **address, Value *value) {
    *address = value;
    return value;
}

Value *nr_check_parameter(Value *value, int kind) {
    switch (kind) {
    case 1: (void)nr_unbox_integer(value); break;
    case 2: (void)nr_unbox_boolean(value); break;
    case 3:
        if (value->tag != SYM && value->tag != NIL) fail("expected a symbol parameter");
        break;
    case 4:
        if (value->tag != PAIR && value->tag != NIL) fail("expected a list parameter");
        break;
    case 5:
        if (value->tag != FN) fail("expected a function parameter");
        break;
    case 6: (void)nr_unbox_string(value); break;
    default: fail("invalid parameter check");
    }
    return value;
}

Value *nr_closure(size_t arity, WordBody body, Env *env, const char *signature) {
    struct Function *function = allocate(sizeof(*function));
    *function = (struct Function){.arity = arity, .env = env, .word = body,
                                  .signature = signature, .sexp_interface = 1};
    return box((Value){.tag = FN, .as.function = function});
}

uint64_t *nr_word_cell(uint64_t value) {
    uint64_t *cell = allocate(sizeof(*cell));
    *cell = value;
    return cell;
}

static int all_sexp_signature(const char *signature) {
    const char *type = signature + 2;
    while (*type == 'x') ++type;
    return strcmp(type, ")x") == 0;
}

uint64_t nr_list_identity(const uint64_t *arguments, const uint64_t *captures) {
    (void)captures;
    return arguments[0];
}

struct Function *nr_word_closure(size_t arity, const char *signature, WordBody word,
                                size_t count, const uint64_t *source) {
    if (count > SIZE_MAX / sizeof(*source)) fail("too many captures");
    uint64_t *captures = count ? allocate(count * sizeof(*captures)) : NULL;
    if (count) memcpy(captures, source, count * sizeof(*captures));
    struct Function *function = allocate(sizeof(*function));
    *function = (struct Function){.arity = arity, .env = (Env *)captures,
                                  .word = word, .signature = signature,
                                  .sexp_interface = all_sexp_signature(signature)};
    return function;
}

Value *nr_box_function(struct Function *function) {
    return box((Value){.tag = FN, .as.function = function});
}

struct Function *nr_get_specialization(struct Function **address) {
    if (!*address) nr_uninitialized();
    return *address;
}

struct Function *nr_get_word_function(Value **address) {
    if (!*address) nr_uninitialized();
    if ((*address)->tag != FN || !(*address)->as.function->word)
        fail("expected an unboxed function");
    return (*address)->as.function;
}

struct WordTarget { WordBody body; const uint64_t *captures; };

struct WordTarget nr_word_target(struct Function *function, size_t argc) {
    if (!function || !function->word) fail("expected an unboxed function");
    if (function->arity != argc) fail("wrong number of arguments");
    return (struct WordTarget){function->word, (const uint64_t *)function->env};
}

/* The new callee takes its arguments before evaluating user code. The
   outgoing frame can therefore be discarded even when its arity changes. */
enum { TAIL_ARGUMENT_LIMIT = 4096 };
static _Thread_local Value *boxed_tail_arguments[TAIL_ARGUMENT_LIMIT];
static _Thread_local int64_t scalar_tail_arguments[TAIL_ARGUMENT_LIMIT];

Value *const *nr_save_tail_arguments(size_t argc, Value *const *arguments) {
    if (argc >= TAIL_ARGUMENT_LIMIT) fail("too many tail-call arguments");
    if (argc) memcpy(boxed_tail_arguments, arguments, argc * sizeof(*boxed_tail_arguments));
    return boxed_tail_arguments;
}

const int64_t *nr_save_scalar_tail(size_t argc, const int64_t *arguments) {
    if (argc >= TAIL_ARGUMENT_LIMIT) fail("too many tail-call arguments");
    if (argc) memcpy(scalar_tail_arguments, arguments, argc * sizeof(*scalar_tail_arguments));
    return scalar_tail_arguments;
}

struct WordTarget nr_tail_target(Value *callee, size_t argc) {
    if (callee->tag != FN) fail("application expects a function");
    struct Function *function = callee->as.function;
    if (!function->word || !function->sexp_interface) return (struct WordTarget){0};
    return nr_word_target(function, argc);
}

/* The descriptor is emitted from the exact static function type. Each
   scalar is a byte, lT is a typed list, and f(T...)T is a function type. */
static const char *skip_abi_type(const char *type) {
    switch (*type++) {
    case 'i': case 'b': case 's': case 't': case 'L': case 'x': case 'F':
        return type;
    case 'l': case 'r': return skip_abi_type(type);
    case 'f':
        if (*type++ != '(') fail("invalid function signature");
        while (*type != ')') type = skip_abi_type(type);
        return skip_abi_type(type + 1);
    default: fail("invalid function signature");
    }
}

static struct Function *checked_function(Value *value, const char *type) {
    if (value->tag != FN || !value->as.function->signature)
        fail("function signature mismatch. Use a wrapping lambda with the requested signature");
    struct Function *function = value->as.function;
    size_t size = (size_t)(skip_abi_type(type) - type);
    if (strlen(function->signature) != size ||
        memcmp(function->signature, type, size) != 0)
        fail("function signature mismatch. Use a wrapping lambda with the requested signature");
    return function;
}

struct Function *nr_check_function(Value *value, const char *type) {
    return checked_function(value, type);
}

Value *nr_apply(Value *callee, size_t argc, Value *const *argv) {
    if (callee->tag != FN) fail("application expects a function");
    struct Function *f = callee->as.function;
    if (f->interpreted) {
        Value args = nil();
        while (argc) args = cons(*argv[--argc], args);
        return box(invoke_eval(f->interpreted, args));
    }
    if (f->word) {
        if (f->arity != argc) fail("wrong number of arguments");
        if (!f->sexp_interface)
            fail("function signature mismatch. Use a wrapping lambda with the requested signature");
        return (Value *)(uintptr_t)f->word((const uint64_t *)argv, (const uint64_t *)f->env);
    }
    if (argc != f->arity || argc > 2) fail("wrong number of arguments");
    Value args[2] = {0};
    for (size_t i = 0; i < argc; ++i) args[i] = *argv[i];
    return box(f->primitive(args));
}

#ifdef NORN_COMPILER_DRIVER
static int assemble(const char *source, const char *output) {
    const char *compiler = getenv("NORN_CC");
    if (!compiler || !*compiler) compiler = "cc";
    char *const args[] = {(char *)compiler, "-arch", "x86_64", "-x", "assembler",
                          "-c", (char *)source, "-o", (char *)output, NULL};
    pid_t child;
    int error = posix_spawnp(&child, compiler, NULL, NULL, args, environ);
    if (error) {
        fprintf(stderr, "norn: cannot run %s: %s\n", compiler, strerror(error));
        return 1;
    }
    int status;
    while (waitpid(child, &status, 0) == -1) {
        if (errno != EINTR) { perror("waitpid"); return 1; }
    }
    return !WIFEXITED(status) || WEXITSTATUS(status) != 0;
}

static const char *assembly_temp;
static const char *object_temp;
static void remove_temps(void) {
    if (assembly_temp) unlink(assembly_temp);
    if (object_temp) unlink(object_temp);
}

int main(int argc, char **argv) {
    const char *input = NULL, *output = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc && !output) output = argv[++i];
        else if ((!strcmp(argv[i], "-") || argv[i][0] != '-') && !input) input = argv[i];
        else fail("usage: program [input|-] [-o output.o]");
    }
    if (input && strcmp(input, "-") != 0) {
        source_filename = input;
        if (!freopen(input, "rb", stdin)) {
            perror(input);
            return 1;
        }
    }
    if (!output) {
        norn_entry(NULL);
        if (fflush(stdout) == EOF) fail("output write failed");
        release_arena();
        return 0;
    }

    static char assembly[] = "/tmp/norn-assembly-XXXXXX";
    size_t length = strlen(output);
    const char suffix[] = ".tmp.XXXXXX";
    if (length > SIZE_MAX - sizeof(suffix)) fail("output path too long");
    char *temporary = allocate(length + sizeof(suffix));
    memcpy(temporary, output, length);
    memcpy(temporary + length, suffix, sizeof(suffix));

    if (atexit(remove_temps) != 0) fail("could not register temporary cleanup");
    int fd = mkstemp(assembly);
    if (fd < 0) { perror("mkstemp"); return 1; }
    assembly_temp = assembly;
    if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2"); return 1; }
    if (fd != STDOUT_FILENO) close(fd);

    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("assembly write failed");
    fd = mkstemp(temporary);
    if (fd < 0) { perror(output); return 1; }
    object_temp = temporary;
    close(fd);
    int result = assemble(assembly, temporary);
    if (!result && rename(temporary, output) != 0) { perror(output); result = 1; }
    remove_temps();
    assembly_temp = object_temp = NULL;
    release_arena();
    return result;
}
#else
int main(void) {
    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("output write failed");
    release_arena();
    return 0;
}
#endif
