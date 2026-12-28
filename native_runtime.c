#define _POSIX_C_SOURCE 200809L
#include "norn_runtime.h"

extern void norn_entry(Env *);

#ifdef NORN_COMPILER_DRIVER
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

static Value static_nil = {.tag = NIL};
static Value static_true = {.tag = SYM, .as.symbol = "t"};

/* LLVM transports a sexp word through opaque ptr calls. Only untagged
   words may be dereferenced as Value pointers. */
enum { INLINE_INTEGER_TAG = 1, INTEGER_BOX_TAG = 2 };
static const int64_t inline_integer_min = -(INT64_C(1) << 62);
static const int64_t inline_integer_max = (INT64_C(1) << 62) - 1;

typedef struct IntegerBox IntegerBox;
struct IntegerBox {
    IntegerBox *next;
    IntegerBox **previous;
    size_t references;
    int64_t value;
};
static IntegerBox *integer_boxes;
#ifdef NORN_RC_DEBUG
static size_t live_integer_boxes;
#endif

static void release_managed_storage(void);
static void release_boxed_closures(void);

static void register_managed_cleanup(void) {
    static int registered;
    if (registered) return;
    if (atexit(release_managed_storage) != 0) fail("could not register reference cleanup");
    registered = 1;
}

static void release_integer_storage(void) {
#ifdef NORN_RC_DEBUG
    if (live_integer_boxes) {
        fprintf(stderr, "norn: %zu live integer boxes at exit\n", live_integer_boxes);
        abort();
    }
#endif
    while (integer_boxes) {
        IntegerBox *box = integer_boxes;
        integer_boxes = box->next;
        free(box);
    }
}

static Value *box_integer(int64_t value) {
    if (value >= inline_integer_min && value <= inline_integer_max)
        return (Value *)(uintptr_t)(((uint64_t)value << 1) | INLINE_INTEGER_TAG);
    register_managed_cleanup();
    IntegerBox *box = malloc(sizeof(*box));
    if (!box) fail("out of memory");
    *box = (IntegerBox){integer_boxes, &integer_boxes, 1, value};
    if (integer_boxes) integer_boxes->previous = &box->next;
    integer_boxes = box;
#ifdef NORN_RC_DEBUG
    ++live_integer_boxes;
#endif
    return (Value *)((uintptr_t)box | INTEGER_BOX_TAG);
}

static IntegerBox *integer_box(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if ((bits & 3) != INTEGER_BOX_TAG) return NULL;
    IntegerBox *box = (IntegerBox *)(bits & ~(uintptr_t)3);
#ifdef NORN_RC_DEBUG
    for (IntegerBox *live = integer_boxes; live; live = live->next)
        if (live == box) return box;
    fail("use of a released integer box");
#endif
    return box;
}

void nr_integer_box_retain(Value *word) {
    IntegerBox *box = integer_box(word);
    if (!box) return;
    if (box->references == SIZE_MAX) fail("integer box reference count overflow");
    ++box->references;
}

void nr_integer_box_release(Value *word) {
    IntegerBox *box = integer_box(word);
    if (!box || --box->references) return;
    *box->previous = box->next;
    if (box->next) box->next->previous = box->previous;
#ifdef NORN_RC_DEBUG
    --live_integer_boxes;
#endif
    free(box);
}

#ifdef NORN_RC_DEBUG
size_t nr_live_integer_boxes(void) { return live_integer_boxes; }
#endif

static Value sexp_value(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if (bits & INLINE_INTEGER_TAG) {
        uint64_t payload = bits >> 1;
        if (payload & (UINT64_C(1) << 62))
            return integer(-(int64_t)((UINT64_C(1) << 63) - payload));
        return integer((int64_t)payload);
    }
    IntegerBox *box = integer_box(word);
    return box ? integer(box->value) : *word;
}

static Value *box(Value value) {
    if (value.tag == INT) return box_integer(value.as.integer);
    /* Reader values keep their own diagnostic location. */
    if (!value.source_line) {
        if (value.tag == NIL) return &static_nil;
        if (value.tag == SYM && strcmp(value.as.symbol, "t") == 0)
            return &static_true;
    }
    Value *result = allocate(sizeof(*result));
    *result = value;
    return result;
}

