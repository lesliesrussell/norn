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


uint64_t *nr_word_cell(uint64_t value) {
    uint64_t *cell = allocate(sizeof(*cell));
    *cell = value;
    return cell;
}

struct Function *nr_word_closure(size_t arity, const char *signature, NativeCode code,
                                size_t count, const uint64_t *source) {
    if (count > SIZE_MAX / sizeof(*source)) fail("too many captures");
    uint64_t *captures = count ? allocate(count * sizeof(*captures)) : NULL;
    if (count) memcpy(captures, source, count * sizeof(*captures));
    struct Function *function = allocate(sizeof(*function));
    *function = (struct Function){.arity = arity, .captures = captures,
                                  .code = code, .signature = signature};
    return function;
}

Value *nr_box_function(struct Function *function) {
    return box((Value){.tag = FN, .as.function = function});
}

struct WordTarget { NativeCode code; const uint64_t *captures; };

struct WordTarget nr_word_target(struct Function *function, size_t argc) {
    if (!function || !function->code) fail("expected an unboxed function");
    if (function->arity != argc) fail("wrong number of arguments");
    return (struct WordTarget){function->code, function->captures};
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
    if (value->tag != FN || !value->as.function || !value->as.function->signature)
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

/* LLVM calls each known C primitive through a fixed C prototype. */
#define PRIMITIVE_ABI_0(id) \
    Value *nr_primitive_##id(void) { return box(prim_##id(NULL)); }
#define PRIMITIVE_ABI_1(id) \
    Value *nr_primitive_##id(Value *a) { return box(prim_##id((Value[]){*a})); }
#define PRIMITIVE_ABI_2(id) \
    Value *nr_primitive_##id(Value *a, Value *b) { return box(prim_##id((Value[]){*a, *b})); }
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