Value *nr_nil(void) { return box(nil()); }
Value *nr_integer(int64_t n) { return box(integer(n)); }
Value *nr_symbol(const char *s) { return box(symbol(s)); }
Value *nr_string(const char *s) { return box(string(s)); }
const char *nr_unbox_string(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag != STR) fail("expected a string");
    return decoded.as.string;
}
const char *nr_unbox_symbol(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return NULL;
    if (decoded.tag != SYM) fail("expected a symbol");
    return decoded.as.symbol;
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

struct Pair *nr_unbox_list(Value *value) { return list_view(sexp_value(value)); }
Value *nr_check_sexp_list(Value *value) {
    (void)list_view(sexp_value(value));
    return value;
}
int nr_is_end(Value *value) { return sexp_value(value).tag == END; }
Value *nr_box_list(struct Pair *list) { return box(list_as_sexp(list)); }
int nr_is_integer(Value *value) { return sexp_value(value).tag == INT; }
int nr_is_string(Value *value) { return sexp_value(value).tag == STR; }
int nr_is_pair(Value *value) { return prim_consp((Value[]){sexp_value(value)}).tag != NIL; }
int nr_equal_deep_sexp(Value *left, Value *right) {
    return equal_values(sexp_value(left), sexp_value(right));
}
int nr_equal_sexp(Value *left, Value *right) {
    return truth(prim_eql((Value[]){sexp_value(left), sexp_value(right)}));
}
Value *nr_list_car(struct Pair *list) {
    static Value empty = {.tag = NIL};
    if (!list) return &empty;
    if (!((uintptr_t)list & 1)) return list->first.tag == INT ? box(list->first) : &list->first;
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
    return cons(sexp_value(head), list_as_sexp(tail)).as.pair;
}
_Noreturn void nr_scalar_error(const char *message) { fail(message ? message : "nil"); }
static void release_typed_list_roots(void);
#ifndef NORN_RC_DEBUG
static struct WordPair *reusable_pair;
#endif
#ifdef NORN_RC_DEBUG
static size_t live_typed_pairs;
size_t nr_live_typed_pairs(void) { return live_typed_pairs; }
#endif
struct WordPair *nr_word_cons(uint64_t head, struct WordPair *tail, uint64_t element_type) {
    register_managed_cleanup();
    struct WordPair *pair = NULL;
#ifndef NORN_RC_DEBUG
    pair = reusable_pair;
    reusable_pair = NULL;
#endif
    if (!pair) pair = malloc(sizeof(*pair));
    if (!pair) fail("out of memory");
#ifdef NORN_RC_DEBUG
    ++live_typed_pairs;
#endif
    *pair = (struct WordPair){.head = head, .tail = tail, .element_type = element_type,
                             .references = 1};
    return pair;
}
struct WordPair *nr_checked_list(Value *value, uint64_t element_type) {
    return copy_checked_list(sexp_value(value), element_type, nr_word_cons, NULL);
}
void nr_word_list_retain(struct WordPair *list) {
    if (!list) return;
    if (list->references == SIZE_MAX) fail("list reference count overflow");
    ++list->references;
}
static void queue_dead_list(struct WordPair **pending, struct WordPair *list) {
    if (!list || --list->references) return;
    list->pending = *pending;
    *pending = list;
}
void nr_word_list_release(struct WordPair *list) {
    struct WordPair *pending = NULL;
    queue_dead_list(&pending, list);
    while (pending) {
        struct WordPair *dead = pending;
        pending = dead->pending;
        queue_dead_list(&pending, dead->tail);
        if (dead->element_type % WORD_TYPE_BASE == WORD_LIST)
            queue_dead_list(&pending, (struct WordPair *)(uintptr_t)dead->head);
#ifdef NORN_RC_DEBUG
        --live_typed_pairs;
#else
        if (!reusable_pair) {
            reusable_pair = dead;
            continue;
        }
#endif
        free(dead);
    }
}
uint64_t nr_word_car(struct WordPair *list) {
    if (!list) fail("car of an empty typed list");
    return list->head;
}
struct WordPair *nr_word_cdr(struct WordPair *list) {
    return list ? list->tail : NULL;
}
typedef struct TypedListRoot TypedListRoot;
struct TypedListRoot { struct WordPair *list; TypedListRoot *next; };
static TypedListRoot *typed_list_roots;
static void release_typed_list_roots(void) {
    while (typed_list_roots) {
        TypedListRoot *root = typed_list_roots;
        typed_list_roots = root->next;
        nr_word_list_release(root->list);
        free(root);
    }
#ifndef NORN_RC_DEBUG
    free(reusable_pair);
    reusable_pair = NULL;
#else
    if (live_typed_pairs) {
        fprintf(stderr, "norn: %zu live typed pairs at exit\n", live_typed_pairs);
        abort();
    }
#endif
}
Value *nr_box_word_list(struct WordPair *list, uint64_t element_type) {
    if (list) {
        TypedListRoot *root = malloc(sizeof(*root));
        if (!root) fail("out of memory");
        *root = (TypedListRoot){list, typed_list_roots};
        typed_list_roots = root;
    }
    return box(typed_list(list, element_type));
}
void nr_closure_release(struct Function *function);

typedef struct GlobalRoot GlobalRoot;
struct GlobalRoot {
    uint64_t *address;
    int kind;
    GlobalRoot *next;
};
static GlobalRoot *global_roots;

static void release_global_reference(uint64_t value, int kind) {
    switch (kind) {
    case 0: nr_integer_box_release((Value *)(uintptr_t)value); break;
    case 1: nr_word_list_release((struct WordPair *)(uintptr_t)value); break;
    case 2: nr_closure_release((struct Function *)(uintptr_t)value); break;
    }
}

void nr_store_reference_global(uint64_t *address, _Bool *ready, uint64_t value,
                               int kind) {
    if (*ready) {
        release_global_reference(*address, kind);
    } else {
        register_managed_cleanup();
        GlobalRoot *root = malloc(sizeof(*root));
        if (!root) fail("out of memory");
        *root = (GlobalRoot){address, kind, global_roots};
        global_roots = root;
    }
    *address = value;
    *ready = 1;
}

static void release_managed_storage(void) {
    while (global_roots) {
        GlobalRoot *root = global_roots;
        global_roots = root->next;
        release_global_reference(*root->address, root->kind);
        free(root);
    }
    release_boxed_closures();
    release_typed_list_roots();
    release_integer_storage();
}

struct WordPair *nr_unbox_word_list(Value *value, uint64_t element_type) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return NULL;
    if (decoded.tag != TYPED_LIST || decoded.as.typed_list->element_type != element_type)
        fail("typed list does not match parameter type");
    return decoded.as.typed_list->head;
}
struct Pair *nr_list_cons_integer(int64_t head, struct Pair *tail) {
    return cons(integer(head), list_as_sexp(tail)).as.pair;
}
Value *nr_read_sexp(void) { return box(prim_read(NULL)); }
struct Pair *nr_expand_program_word(struct Pair *forms) {
    return list_view(expand_program(list_as_sexp(forms)));
}
void nr_print_sexp(Value *value) { print_value(sexp_value(value)); }
uint64_t nr_print_word(uint64_t word, uint64_t type) {
    print_value(unpack_word(word, type));
    return word;
}
void nr_finish_line(void) { putchar('\n'); }
void nr_emit_symbol(const char *text) {
    if (!text) fail("emit expects a symbol");
    fputs(text, stdout);
}
Value *nr_cons(Value *head, Value *tail) { return box(cons(sexp_value(head), sexp_value(tail))); }
int nr_truth(Value *value) { return truth(sexp_value(value)); }
int64_t nr_unbox_integer(Value *value) { return number(sexp_value(value)); }
int64_t nr_unbox_boolean(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return 0;
    if (decoded.tag == SYM && strcmp(decoded.as.symbol, "t") == 0) return 1;
    fail("expected a boolean");
}
Value *nr_boolean(int64_t value) { return box(boolean(value != 0)); }
_Noreturn void nr_overflow(void) { fail("integer overflow"); }
_Noreturn void nr_uninitialized(void) { fail("global used before initialization"); }


uint64_t *nr_word_cell(uint64_t value) {
    uint64_t *cell = allocate(sizeof(*cell));
    *cell = value;
    return cell;
}

enum CaptureKind { CAPTURE_UNCOUNTED, CAPTURE_SEXP, CAPTURE_LIST, CAPTURE_FUNCTION };

#ifdef NORN_RC_DEBUG
static size_t live_closures;
#endif

struct Function *nr_word_closure(size_t arity, const char *signature, NativeCode code,
                                size_t count, const uint64_t *source, int constant) {
    if (count > (SIZE_MAX - sizeof(struct Function)) / (2 * sizeof(*source)))
        fail("too many captures");
    size_t bytes = count * 2 * sizeof(*source);
    struct Function *function;
    if (constant) {
        function = allocate(sizeof(*function) + bytes);
    } else {
        register_managed_cleanup();
        function = malloc(sizeof(*function) + bytes);
        if (!function) fail("out of memory");
#ifdef NORN_RC_DEBUG
        ++live_closures;
#endif
    }
    uint64_t *captures = (uint64_t *)(function + 1);
    if (count) memcpy(captures, source, bytes);
    *function = (struct Function){.arity = arity, .captures = captures, .capture_count = count,
                                  .references = constant ? 0 : 1,
                                  .code = code, .signature = signature};
    return function;
}

void nr_closure_retain(struct Function *function) {
    if (!function || !function->references) return;
    if (function->references == SIZE_MAX) fail("closure reference count overflow");
    ++function->references;
}

static void queue_dead_closure(struct Function **pending, struct Function *function) {
    if (!function || !function->references || --function->references) return;
    function->pending = *pending;
    *pending = function;
}

void nr_closure_release(struct Function *function) {
    struct Function *pending = NULL;
    queue_dead_closure(&pending, function);
    while (pending) {
        struct Function *dead = pending;
        pending = dead->pending;
        for (size_t i = 0; i < dead->capture_count; ++i) {
            uint64_t word = dead->captures[i * 2];
            switch (dead->captures[i * 2 + 1]) {
            case CAPTURE_SEXP: nr_integer_box_release((Value *)(uintptr_t)word); break;
            case CAPTURE_LIST: nr_word_list_release((struct WordPair *)(uintptr_t)word); break;
            case CAPTURE_FUNCTION: queue_dead_closure(&pending, (struct Function *)(uintptr_t)word); break;
            }
        }
#ifdef NORN_RC_DEBUG
        --live_closures;
#endif
        free(dead);
    }
}

const uint64_t *nr_closure_captures(struct Function *function) {
    return function->captures;
}

typedef struct ClosureRoot ClosureRoot;
struct ClosureRoot { struct Function *function; ClosureRoot *next; };
static ClosureRoot *boxed_closures;

Value *nr_box_function(struct Function *function) {
    if (function && function->references) {
        ClosureRoot *root = malloc(sizeof(*root));
        if (!root) fail("out of memory");
        *root = (ClosureRoot){function, boxed_closures};
        boxed_closures = root;
    }
    return box((Value){.tag = FN, .as.function = function});
}

static void release_boxed_closures(void) {
    while (boxed_closures) {
        ClosureRoot *root = boxed_closures;
        boxed_closures = root->next;
        nr_closure_release(root->function);
        free(root);
    }
#ifdef NORN_RC_DEBUG
    if (live_closures) {
        fprintf(stderr, "norn: %zu live closures at exit\n", live_closures);
        abort();
    }
#endif
}

struct WordTarget { NativeCode code; struct Function *environment; };

struct WordTarget nr_word_target(struct Function *function, size_t argc) {
    if (!function || !function->code) fail("expected an unboxed function");
    if (function->arity != argc) fail("wrong number of arguments");
    return (struct WordTarget){function->code, function};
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
    Value decoded = sexp_value(value);
    if (decoded.tag != FN || !decoded.as.function || !decoded.as.function->signature)
        fail("function signature mismatch. Use a wrapping lambda with the requested signature");
    struct Function *function = decoded.as.function;
    size_t size = (size_t)(skip_abi_type(type) - type);
    if (strlen(function->signature) != size ||
        memcmp(function->signature, type, size) != 0)
        fail("function signature mismatch. Use a wrapping lambda with the requested signature");
    return function;
}

struct Function *nr_check_function(Value *value, const char *type) {
    struct Function *function = checked_function(value, type);
    nr_closure_retain(function);
    return function;
}

/* LLVM calls each known C primitive through a fixed C prototype. */
#define PRIMITIVE_ABI_0(id) \
    Value *nr_primitive_##id(void) { return box(prim_##id(NULL)); }
#define PRIMITIVE_ABI_1(id) \
    Value *nr_primitive_##id(Value *a) { return box(prim_##id((Value[]){sexp_value(a)})); }
#define PRIMITIVE_ABI_2(id) \
    Value *nr_primitive_##id(Value *a, Value *b) { return box(prim_##id((Value[]){sexp_value(a), sexp_value(b)})); }
#define PRIMITIVE_ABI(text, id, count, a, b, result) PRIMITIVE_ABI_##count(id)
NORN_PRIMITIVES_PRIMARY(PRIMITIVE_ABI)
#undef PRIMITIVE_ABI
#undef PRIMITIVE_ABI_0
#undef PRIMITIVE_ABI_1
#undef PRIMITIVE_ABI_2

#ifdef NORN_COMPILER_DRIVER
static int compile_ir(const char *source, const char *output) {
    const char *compiler = getenv("NORN_CC");
    if (!compiler || !*compiler) compiler = "cc";
    const char *arch = getenv("NORN_ARCH");
    if (!arch || !*arch) {
#if defined(__aarch64__)
        arch = "arm64";
#else
        arch = "x86_64";
#endif
    }
    if (strcmp(arch, "arm64") != 0 && strcmp(arch, "x86_64") != 0)
        fail("NORN_ARCH must be arm64 or x86_64");
    char *const args[] = {(char *)compiler, "-arch", (char *)arch, "-x", "ir",
                          "-O3", "-Wno-override-module", "-c", (char *)source,
                          "-o", (char *)output, NULL};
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

static const char *ir_temp;
static const char *object_temp;
static void remove_temps(void) {
    if (ir_temp) unlink(ir_temp);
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
        release_managed_storage();
        release_arena();
        return 0;
    }

    static char ir[] = "/tmp/norn-ir-XXXXXX";
    size_t length = strlen(output);
    const char suffix[] = ".tmp.XXXXXX";
    if (length > SIZE_MAX - sizeof(suffix)) fail("output path too long");
    char *temporary = allocate(length + sizeof(suffix));
    memcpy(temporary, output, length);
    memcpy(temporary + length, suffix, sizeof(suffix));

    if (atexit(remove_temps) != 0) fail("could not register temporary cleanup");
    int fd = mkstemp(ir);
    if (fd < 0) { perror("mkstemp"); return 1; }
    ir_temp = ir;
    if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2"); return 1; }
    if (fd != STDOUT_FILENO) close(fd);

    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("IR write failed");
    fd = mkstemp(temporary);
    if (fd < 0) { perror(output); return 1; }
    object_temp = temporary;
    close(fd);
    int result = compile_ir(ir, temporary);
    if (!result && rename(temporary, output) != 0) { perror(output); result = 1; }
    remove_temps();
    ir_temp = object_temp = NULL;
    release_managed_storage();
    release_arena();
    return result;
}
#else
int main(void) {
    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("output write failed");
    release_managed_storage();
    release_arena();
    return 0;
}
#endif
