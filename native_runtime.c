#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE
static _Noreturn void norn_exit(int status);
#define NORN_EXIT norn_exit
#include "norn_runtime.h"
#include <unistd.h>
#ifdef __APPLE__
#include <dlfcn.h>
#include <pthread.h>
#include <sys/resource.h>
#endif

extern void norn_entry(Env *);

#ifdef NORN_COMPILER_DRIVER
#include "norn_version.h"
#include <CommonCrypto/CommonDigest.h>
#include <dirent.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
static void remove_temps(void);
static Value expand_project_program(Value forms);
static void free_local_module_graph(void);
#endif

/* Debug teardown can account for frames that a fatal diagnostic unwinds
   by exiting the process. Production gives malloc the payload size. */
enum ManagedKind {
    MANAGED_INTEGER, MANAGED_STRING, MANAGED_MIXED_PAIR, MANAGED_TYPED_PAIR,
    MANAGED_CELL, MANAGED_CLOSURE, MANAGED_MACRO_DATA, MANAGED_BOOTSTRAP, MANAGED_ARRAY, MANAGED_RECORD, MANAGED_SOURCE_NODE, MANAGED_FILE, MANAGED_FLOAT, MANAGED_KIND_COUNT
};
#ifdef NORN_RC_DEBUG
static size_t live_objects[MANAGED_KIND_COUNT];
#define live_integer_boxes live_objects[MANAGED_INTEGER]
#define live_string_boxes live_objects[MANAGED_STRING]
#define live_mixed_pairs live_objects[MANAGED_MIXED_PAIR]
#define live_typed_pairs live_objects[MANAGED_TYPED_PAIR]
#define live_word_cells live_objects[MANAGED_CELL]
#define live_closures live_objects[MANAGED_CLOSURE]
union ManagedAllocation {
    struct {
        union ManagedAllocation *next, **previous;
        enum ManagedKind kind;
    } links;
    max_align_t alignment;
};
typedef union ManagedAllocation ManagedAllocation;
static ManagedAllocation *managed_allocations;

static void *allocate_managed(size_t size, enum ManagedKind kind) {
    if (size > SIZE_MAX - sizeof(ManagedAllocation)) fail("allocation too large");
    ManagedAllocation *entry = malloc(sizeof(*entry) + size);
    if (!entry) fail("out of memory");
    entry->links.next = managed_allocations;
    entry->links.previous = &managed_allocations;
    if (managed_allocations) managed_allocations->links.previous = &entry->links.next;
    managed_allocations = entry;
    entry->links.kind = kind;
    ++live_objects[kind];
    return entry + 1;
}

static void free_managed(void *allocation) {
    if (!allocation) return;
    ManagedAllocation *entry = (ManagedAllocation *)allocation - 1;
    *entry->links.previous = entry->links.next;
    if (entry->links.next) entry->links.next->links.previous = entry->links.previous;
    --live_objects[entry->links.kind];
    free(entry);
}
#else
static void *allocate_managed(size_t size, enum ManagedKind kind) {
    (void)kind;
    void *allocation = malloc(size);
    if (!allocation) fail("out of memory");
    return allocation;
}
static void free_managed(void *allocation) { free(allocation); }
#endif

/* Debug runtimes keep mixed-list count changes in the instrumented C code. */
#ifdef NORN_RC_DEBUG
const _Bool nr_inline_mixed_counts = 0;
#else
const _Bool nr_inline_mixed_counts = 1;
#endif

_Static_assert(sizeof(struct WordPair) == 24, "typed list cell layout");

/* Keep the layout of compiler-emitted quoted values in sync with LLVM. */
_Static_assert(sizeof(Value) == 32 && offsetof(Value, as) == 8 &&
               offsetof(Value, integer_owner) == 24, "LLVM literal value layout");
_Static_assert(sizeof(struct Pair) == 112 && offsetof(struct Pair, as_sexp) == 80,
               "LLVM literal pair layout");
_Static_assert(sizeof(struct Function) == 128 && offsetof(struct Function, as_sexp) == 88,
               "LLVM static function layout");

static Value static_nil = {.tag = NIL};
static Value static_true = {.tag = SYM, .as.symbol = "t"};
static Value static_end = {.tag = END};

enum { ATOM_BUCKETS = 4096 };
typedef struct AtomEntry AtomEntry;
struct AtomEntry {
    AtomEntry *next;
    Value value;
    NornString string;
    _Alignas(8) char text[];
};
_Static_assert(offsetof(AtomEntry, text) == offsetof(AtomEntry, string) + sizeof(NornString),
               "static string header and payload layout");
static AtomEntry *symbol_table[ATOM_BUCKETS], *string_literals[ATOM_BUCKETS];
static void register_managed_cleanup(void);

static AtomEntry *interned_atom_span(const unsigned char *text, size_t length, int fold) {
    size_t hash = 0;
    for (size_t i = 0; i < length; ++i)
        hash = hash * 33 + (fold ? tolower(text[i]) : text[i]);
    AtomEntry **bucket = &symbol_table[hash % ATOM_BUCKETS];
    for (AtomEntry *entry = *bucket; entry; entry = entry->next) {
        if (entry->string.length != length) continue;
        size_t i = 0;
        while (i < length && (unsigned char)entry->text[i] == (fold ? tolower(text[i]) : text[i]))
            ++i;
        if (i == length) return entry;
    }
    if (length >= SIZE_MAX - sizeof(AtomEntry)) fail("symbol too long");
    register_managed_cleanup();
    AtomEntry *entry = malloc(sizeof(*entry) + length + 1);
    if (!entry) fail("out of memory");
    *entry = (AtomEntry){.next = *bucket, .value = {.tag = SYM, .as.symbol = entry->text},
                         .string = {.length = length}};
    for (size_t i = 0; i < length; ++i)
        entry->text[i] = (char)(fold ? tolower(text[i]) : text[i]);
    entry->text[length] = 0;
    entry->value.integer_owner = &entry->value;
    *bucket = entry;
    return entry;
}

static Value *interned_symbol_span(const unsigned char *text, size_t length, int fold) {
    return &interned_atom_span(text, length, fold)->value;
}

static Value *interned_symbol(const char *name) {
    return interned_symbol_span((const unsigned char *)name, strlen(name), 0);
}

static const char *intern_symbol(const char *name) { return interned_symbol(name)->as.symbol; }

static Value *constant_string_value(const NornString *text) {
    AtomEntry **bucket = &string_literals[((uintptr_t)text >> 3) % ATOM_BUCKETS];
    for (AtomEntry *entry = *bucket; entry; entry = entry->next)
        if (entry->value.as.string == text) return &entry->value;
    register_managed_cleanup();
    AtomEntry *entry = malloc(sizeof(*entry));
    if (!entry) fail("out of memory");
    *entry = (AtomEntry){.next = *bucket, .value = {.tag = STR, .as.string = text}};
    entry->value.integer_owner = &entry->value;
    *bucket = entry;
    return &entry->value;
}

/* C text has no alignment contract. Intern a copy before forming a static word. */
static const NornString *static_string_bytes(const char *text, size_t length) {
    const NornString *word = &interned_atom_span((const unsigned char *)text, length, 0)->string;
#ifdef NORN_RC_DEBUG
    constant_string_value(word);
#endif
    return word;
}

static const NornString *static_string(const char *text) {
    return static_string_bytes(text, strlen(text));
}

/* Generated literals have the same aligned length header as C static words. */
void nr_register_static_strings(const NornString *const *literals) {
#ifdef NORN_RC_DEBUG
    for (; *literals; ++literals) {
        if ((uintptr_t)*literals & 7) fail("misaligned Norn string literal");
        constant_string_value(*literals);
    }
#else
    (void)literals;
#endif
}

static void clear_atom_table(AtomEntry **table) {
    for (size_t i = 0; i < ATOM_BUCKETS; ++i) {
        while (table[i]) {
            AtomEntry *entry = table[i];
            table[i] = entry->next;
            free(entry);
        }
    }
}


/* LLVM transports a sexp word through opaque ptr calls. Only untagged
   words may be dereferenced as Value pointers. */
enum { INLINE_INTEGER_TAG = 1, INTEGER_BOX_TAG = 2, WORD_PAIR_TAG = 6 };
static const int64_t inline_integer_min = -(INT64_C(1) << 62);
static const int64_t inline_integer_max = (INT64_C(1) << 62) - 1;

typedef struct IntegerBox IntegerBox;
struct IntegerBox {
    IntegerBox *next;
    IntegerBox **previous;
    size_t references;
    int64_t value;
};
#ifdef NORN_RC_DEBUG
static IntegerBox *integer_boxes;
#endif

static void release_managed_storage(void);
static _Noreturn void norn_exit(int status);
static void check_closures(void);
static void drain_reference_queue(void);
static void retain_value(Value value);
static void release_value(Value value);
void nr_word_list_retain(struct WordPair *list);
void nr_word_list_release(struct WordPair *list);
void nr_closure_retain(struct Function *function);
void nr_closure_release(struct Function *function);

typedef struct ValueBuilder ValueBuilder;
struct ValueBuilder {
    ValueBuilder *previous;
    struct Pair *pairs;
    struct SourceBuildOwner *source_roots;
    StringBox *strings;
    EvalBinding *bindings;
    struct Function *functions;
#ifdef NORN_C_BOOTSTRAP
    Env *environments;
#endif
};
static ValueBuilder *building_values;
static struct Pair *pending_pairs;
#ifndef NORN_RC_DEBUG
enum { CELL_CACHE_LIMIT = 256 };
static struct Pair *reusable_mixed_pair;
static size_t cached_mixed_pairs;
#endif
static struct WordPair *pending_lists;
static struct Function *pending_closures;

static struct Pair *new_syntax_pair(void) {
    register_managed_cleanup();
    struct Pair *pair = NULL;
#ifndef NORN_RC_DEBUG
    pair = reusable_mixed_pair;
    if (pair) {
        reusable_mixed_pair = pair->next;
        --cached_mixed_pairs;
    }
#endif
    if (!pair) pair = allocate_managed(sizeof(*pair), MANAGED_MIXED_PAIR);
    *pair = (struct Pair){.references = 1, .as_sexp = {.tag = PAIR, .as.pair = pair}};
    return pair;
}

static struct Pair *new_interpreted_pair(void) {
    if (!building_values) fail("missing value construction scope");
    struct Pair *pair = new_syntax_pair();
    pair->next = building_values->pairs;
    building_values->pairs = pair;
    return pair;
}

enum { MIXED_CELL_KIND = WORD_KIND_MASK, DROP_MIXED_CELL = 7 };

static struct WordPair *compact_cell(struct Pair *pair) {
    return (struct WordPair *)((uintptr_t)pair & ~(uintptr_t)COMPACT_PAIR_BIT);
}

static struct Pair *compact_pair(struct WordPair *cell) {
    return (struct Pair *)((uintptr_t)cell | COMPACT_PAIR_BIT);
}

static struct Pair *make_mixed_pair(Value *head, struct Pair *tail);

static void start_building_values(ValueBuilder *builder) {
    *builder = (ValueBuilder){.previous = building_values};
    building_values = builder;
}

static void check_word_cells(void);

static void register_managed_cleanup(void) {
    static int registered;
    if (registered) return;
    if (atexit(release_managed_storage) != 0) fail("could not register reference cleanup");
    registered = 1;
}

typedef struct {
    Value view;
    size_t references;
} FloatBox;

static Value *box_float(Value value) {
    if (value.integer_owner) {
        FloatBox *box = value.integer_owner;
        if (box->references == SIZE_MAX) fail("float box reference count overflow");
        ++box->references;
        return &box->view;
    }
    register_managed_cleanup();
    FloatBox *box = allocate_managed(sizeof(*box), MANAGED_FLOAT);
    *box = (FloatBox){.view = value, .references = 1};
    box->view.integer_owner = box;
    return &box->view;
}

Value *nr_box_float(uint64_t word) { return box_float(floating(float_from_bits(word))); }
uint64_t nr_float_math(int operation, uint64_t left, uint64_t right) {
    return float_math((enum FloatMath)operation, float_from_bits(left), float_from_bits(right));
}
int64_t nr_integer_round_quotient(int operation, int64_t left, int64_t right) {
    return round_quotient((enum FloatMath)operation, left, right);
}

static void release_integer_storage(void) {
#ifdef NORN_RC_DEBUG
    if (live_objects[MANAGED_FLOAT]) {
        fprintf(stderr, "norn: %zu live float boxes at exit\n", live_objects[MANAGED_FLOAT]);
        abort();
    }
    if (live_integer_boxes) {
        fprintf(stderr, "norn: %zu live integer boxes at exit\n", live_integer_boxes);
        abort();
    }
#endif
}

static Value *box_integer(int64_t value) {
    if (value >= inline_integer_min && value <= inline_integer_max)
        return (Value *)(uintptr_t)(((uint64_t)value << 1) | INLINE_INTEGER_TAG);
    register_managed_cleanup();
    IntegerBox *box = allocate_managed(sizeof(*box), MANAGED_INTEGER);
    if (!box) fail("out of memory");
    *box = (IntegerBox){.references = 1, .value = value};
#ifdef NORN_RC_DEBUG
    box->next = integer_boxes;
    box->previous = &integer_boxes;
    if (integer_boxes) integer_boxes->previous = &box->next;
    integer_boxes = box;
#endif
    return (Value *)((uintptr_t)box | INTEGER_BOX_TAG);
}

static IntegerBox *integer_box(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if ((bits & 7) != INTEGER_BOX_TAG) return NULL;
    IntegerBox *box = (IntegerBox *)(bits & ~(uintptr_t)7);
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
#ifdef NORN_RC_DEBUG
    *box->previous = box->next;
    if (box->next) box->next->previous = box->previous;
#endif
    free_managed(box);
}

#ifdef NORN_RC_DEBUG
size_t nr_live_integer_boxes(void) { return live_integer_boxes; }
#endif

#ifdef NORN_RC_DEBUG
static StringBox *string_boxes;
#endif
#ifdef NORN_RC_DEBUG
size_t nr_live_string_boxes(void) { return live_string_boxes; }
#endif

static StringBox *checked_string_box(const NornString *word) {
    StringBox *box = string_box_word(word);
#ifdef NORN_RC_DEBUG
    if (box) {
        for (StringBox *live = string_boxes; live; live = live->next)
            if (live == box) return live;
        fail("invalid Norn string: expected a live heap string");
    }
#endif
    return box;
}

static StringBox *checked_string_reference(const NornString *word) {
    StringBox *box = checked_string_box(word);
#ifdef NORN_RC_DEBUG
    if (word && !box) {
        if (!((uintptr_t)word & 7)) {
            size_t index = ((uintptr_t)word >> 3) % ATOM_BUCKETS;
            for (AtomEntry *entry = string_literals[index]; entry; entry = entry->next)
                if (entry->value.as.string == word) return NULL;
        }
        fail("invalid Norn string: expected a registered static string");
    }
#endif
    return box;
}

void nr_retain_string(const NornString *word) {
    StringBox *box = checked_string_reference(word);
    if (!box) return;
    if (box->references == SIZE_MAX) fail("string reference count overflow");
    ++box->references;
}

void nr_release_string(const NornString *word) {
    StringBox *box = checked_string_reference(word);
    if (!box || --box->references) return;
#ifdef NORN_RC_DEBUG
    *box->previous = box->next;
    if (box->next) box->next->previous = box->previous;
#endif
    free_managed(box);
}

static const NornString *string_word(StringBox *box) {
    return (const NornString *)((uintptr_t)box | STRING_BOX_TAG);
}

static StringBox *new_string_box(size_t length) {
    if (length > INT64_MAX || length >= SIZE_MAX - sizeof(StringBox)) fail("string too long");
    register_managed_cleanup();
    StringBox *box = allocate_managed(sizeof(*box) + length + 1, MANAGED_STRING);
    *box = (StringBox){.references = 1, .string = {.length = length}};
#ifdef NORN_RC_DEBUG
    box->next = string_boxes;
    box->previous = &string_boxes;
    if (string_boxes) string_boxes->previous = &box->next;
    string_boxes = box;
#endif
    box->text[length] = 0;
    return box;
}

static StringBox *copy_string_bytes(const char *text, size_t length) {
    StringBox *box = new_string_box(length);
    if (length) memcpy(box->text, text, length);
    return box;
}

static const NornString *build_string(StringBox *box) {
    box->build_next = building_values->strings;
    building_values->strings = box;
    return string_word(box);
}

static const NornString *read_counted_string_bytes(const char *text, size_t length) {
    return build_string(copy_string_bytes(text, length));
}

static const NornString *read_counted_string(const char *text) {
    return read_counted_string_bytes(text, strlen(text));
}

int64_t nr_string_length(const NornString *word) {
    return (int64_t)string_length(word);
}

int64_t nr_string_byte(const NornString *word, int64_t index) {
    if (index < 0 || (uint64_t)index >= string_length(word))
        fail("string byte index out of bounds");
    return ((const unsigned char *)string_text(word))[index];
}

static StringBox *substring(const NornString *word, int64_t start, int64_t end) {
    if (start < 0 || end < start || (uint64_t)end > string_length(word))
        fail("string subseq bounds out of range");
    return copy_string_bytes(string_text(word) + start, (size_t)(end - start));
}

const NornString *nr_string_subseq(const NornString *word, int64_t start, int64_t end) {
    return string_word(substring(word, start, end));
}

const NornString *nr_string_subseq_from(const NornString *word, int64_t start) {
    return nr_string_subseq(word, start, nr_string_length(word));
}

static const NornString *string_value(Value value) {
    if (value.tag != STR) fail("expected a string");
    return value.as.string;
}

static StringBox *join_strings(Value list) {
    size_t length = 0;
    for (Value cursor = list; cursor.tag != NIL; cursor = prim_cdr(&cursor)) {
        size_t size = string_length(string_value(prim_car(&cursor)));
        if (size > INT64_MAX - length) fail("string too long");
        length += size;
    }
    StringBox *box = new_string_box(length);
    char *destination = box->text;
    for (; list.tag != NIL; list = prim_cdr(&list)) {
        const NornString *word = string_value(prim_car(&list));
        size_t size = string_length(word);
        memcpy(destination, string_text(word), size);
        destination += size;
    }
    return box;
}

const NornString *nr_join_strings(struct WordPair *list) {
    return string_word(join_strings(typed_list(list, WORD_STRING)));
}

static StringBox *integer_string(int64_t number) {
    char text[sizeof("-9223372036854775808")];
    int length = snprintf(text, sizeof(text), "%" PRId64, number);
    if (length < 0 || (size_t)length >= sizeof(text)) fail("integer formatting failed");
    return copy_string_bytes(text, (size_t)length);
}

const NornString *nr_integer_to_string(int64_t number) {
    return string_word(integer_string(number));
}

static Value prim_length(const Value *args) {
    Value value = args[0];
    if (value.tag == STR) return integer(nr_string_length(value.as.string));
    int64_t length = 0;
    for (; value.tag != NIL; value = prim_cdr(&value)) {
        if (value.tag != PAIR && value.tag != TYPED_LIST) fail("length expects a string or list");
        ++length;
    }
    return integer(length);
}

static Value prim_string_byte(const Value *args) {
    return integer(nr_string_byte(string_value(args[0]), number(args[1])));
}

static Value prim_string_subseq(const Value *args) {
    return string(build_string(substring(string_value(args[0]), number(args[1]), number(args[2]))));
}

static Value prim_string_subseq_from(const Value *args) {
    const NornString *word = string_value(args[0]);
    return string(build_string(substring(word, number(args[1]), nr_string_length(word))));
}

static Value prim_join_strings(const Value *args) {
    return string(build_string(join_strings(args[0])));
}

const NornString *nr_float_to_string(uint64_t word) {
    char text[32];
    format_float(float_from_bits(word), text);
    return string_word(copy_string_bytes(text, strlen(text)));
}
static Value prim_float_to_string(const Value *args) {
    if (args[0].tag != FLT) fail("expected a float");
    char text[32];
    format_float(args[0].as.floating, text);
    return string(read_counted_string_bytes(text, strlen(text)));
}

static Value prim_integer_to_string(const Value *args) {
    return string(build_string(integer_string(number(args[0]))));
}

static void check_strings(void) {
#ifdef NORN_RC_DEBUG
    if (live_string_boxes) {
        fprintf(stderr, "norn: %zu live strings at exit\n", live_string_boxes);
        abort();
    }
#endif
}

typedef struct {
    const char *name;
    int64_t kind;
    uint64_t word;
} RecordField;

typedef struct NativeRecord {
    size_t references, size;
    const char *name, *variant, *signature;
    const char *error_file;
    uint64_t error_line;
    struct NativeRecord *pending;
    Value as_sexp;
    RecordField fields[];
} NativeRecord;

static NativeRecord *pending_records;
void nr_record_retain(NativeRecord *record) {
    if (record->references == SIZE_MAX) fail("record reference count overflow");
    ++record->references;
}
void nr_record_release(NativeRecord *record) {
    if (--record->references) return;
    record->pending = pending_records;
    pending_records = record;
    drain_reference_queue();
}
Value *nr_box_record(NativeRecord *record) { return &record->as_sexp; }

/* Compiler AST. List primitives expose a borrowed view over these nodes,
   while macros continue to build and inspect ordinary mixed lists. */
typedef struct SourceNode SourceNode;
typedef enum { SOURCE_INTEGER, SOURCE_SYMBOL, SOURCE_FORM, SOURCE_DATUM } SourceKind;
struct SourceNode {
    Value view;
    size_t references;
    SourceKind kind;
    union {
        int64_t integer;
        const char *symbol;
        SourceNode *form;
        Value *datum;
    } child;
    SourceNode *sibling, *pending;
};
typedef struct SourceBuildOwner {
    SourceNode *root;
    struct SourceBuildOwner *next;
} SourceBuildOwner;
static SourceNode *pending_sources;
static Value sexp_value(Value *word);

static SourceNode *source_node(struct Pair *pair) {
    return (SourceNode *)((uintptr_t)pair & ~(uintptr_t)SOURCE_NODE_BIT);
}
static void retain_source_node(SourceNode *node) {
    if (node->references == SIZE_MAX) fail("source tree reference count overflow");
    ++node->references;
}
static void queue_source_node(SourceNode *node) {
    if (node && --node->references == 0) {
        node->pending = pending_sources;
        pending_sources = node;
    }
}
static Value source_node_first(struct Pair *pair) {
    SourceNode *node = source_node(pair);
    switch (node->kind) {
    case SOURCE_INTEGER: return integer(node->child.integer);
    case SOURCE_SYMBOL: return symbol(node->child.symbol);
    case SOURCE_FORM: return node->child.form->view;
    case SOURCE_DATUM: return sexp_value(node->child.datum);
    }
    fail("invalid compiler source node");
}
static Value source_node_rest(struct Pair *pair) {
    SourceNode *sibling = source_node(pair)->sibling;
    return sibling ? sibling->view : nil();
}

static void retain_value(Value value) {
    switch (value.tag) {
    case FLT:
        if (value.integer_owner) (void)box_float(value);
        break;
    case INT:
        if (value.integer_owner) nr_integer_box_retain(value.integer_owner);
        break;
    case STR: nr_retain_string(value.as.string); break;
    case PAIR:
        if (is_source_node(value.as.pair)) {
            retain_source_node(source_node(value.as.pair));
            break;
        }
        if (is_compact_pair(value.as.pair)) {
            nr_word_list_retain(compact_cell(value.as.pair));
            break;
        }
        if (value.as.pair->references) {
            if (value.as.pair->references == SIZE_MAX) fail("list reference count overflow");
            ++value.as.pair->references;
        }
        break;
    case TYPED_LIST: nr_word_list_retain(value.as.typed_list); break;
    case FN: nr_closure_retain(value.as.function); break;
    case RECORD: nr_record_retain(value.as.record); break;
    default: break;
    }
}

static void release_value(Value value) {
    switch (value.tag) {
    case FLT: {
        FloatBox *box = value.integer_owner;
        if (box && --box->references == 0) free_managed(box);
        break;
    }
    case INT:
        if (value.integer_owner) nr_integer_box_release(value.integer_owner);
        break;
    case STR: nr_release_string(value.as.string); break;
    case PAIR: {
        struct Pair *pair = value.as.pair;
        if (is_source_node(pair)) {
            queue_source_node(source_node(pair));
            if (pending_sources) drain_reference_queue();
            break;
        }
        if (is_compact_pair(pair)) {
            nr_word_list_release(compact_cell(pair));
            break;
        }
        if (pair->references && --pair->references == 0) {
            pair->next = pending_pairs;
            pending_pairs = pair;
            drain_reference_queue();
        }
        break;
    }
    case TYPED_LIST: nr_word_list_release(value.as.typed_list); break;
    case FN: nr_closure_release(value.as.function); break;
    case RECORD: nr_record_release(value.as.record); break;
    default: break;
    }
}

static void *allocate_macro_data(size_t size) {
    register_managed_cleanup();
    return allocate_managed(size, MANAGED_MACRO_DATA);
}
static void free_macro_data(void *ptr) { free_managed(ptr); }

static EvalBinding *native_macro_binding(EvalBinding *env, const char *name, Value value) {
    EvalBinding *binding = allocate_macro_data(sizeof(*binding));
    EvalFlags *flags = allocate_macro_data(sizeof(*flags));
    *flags = (EvalFlags){.references = 1};
    retain_value(value);
    *binding = (EvalBinding){.name = name, .value = value, .next = env,
                             .temporary_next = building_values->bindings, .flags = flags};
    building_values->bindings = binding;
    return binding;
}

static void release_macro_binding(EvalBinding *binding) {
    release_value(binding->value);
    if (--binding->flags->references == 0) free_macro_data(binding->flags);
    free_macro_data(binding);
}

static Value native_macro_closure(Value args, EvalBinding *env, MacroContext *context) {
    register_managed_cleanup();
    struct Function *function = allocate_managed(sizeof(*function) + sizeof(struct EvalFunction),
                                                 MANAGED_CLOSURE);
    struct EvalFunction *code = (struct EvalFunction *)(function + 1);
    *code = (struct EvalFunction){.params = first(args), .body = rest(args), .context = context};
    retain_value(code->params);
    retain_value(code->body);

    /* The macro interpreter deals in sexp, so a captured binding may never
       change. Snapshot its references and share the mutation flags. */
    EvalBinding **tail = &code->env;
    for (; env; env = env->next) {
        EvalBinding *capture = allocate_macro_data(sizeof(*capture));
        retain_value(env->value);
        if (env->flags->references == SIZE_MAX) fail("macro capture count overflow");
        ++env->flags->references;
        *capture = (EvalBinding){.name = env->name, .value = env->value, .flags = env->flags};
        *tail = capture;
        tail = &capture->next;
    }
    *function = (struct Function){.references = 1, .interpreted = code,
                                  .as_sexp = {.tag = FN, .as.function = function},
                                  .build_next = building_values->functions};
    building_values->functions = function;
    return function->as_sexp;
}

#ifdef NORN_C_BOOTSTRAP
static void *bootstrap_record(size_t size) {
    register_managed_cleanup();
    return allocate_managed(size, MANAGED_BOOTSTRAP);
}

static inline Env *bind_value(Env *outer, int id, Value value) {
    Env *env = bootstrap_record(sizeof(*env));
    *env = (Env){.id = id, .value = value, .outer = outer,
                 .temporary_next = building_values->environments};
    building_values->environments = env;
    return env;
}

static inline Value closure(size_t arity, Body body, Env *env) {
    register_managed_cleanup();
    struct Function *function = allocate_managed(sizeof(*function), MANAGED_CLOSURE);
    *function = (struct Function){.arity = arity, .body = body, .env = env, .references = 1,
                                  .as_sexp = {.tag = FN, .as.function = function},
                                  .build_next = building_values->functions};
    building_values->functions = function;
    return function->as_sexp;
}
#endif

static void finish_building_values(ValueBuilder *builder) {
    building_values = builder->previous;
    for (struct Pair *pair = builder->pairs; pair; pair = pair->next) {
        if (pair->first.tag == INT && !pair->first.integer_owner &&
            (pair->first.as.integer < inline_integer_min || pair->first.as.integer > inline_integer_max))
            pair->first.integer_owner = box_integer(pair->first.as.integer);
        else
            retain_value(pair->first);
        retain_value(pair->rest);
    }
    while (builder->pairs) {
        struct Pair *pair = builder->pairs;
        builder->pairs = pair->next;
        release_value(pair->as_sexp);
    }
    while (builder->source_roots) {
        SourceBuildOwner *owner = builder->source_roots;
        builder->source_roots = owner->next;
        queue_source_node(owner->root);
        free_managed(owner);
    }
    if (pending_sources) drain_reference_queue();
    while (builder->bindings) {
        EvalBinding *binding = builder->bindings;
        builder->bindings = binding->temporary_next;
        release_macro_binding(binding);
    }
    while (builder->functions) {
        struct Function *function = builder->functions;
        builder->functions = function->build_next;
        nr_closure_release(function);
    }
    while (builder->strings) {
        StringBox *box = builder->strings;
        builder->strings = box->build_next;
        nr_release_string(string_word(box));
    }
#ifdef NORN_C_BOOTSTRAP
    while (builder->environments) {
        Env *env = builder->environments;
        builder->environments = env->temporary_next;
        free_managed(env);
    }
#endif
}

static Value *typed_list_word(struct WordPair *list) {
    return list ? (Value *)((uintptr_t)list | WORD_PAIR_TAG) : &static_nil;
}

static void initialize_source_path(const char *filename) {
    if (!filename) {
        source_path_string = static_string("<stdin>");
        return;
    }
    source_filename = filename;
    ValueBuilder builder;
    start_building_values(&builder);
    source_path_string = read_counted_string(filename);
    nr_retain_string(source_path_string);
    finish_building_values(&builder);
}

static Value sexp_value(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if (bits & INLINE_INTEGER_TAG) {
        uint64_t payload = bits >> 1;
        if (payload & (UINT64_C(1) << 62))
            return integer(-(int64_t)((UINT64_C(1) << 63) - payload));
        return integer((int64_t)payload);
    }
    if ((bits & 7) == WORD_PAIR_TAG) {
        struct WordPair *cell = (struct WordPair *)(bits & ~(uintptr_t)7);
        if ((cell->metadata & WORD_KIND_MASK) == MIXED_CELL_KIND)
            return (Value){.tag = PAIR, .as.pair = compact_pair(cell)};
        return (Value){.tag = TYPED_LIST, .as.typed_list = cell};
    }
    if (checked_string_box((const NornString *)word)) return string((const NornString *)word);
    IntegerBox *box = integer_box(word);
    if (!box) return *word;
    Value value = integer(box->value);
    value.integer_owner = word;
    return value;
}

static Value *box(Value value) {
    if (value.tag == FLT) return box_float(value);
    if (value.tag == INT) {
        if (!value.integer_owner) return box_integer(value.as.integer);
        nr_integer_box_retain(value.integer_owner);
        return value.integer_owner;
    }
    if (value.tag != PAIR && value.integer_owner) return value.integer_owner;
    if (value.tag == PAIR && is_source_node(value.as.pair)) {
        SourceNode *node = source_node(value.as.pair);
        retain_source_node(node);
        if (value.source_line) node->view.source_line = value.source_line;
        return &node->view;
    }
    if (value.tag == PAIR && is_compact_pair(value.as.pair)) {
        retain_value(value);
        if (!value.source_line) return typed_list_word(compact_cell(value.as.pair));
        /* A source location is a view over the cell, with its own owner. */
        struct Pair *located = new_syntax_pair();
        located->first = value;
        located->as_sexp.source_line = value.source_line;
        located->as_sexp.integer_owner = value.as.pair;
        return &located->as_sexp;
    }
    if (value.tag == PAIR && value.as.pair->as_sexp.tag == PAIR) {
        retain_value(value);
        if (value.source_line && value.as.pair->references)
            value.as.pair->as_sexp.source_line = value.source_line;
        return &value.as.pair->as_sexp;
    }
    if (value.tag == TYPED_LIST) {
        retain_value(value);
        return typed_list_word(value.as.typed_list);
    }
    if (value.tag == RECORD) {
        nr_record_retain(value.as.record);
        return nr_box_record(value.as.record);
    }
    if (value.tag == FN) {
        retain_value(value);
        return &value.as.function->as_sexp;
    }
    if (value.tag == STR && string_box_word(value.as.string)) {
        nr_retain_string(value.as.string);
        return (Value *)value.as.string;
    }
    switch (value.tag) {
    case NIL: return &static_nil;
    case END: return &static_end;
    case SYM:
        if (strcmp(value.as.symbol, "t") == 0) return &static_true;
        return interned_symbol(value.as.symbol);
    case STR: return constant_string_value(value.as.string);
    default: fail("invalid native value");
    }
}

static SourceNode *lower_source_node(Value form) {
    SourceNode *root = NULL, **link = &root;
    while (form.tag == PAIR || form.tag == TYPED_LIST) {
        if (form.tag == PAIR && is_source_node(form.as.pair)) {
            *link = source_node(form.as.pair);
            retain_source_node(*link);
            break;
        }
        SourceNode *node = allocate_managed(sizeof(*node), MANAGED_SOURCE_NODE);
        *node = (SourceNode){
            .view = {.tag = PAIR, .as.pair = (struct Pair *)((uintptr_t)node | SOURCE_NODE_BIT),
                     .source_line = form.source_line},
            .references = 1
        };
        Value head = prim_car(&form);
        if (head.tag == INT && head.as.integer >= inline_integer_min && head.as.integer <= inline_integer_max) {
            node->kind = SOURCE_INTEGER;
            node->child.integer = head.as.integer;
        } else if (head.tag == SYM) {
            node->kind = SOURCE_SYMBOL;
            node->child.symbol = head.as.symbol;
        } else if (head.tag == PAIR || head.tag == TYPED_LIST) {
            node->kind = SOURCE_FORM;
            node->child.form = lower_source_node(head);
        } else {
            node->kind = SOURCE_DATUM;
            node->child.datum = box(head);
        }
        *link = node;
        link = &node->sibling;
        form = prim_cdr(&form);
    }
    if (form.tag != NIL && form.tag != PAIR) fail("expected a proper compiler source tree");
    return root;
}
static Value prim_program_tree(const Value *args) {
    register_managed_cleanup();
    SourceNode *root = lower_source_node(args[0]);
    Value result = root ? root->view : nil();
    /* The normal primitive wrapper boxes the result, acquiring its owner.
       Keep the initial owner on its builder until boxing has completed. */
    if (root) {
        SourceBuildOwner *owner = allocate_managed(sizeof(*owner), MANAGED_SOURCE_NODE);
        *owner = (SourceBuildOwner){root, building_values->source_roots};
        building_values->source_roots = owner;
    }
    return result;
}

void nr_sexp_retain(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if (bits & INLINE_INTEGER_TAG) return;
    switch (bits & 7) {
    case WORD_PAIR_TAG:
        nr_word_list_retain((struct WordPair *)(bits & ~(uintptr_t)7));
        break;
    case INTEGER_BOX_TAG: nr_integer_box_retain(word); break;
    case STRING_BOX_TAG: nr_retain_string((const NornString *)word); break;
    default: retain_value(*word); break;
    }
}

void nr_sexp_release(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if (bits & INLINE_INTEGER_TAG) return;
    switch (bits & 7) {
    case WORD_PAIR_TAG:
        nr_word_list_release((struct WordPair *)(bits & ~(uintptr_t)7));
        break;
    case INTEGER_BOX_TAG: nr_integer_box_release(word); break;
    case STRING_BOX_TAG: nr_release_string((const NornString *)word); break;
    default: release_value(*word); break;
    }
}

int64_t nr_sexp_length(Value *word) {
    Value value = sexp_value(word);
    return prim_length(&value).as.integer;
}

Value *nr_nil(void) { return &static_nil; }
Value *nr_integer(int64_t n) { return box_integer(n); }
Value *nr_symbol(const char *s) { return box(symbol(s)); }
Value *nr_string(const NornString *s) {
    if (checked_string_reference(s)) return (Value *)s;
    return box(string(s));
}
const NornString *nr_unbox_string(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag != STR) fail("expected a string");
    nr_retain_string(decoded.as.string);
    return decoded.as.string;
}
const char *nr_unbox_symbol(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return NULL;
    if (decoded.tag != SYM) fail("expected a symbol");
    return decoded.as.symbol;
}
int64_t nr_divide_integer(int64_t x, int64_t y) { return checked_divide(x, y); }
int nr_string_equal(const NornString *left, const NornString *right) {
    (void)checked_string_reference(left);
    (void)checked_string_reference(right);
    return equal_strings(left, right);
}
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
        return (Value){.tag = TYPED_LIST, .as.typed_list = (struct WordPair *)(bits & ~(uintptr_t)1)};
    return (Value){.tag = PAIR, .as.pair = list};
}

static Value compact_first(struct Pair *pair) {
    return sexp_value((Value *)(uintptr_t)compact_cell(pair)->head);
}
static Value compact_rest(struct Pair *pair) {
    return list_as_sexp((struct Pair *)compact_cell(pair)->tail);
}

struct Pair *nr_print_mixed_list(struct Pair *list) {
    print_value(list_as_sexp(list));
    return list;
}

void nr_mixed_list_retain(struct Pair *list) {
    const uintptr_t bits = (uintptr_t)list;
    if (!bits) return;
    if (bits & 1) nr_word_list_retain((struct WordPair *)(bits & ~(uintptr_t)1));
    else if (is_compact_pair(list)) nr_word_list_retain(compact_cell(list));
    else if (is_source_node(list)) retain_source_node(source_node(list));
    else if (list->references) {
        if (list->references == SIZE_MAX) fail("list reference count overflow");
        ++list->references;
    }
}

void nr_mixed_list_release(struct Pair *list) {
    const uintptr_t bits = (uintptr_t)list;
    if (!bits) return;
    if (bits & 1) nr_word_list_release((struct WordPair *)(bits & ~(uintptr_t)1));
    else if (is_compact_pair(list)) nr_word_list_release(compact_cell(list));
    else if (is_source_node(list)) {
        queue_source_node(source_node(list));
        if (pending_sources) drain_reference_queue();
    } else if (list->references && --list->references == 0) {
        list->next = pending_pairs;
        pending_pairs = list;
        drain_reference_queue();
    }
}
struct Pair *nr_unbox_list(Value *value) {
    Value decoded = sexp_value(value);
    struct Pair *list = list_view(decoded);
    retain_value(decoded);
    return list;
}
Value *nr_check_sexp_list(Value *value) {
    (void)list_view(sexp_value(value));
    return value;
}
int nr_is_end(Value *value) { return sexp_value(value).tag == END; }
struct Pair *nr_take_list(Value *value) { return list_view(sexp_value(value)); }
Value *nr_box_list(struct Pair *list) {
    const uintptr_t bits = (uintptr_t)list;
    if (!bits) return &static_nil;
    if (bits & 1) return typed_list_word((struct WordPair *)(bits & ~(uintptr_t)1));
    if (is_compact_pair(list)) return typed_list_word(compact_cell(list));
    if (is_source_node(list)) return &source_node(list)->view;
    return &list->as_sexp;
}
int nr_is_integer(Value *value) { return sexp_value(value).tag == INT; }
int nr_is_float(Value *value) { return sexp_value(value).tag == FLT; }
uint64_t nr_unbox_float(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag != FLT) fail("expected a float");
    return float_bits(decoded.as.floating);
}
int nr_is_string(Value *value) { return sexp_value(value).tag == STR; }
int nr_is_symbol(Value *value) {
    enum Tag tag = sexp_value(value).tag;
    return tag == SYM || tag == NIL;
}
int nr_is_pair(Value *value) { return prim_consp((Value[]){sexp_value(value)}).tag != NIL; }
int nr_equal_deep_sexp(Value *left, Value *right) {
    return equal_values(sexp_value(left), sexp_value(right));
}
int nr_equal_sexp(Value *left, Value *right) {
#ifndef NORN_RC_DEBUG
    if (left == right) return 1;
    if (!(((uintptr_t)left | (uintptr_t)right) & 7) && left->tag == SYM && right->tag == SYM)
        return strcmp(left->as.symbol, right->as.symbol) == 0;
#endif
    return truth(prim_eql((Value[]){sexp_value(left), sexp_value(right)}));
}
Value *nr_list_car(struct Pair *list) {
    static Value empty = {.tag = NIL};
    if (!list) return &empty;
    if (is_compact_pair(list) && !((uintptr_t)list & 1)) {
        Value *head = (Value *)(uintptr_t)compact_cell(list)->head;
        nr_sexp_retain(head);
        return head;
    }
    if (!((uintptr_t)list & 1)) return box(first(list_as_sexp(list)));
    Value value = list_as_sexp(list);
    return box(prim_car(&value));
}
struct Pair *nr_peek_list(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if ((bits & 7) == WORD_PAIR_TAG) {
        struct WordPair *cell = (struct WordPair *)(bits & ~(uintptr_t)7);
        if ((cell->metadata & WORD_KIND_MASK) == MIXED_CELL_KIND)
            return compact_pair(cell);
        return (struct Pair *)((uintptr_t)cell | 1);
    }
    if (!(bits & 7)) return list_view(*word);
    return list_view(sexp_value(word));
}
struct Pair *nr_borrowed_list_cdr(struct Pair *list) {
    if (!list) return NULL;
    struct Pair *tail;
    if ((uintptr_t)list & 1) {
        struct WordPair *next = ((struct WordPair *)((uintptr_t)list & ~(uintptr_t)1))->tail;
        tail = next ? (struct Pair *)((uintptr_t)next | 1) : NULL;
    } else if (is_compact_pair(list)) {
        tail = (struct Pair *)compact_cell(list)->tail;
    } else if (is_source_node(list)) {
        SourceNode *next = source_node(list)->sibling;
        tail = next ? next->view.as.pair : NULL;
    } else {
        tail = list_view(rest(list_as_sexp(list)));
    }
    nr_mixed_list_retain(tail);
    return tail;
}
struct Pair *nr_list_cons(Value *head, struct Pair *tail) {
    return make_mixed_pair(head, tail);
}
_Noreturn void nr_scalar_error(const char *message) { fail(message ? message : "nil"); }

#ifndef NORN_RC_DEBUG
static struct WordPair *reusable_pair;
static size_t cached_word_pairs;
#endif
#ifdef NORN_RC_DEBUG
size_t nr_live_typed_pairs(void) { return live_typed_pairs; }
#endif
static struct WordPair *new_word_cell(uint64_t head, struct WordPair *tail, unsigned kind) {
    register_managed_cleanup();
    struct WordPair *pair = NULL;
#ifndef NORN_RC_DEBUG
    pair = reusable_pair;
    if (pair) {
        reusable_pair = pair->tail;
        --cached_word_pairs;
    }
#endif
    if (!pair) pair = allocate_managed(sizeof(*pair), MANAGED_TYPED_PAIR);
    if (!pair) fail("out of memory");
    *pair = (struct WordPair){.head = head, .tail = tail, .metadata = WORD_REFERENCE + kind};
    return pair;
}

static struct Pair *make_mixed_pair(Value *head, struct Pair *tail) {
    return compact_pair(new_word_cell((uintptr_t)head, (struct WordPair *)tail, MIXED_CELL_KIND));
}

static Value *take_read_value(Value value) {
    if (value.tag == PAIR && is_compact_pair(value.as.pair))
        return typed_list_word(compact_cell(value.as.pair));
    return box(value);
}

static Value read_compact_list(Reader *r, unsigned depth) {
    struct Pair *head = NULL;
    struct WordPair *last = NULL;
    whitespace(r);
    while (r->ch != ')') {
        if (r->ch == EOF) read_error(r, "unterminated list");
        Value *item = take_read_value(read_form(r, depth + 1));
        struct Pair *cell = make_mixed_pair(item, NULL);
        if (last) last->tail = (struct WordPair *)(uintptr_t)cell;
        else head = cell;
        last = compact_cell(cell);
        whitespace(r);
    }
    advance(r);
    return head ? (Value){.tag = PAIR, .as.pair = head} : nil();
}

static Value read_compact_quote(const char *operator, Value operand) {
    struct Pair *tail = make_mixed_pair(take_read_value(operand), NULL);
    struct Pair *head = make_mixed_pair(interned_symbol(operator), tail);
    return (Value){.tag = PAIR, .as.pair = head};
}

static unsigned word_cell_kind(uint64_t element_type) {
    unsigned kind = 0;
    while (element_type % WORD_TYPE_BASE == WORD_LIST) {
        kind += 5;
        element_type /= WORD_TYPE_BASE;
    }
    if (element_type == WORD_FLOAT) kind += 4;
    else if (element_type >= WORD_INT && element_type <= WORD_STRING) kind += (unsigned)element_type - 1;
    else fail("invalid typed list element type");
    if (kind >= MIXED_CELL_KIND) fail("invalid typed list element type");
    return kind;
}

struct WordPair *nr_word_cons(uint64_t head, struct WordPair *tail, uint64_t element_type) {
    return new_word_cell(head, tail, word_cell_kind(element_type));
}
typedef struct ListPosition ListPosition;
struct ListPosition { const ListPosition *parent; size_t index; };

static inline void print_list_position(const ListPosition *position) {
    if (!position) return;
    print_list_position(position->parent);
    fprintf(stderr, "[%zu]", position->index);
}
static void checked_list_error(const ListPosition *position, const char *expected) {
    fputs("norn: checked-list: ", stderr);
    if (position) {
        fputs("element ", stderr);
        print_list_position(position);
        fputs(": ", stderr);
    }
    fprintf(stderr, "expected %s\n", expected);
}

static int copy_checked_list(Value list, uint64_t type, struct WordPair **output,
                             const ListPosition *position) {
    struct WordPair *result = NULL;
    struct WordPair **tail = &result;
    ListPosition element = {position, 0};
    unsigned kind = word_cell_kind(type);
    while (list.tag != NIL) {
        if (list.tag != PAIR && list.tag != TYPED_LIST) {
            checked_list_error(position, "a proper list");
            goto failed;
        }
        struct WordPair *compact = list.tag == PAIR && is_compact_pair(list.as.pair)
                                       ? compact_cell(list.as.pair) : NULL;
        Value value = compact ? sexp_value((Value *)(uintptr_t)compact->head) : prim_car(&list);
        ++element.index;
        uint64_t word;
        const char *expected;
        switch (type % WORD_TYPE_BASE) {
        case WORD_FLOAT:
            expected = "a float";
            if (value.tag != FLT) goto wrong_element;
            word = float_bits(value.as.floating);
            break;
        case WORD_INT:
            expected = "a fixnum";
            if (value.tag != INT) goto wrong_element;
            word = (uint64_t)value.as.integer;
            break;
        case WORD_BOOL:
            expected = "a boolean";
            if (value.tag != NIL && (value.tag != SYM || strcmp(value.as.symbol, "t") != 0))
                goto wrong_element;
            word = value.tag != NIL;
            break;
        case WORD_SYMBOL:
            expected = "a symbol";
            if (value.tag != SYM && value.tag != NIL) goto wrong_element;
            word = value.tag == SYM ? (uintptr_t)value.as.symbol : 0;
            break;
        case WORD_STRING:
            expected = "a string";
            if (value.tag != STR) goto wrong_element;
            nr_retain_string(value.as.string);
            word = (uintptr_t)value.as.string;
            break;
        case WORD_LIST: {
            struct WordPair *nested;
            if (!copy_checked_list(value, type / WORD_TYPE_BASE, &nested, &element)) goto failed;
            word = (uintptr_t)nested;
            break;
        }
        default: fail("invalid checked-list element type");
        }
        *tail = new_word_cell(word, NULL, kind);
        tail = &(*tail)->tail;
        if (compact) list = list_as_sexp((struct Pair *)compact->tail);
        else list = prim_cdr(&list);
        continue;

    wrong_element:
        checked_list_error(&element, expected);
        goto failed;
    }
    *output = result;
    return 1;

failed:
    nr_word_list_release(result);
    return 0;
}

struct WordPair *nr_checked_list(Value *value, uint64_t element_type) {
    struct WordPair *result;
    if (!copy_checked_list(sexp_value(value), element_type, &result, NULL)) NORN_EXIT(1);
    return result;
}
void nr_word_list_retain(struct WordPair *list) {
    if (!list) return;
    /* The top metadata block marks immutable, uncounted literal cells. */
    if (list->metadata > UINT64_MAX - WORD_REFERENCE) return;
    if (list->metadata > INT64_MAX - WORD_REFERENCE) fail("list reference count overflow");
    list->metadata += WORD_REFERENCE;
}
static void queue_dead_list(struct WordPair **pending, struct WordPair *list) {
    if (!list || list->metadata > UINT64_MAX - WORD_REFERENCE) return;
    list->metadata -= WORD_REFERENCE;
    if (list->metadata >= WORD_REFERENCE) return;
    /* A dead cell needs only its destructor kind and its work-list link. */
    unsigned kind = list->metadata;
    unsigned drop = kind == MIXED_CELL_KIND ? DROP_MIXED_CELL : (kind >= 5 ? WORD_LIST : (kind == 4 ? WORD_FLOAT : kind + 1));
    list->metadata = (uintptr_t)*pending | drop;
    *pending = list;
}
void nr_word_list_release(struct WordPair *list) {
    queue_dead_list(&pending_lists, list);
    if (pending_lists) drain_reference_queue();
}
static void recycle_word_cell(struct WordPair *dead) {
#ifndef NORN_RC_DEBUG
    if (cached_word_pairs < CELL_CACHE_LIMIT) {
        dead->tail = reusable_pair;
        reusable_pair = dead;
        ++cached_word_pairs;
        return;
    }
#endif
    free_managed(dead);
}
static void destroy_word_pair(struct WordPair *dead) {
    unsigned drop = dead->metadata & 7;
    if (drop == DROP_MIXED_CELL) {
        nr_sexp_release((Value *)(uintptr_t)dead->head);
        nr_mixed_list_release((struct Pair *)dead->tail);
    } else {
        queue_dead_list(&pending_lists, dead->tail);
        if (drop == WORD_LIST)
            queue_dead_list(&pending_lists, (struct WordPair *)(uintptr_t)dead->head);
        else if (drop == WORD_STRING)
            nr_release_string((const NornString *)(uintptr_t)dead->head);
    }
    recycle_word_cell(dead);
}
uint64_t nr_word_car(struct WordPair *list) {
    if (!list) fail("car of an empty typed list");
    return list->head;
}
struct WordPair *nr_take_word_cdr(struct WordPair *list) {
    if (!list) return NULL;
    struct WordPair *tail = list->tail;
    if (list->metadata > UINT64_MAX - WORD_REFERENCE) return tail;
    if (list->metadata < 2 * WORD_REFERENCE) {
        unsigned kind = list->metadata & WORD_KIND_MASK;
        if (kind >= 5) nr_word_list_release((struct WordPair *)(uintptr_t)list->head);
        else if (kind + 1 == WORD_STRING) nr_release_string((const NornString *)(uintptr_t)list->head);
        recycle_word_cell(list);
    } else {
        nr_word_list_retain(tail);
        list->metadata -= WORD_REFERENCE;
    }
    return tail;
}
struct Pair *nr_take_mixed_cdr(struct Pair *list) {
    if (!list) return NULL;
    if ((uintptr_t)list & 1) {
        struct WordPair *tail = nr_take_word_cdr((struct WordPair *)((uintptr_t)list & ~(uintptr_t)1));
        return tail ? (struct Pair *)((uintptr_t)tail | 1) : NULL;
    }
    if (is_source_node(list)) {
        SourceNode *node = source_node(list);
        SourceNode *tail = node->sibling;
        if (node->references == 1) node->sibling = NULL;
        else if (tail) retain_source_node(tail);
        queue_source_node(node);
        if (pending_sources) drain_reference_queue();
        return tail ? tail->view.as.pair : NULL;
    }
    if (is_compact_pair(list)) {
        struct WordPair *cell = compact_cell(list);
        struct Pair *tail = (struct Pair *)cell->tail;
        if (cell->metadata < 2 * WORD_REFERENCE) cell->tail = NULL;
        else nr_mixed_list_retain(tail);
        nr_word_list_release(cell);
        return tail;
    }
    Value value = list_as_sexp(list);
    Value tail = rest(value);
    if (list->references == 1 && pair_identity(list) == list) list->rest = nil();
    else retain_value(tail);
    release_value(value);
    return list_view(tail);
}
static void check_lists(void) {
#ifndef NORN_RC_DEBUG
    while (reusable_pair) {
        struct WordPair *cell = reusable_pair;
        reusable_pair = cell->tail;
        free_managed(cell);
    }
    while (reusable_mixed_pair) {
        struct Pair *cell = reusable_mixed_pair;
        reusable_mixed_pair = cell->next;
        free_managed(cell);
    }
    cached_word_pairs = cached_mixed_pairs = 0;
#else
    if (live_typed_pairs || live_mixed_pairs) {
        fprintf(stderr, "norn: %zu live typed pairs and %zu live mixed pairs at exit\n",
                live_typed_pairs, live_mixed_pairs);
        abort();
    }
#endif
}

Value *nr_box_word_list(struct WordPair *list, uint64_t element_type) {
    (void)element_type;
    return typed_list_word(list);
}

typedef struct GlobalRoot GlobalRoot;
struct GlobalRoot {
    uint64_t *address;
    int kind;
    GlobalRoot *next;
};
static GlobalRoot *global_roots;

static void release_global_reference(uint64_t value, int kind) {
    switch (kind) {
    case 0: nr_sexp_release((Value *)(uintptr_t)value); break;
    case 1: nr_word_list_release((struct WordPair *)(uintptr_t)value); break;
    case 2: nr_closure_release((struct Function *)(uintptr_t)value); break;
    case 3: nr_release_string((const NornString *)(uintptr_t)value); break;
    case 4: nr_mixed_list_release((struct Pair *)(uintptr_t)value); break;
    case 5: nr_record_release((NativeRecord *)(uintptr_t)value); break;
    }
}

typedef struct NativeArray {
    uint64_t length;
    int element_kind;
    uint64_t items[];
} NativeArray;
_Static_assert(offsetof(NativeArray, items) == 16, "LLVM array layout");

#ifdef __APPLE__
/* The legacy cblas ABI uses signed int dimensions. Resolve the system
   framework lazily so linking and nonnumeric programs need no extra flags. */
typedef void (*NornDgemm)(int, int, int, int, int, int,
                          double, const double *, int, const double *, int,
                          double, double *, int);
static pthread_once_t dgemm_once = PTHREAD_ONCE_INIT;
static NornDgemm dgemm;

static void load_dgemm(void) {
    if (getenv("NORN_DISABLE_ACCELERATE")) return;
    void *library = dlopen("/System/Library/Frameworks/Accelerate.framework/Accelerate",
                           RTLD_LAZY | RTLD_LOCAL);
    if (!library) return;
    void *address = dlsym(library, "cblas_dgemm");
    if (!address) {
        dlclose(library);
        return;
    }
    _Static_assert(sizeof(dgemm) == sizeof(address), "POSIX function address size");
    memcpy(&dgemm, &address, sizeof(dgemm));
    /* Keep the framework loaded for the lifetime of the cached function. */
}

typedef void (*NornReduceDouble)(const double *, long, double *, unsigned long);
typedef void (*NornVectorScalarDouble)(const double *, long, const double *,
                                       double *, long, unsigned long);
typedef void (*NornExpDouble)(double *, const double *, const int *);
static pthread_once_t softmax_once = PTHREAD_ONCE_INIT;
static struct {
    NornReduceDouble maximum, sum;
    NornVectorScalarDouble add, multiply;
    NornExpDouble exp;
    int available;
} softmax_backend;

static void load_softmax(void) {
    if (getenv("NORN_DISABLE_ACCELERATE")) return;
    void *library = dlopen("/System/Library/Frameworks/Accelerate.framework/Accelerate",
                           RTLD_LAZY | RTLD_LOCAL);
    if (!library) return;
    const char *names[] = {"vDSP_maxvD", "vDSP_sveD", "vDSP_vsaddD", "vDSP_vsmulD", "vvexp"};
    void *symbols[sizeof(names) / sizeof(*names)];
    for (size_t index = 0; index < sizeof(names) / sizeof(*names); ++index) {
        symbols[index] = dlsym(library, names[index]);
        if (!symbols[index]) {
            dlclose(library);
            return;
        }
    }
    _Static_assert(sizeof(NornReduceDouble) == sizeof(void *) &&
                   sizeof(NornVectorScalarDouble) == sizeof(void *) &&
                   sizeof(NornExpDouble) == sizeof(void *), "POSIX function address size");
    memcpy(&softmax_backend.maximum, &symbols[0], sizeof(void *));
    memcpy(&softmax_backend.sum, &symbols[1], sizeof(void *));
    memcpy(&softmax_backend.add, &symbols[2], sizeof(void *));
    memcpy(&softmax_backend.multiply, &symbols[3], sizeof(void *));
    memcpy(&softmax_backend.exp, &symbols[4], sizeof(void *));
    softmax_backend.available = 1;
}
#endif

static int f64_matrix_matches(const NativeArray *array, uint64_t rows, uint64_t columns) {
    const uint64_t max_elements = (SIZE_MAX - sizeof(NativeArray)) / sizeof(uint64_t);
    /* The exact float element type has been checked by the compiler.
       -1 is the runtime's unboxed, non-reference storage class. */
    return array && array->element_kind == -1 &&
           (rows == 0 || columns <= max_elements / rows) &&
           array->length == rows * columns;
}

uint64_t nr_try_f64_gemm(const NativeArray *left, const NativeArray *right, NativeArray *out,
                         int64_t rows, int64_t inner, int64_t columns) {
    if (rows < 0 || inner < 0 || columns < 0 || out == left || out == right ||
        !f64_matrix_matches(left, (uint64_t)rows, (uint64_t)inner) ||
        !f64_matrix_matches(right, (uint64_t)inner, (uint64_t)columns) ||
        !f64_matrix_matches(out, (uint64_t)rows, (uint64_t)columns))
        fail("invalid float matrix buffers for matrix multiplication");
    if (out->length == 0) return 1;
    if (inner == 0) {
        memset(out->items, 0, (size_t)out->length * sizeof(*out->items));
        return 1;
    }
#ifdef __APPLE__
    if (rows > INT_MAX || inner > INT_MAX || columns > INT_MAX ||
        pthread_once(&dgemm_once, load_dgemm) != 0 || !dgemm)
        return 0;
    enum { CBLAS_ROW_MAJOR = 101, CBLAS_NO_TRANS = 111 };
    _Static_assert(sizeof(double) == sizeof(uint64_t), "binary64 array layout");
    dgemm(CBLAS_ROW_MAJOR, CBLAS_NO_TRANS, CBLAS_NO_TRANS,
          (int)rows, (int)columns, (int)inner, 1.0,
          (const double *)left->items, (int)inner,
          (const double *)right->items, (int)columns,
          0.0, (double *)out->items, (int)columns);
    return 1;
#else
    return 0;
#endif
}

uint64_t nr_try_f64_softmax(const NativeArray *input, NativeArray *out,
                            int64_t rows, int64_t columns) {
    if (rows < 0 || columns < 0 || input == out ||
        !f64_matrix_matches(input, (uint64_t)rows, (uint64_t)columns) ||
        !f64_matrix_matches(out, (uint64_t)rows, (uint64_t)columns))
        fail("invalid float matrix buffers for softmax");
    if (out->length == 0) return 1;
#ifdef __APPLE__
    if (columns > INT_MAX || pthread_once(&softmax_once, load_softmax) != 0 ||
        !softmax_backend.available) return 0;
    int width = (int)columns;
    for (int64_t row = 0; row < rows; ++row) {
        size_t offset = (size_t)row * (size_t)width;
        const double *from = (const double *)input->items + offset;
        double *to = (double *)out->items + offset;
        double largest, total;
        softmax_backend.maximum(from, 1, &largest, (unsigned long)width);
        largest = -largest;
        softmax_backend.add(from, 1, &largest, to, 1, (unsigned long)width);
        softmax_backend.exp(to, to, &width);
        softmax_backend.sum(to, 1, &total, (unsigned long)width);
        double reciprocal = 1.0 / total;
        softmax_backend.multiply(to, 1, &reciprocal, to, 1, (unsigned long)width);
    }
    return 1;
#else
    return 0;
#endif
}

typedef struct ArrayOwner ArrayOwner;
struct ArrayOwner {
    void *value;
    ArrayOwner *next, **previous;
};
_Static_assert(sizeof(ArrayOwner) == 24, "LLVM array owner layout");
static ArrayOwner *array_owners;

typedef struct NativeFile {
    FILE *stream;
    const NornString *path;
    Reader reader;
    int readable;
} NativeFile;
enum { FILE_OWNER_BIT = 1 };
typedef struct { uint64_t status, word; } FileResult;
static int program_argc;
static char **program_argv;

static void dispose_file(NativeFile *resource) {
    free(resource->reader.buffer);
    nr_release_string(resource->path);
    free_managed(resource);
}

void nr_file_drop(NativeFile *resource) {
    if (!resource) return;
    fclose(resource->stream);
    dispose_file(resource);
}
static void retain_array_element(uint64_t value, int kind) {
    switch (kind) {
    case 0: nr_sexp_retain((Value *)(uintptr_t)value); break;
    case 1: nr_word_list_retain((struct WordPair *)(uintptr_t)value); break;
    case 2: nr_closure_retain((struct Function *)(uintptr_t)value); break;
    case 3: nr_retain_string((const NornString *)(uintptr_t)value); break;
    case 4: nr_mixed_list_retain((struct Pair *)(uintptr_t)value); break;
    case 5: nr_record_retain((NativeRecord *)(uintptr_t)value); break;
    }
}

NativeRecord *nr_record_new(const char *name, const char *variant, const char *signature,
                            size_t size, const RecordField *fields) {
    if (size > (SIZE_MAX - sizeof(NativeRecord)) / sizeof(RecordField))
        fail("record has too many fields");
    register_managed_cleanup();
    NativeRecord *record = allocate_managed(sizeof(*record) + size * sizeof(*fields),
                                           MANAGED_RECORD);
    *record = (NativeRecord){.references = 1, .size = size, .name = name, .variant = variant,
                            .signature = signature,
                            .as_sexp = {.tag = RECORD, .as.record = record}};
    if (size) memcpy(record->fields, fields, size * sizeof(*fields));
    return record;
}
NativeRecord *nr_record_copy(NativeRecord *record) {
    if (record->references == 1) return record;
    NativeRecord *result = nr_record_new(record->name, record->variant, record->signature, record->size, record->fields);
    for (size_t i = 0; i < record->size; ++i)
        retain_array_element(record->fields[i].word, (int)record->fields[i].kind);
    result->error_file = record->error_file;
    result->error_line = record->error_line;
    nr_record_release(record);
    return result;
}
void nr_record_replace(NativeRecord *record, size_t index, uint64_t word) {
    RecordField *field = &record->fields[index];
    release_global_reference(field->word, (int)field->kind);
    field->word = word;
}
uint64_t nr_record_field(NativeRecord *record, const char *variant, size_t index) {
    if (index >= record->size || (variant && (!record->variant || strcmp(variant, record->variant))))
        fail("field does not belong to this union case. Match the case before reading its fields");
    RecordField *field = &record->fields[index];
    retain_array_element(field->word, (int)field->kind);
    return field->word;
}
_Bool nr_record_case(NativeRecord *record, const char *variant) {
    return record->variant && !strcmp(record->variant, variant);
}
_Bool nr_record_is(Value *word, const char *name) {
    Value value = sexp_value(word);
    return value.tag == RECORD && !strcmp(value.as.record->name, name);
}
NativeRecord *nr_mark_error(NativeRecord *record, const char *file, uint64_t line) {
    if (!record->error_file) {
        record = nr_record_copy(record);
        record->error_file = file;
        record->error_line = line;
    }
    return record;
}
void nr_copy_error_origin(NativeRecord *wrapper, const NativeRecord *original) {
    wrapper->error_file = original->error_file;
    wrapper->error_line = original->error_line;
}
_Noreturn void nr_unhandled_error(NativeRecord *record, const char *file, uint64_t line) {
    fflush(stdout);
    if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0) fail("cannot report error");
    printf("%s:%" PRIu64 ": unhandled error ", record->error_file ? record->error_file : file,
           record->error_line ? record->error_line : line);
    print_record(record);
    putchar('\n');
    fflush(stdout);
    nr_record_release(record);
    norn_exit(1);
}
NativeRecord *nr_check_record(Value *word, const char *signature) {
    Value value = sexp_value(word);
    if (value.tag != RECORD || strcmp(value.as.record->signature, signature))
        fail("record type does not match. Check the declaration and concrete type arguments");
    return value.as.record;
}
static void print_record(const NativeRecord *record) {
    putchar('(');
    print_symbol(record->name);
    if (record->variant) { putchar(' '); print_symbol(record->variant); }
    for (size_t i = 0; i < record->size; ++i) {
        const RecordField *field = &record->fields[i];
        uint64_t word = field->word;
        fputs(" :", stdout);
        fputs(field->name, stdout);
        putchar(' ');
        switch (field->kind) {
        case -1: print_value(integer((int64_t)word)); break;
        case -4: print_value(floating(float_from_bits(word))); break;
        case -2: print_value(boolean(word != 0)); break;
        case -3: print_value(unpack_word(word, WORD_SYMBOL)); break;
        case 0: print_value(sexp_value((Value *)(uintptr_t)word)); break;
        case 1: if (word) print_value((Value){.tag = TYPED_LIST, .as.typed_list = (struct WordPair *)(uintptr_t)word});
                else print_value(nil()); break;
        case 2: fputs("<fn>", stdout); break;
        case 3: print_value(string((const NornString *)(uintptr_t)word)); break;
        case 4: print_value(list_as_sexp((struct Pair *)(uintptr_t)word)); break;
        case 5: print_record((NativeRecord *)(uintptr_t)word); break;
        }
    }
    putchar(')');
}

static FileResult file_failure(const char *operation, int code, const char *signature) {
    RecordField fields[] = {
        {"operation", -3, (uintptr_t)operation},
        {"code", -1, (uint64_t)(int64_t)(code ? code : EIO)}
    };
    NativeRecord *error = nr_record_new("io-error", "io-failure", signature, 2, fields);
    return (FileResult){1, (uintptr_t)error};
}
#include "worker_runtime.h"

FileResult nr_parse_integer(const NornString *word, const char *signature) {
    int64_t value;
    int kind = token_integer((const unsigned char *)string_text(word), string_length(word), &value);
    if (kind > 0) {
        nr_release_string(word);
        return (FileResult){0, (uint64_t)value};
    }
    RecordField field = {"text", 3, (uintptr_t)word};
    const char *variant = kind < 0 ? "integer-out-of-range" : "invalid-integer";
    NativeRecord *error = nr_record_new("parse-integer-error", variant, signature, 1, &field);
    return (FileResult){1, (uintptr_t)error};
}

FileResult nr_parse_float(const NornString *word, const char *signature) {
    double value;
    if (token_float((const unsigned char *)string_text(word), string_length(word), &value)) {
        nr_release_string(word);
        return (FileResult){0, float_bits(value)};
    }
    RecordField field = {"text", 3, (uintptr_t)word};
    NativeRecord *error = nr_record_new("parse-float-error", "invalid-float", signature, 1, &field);
    return (FileResult){1, (uintptr_t)error};
}

FileResult nr_file_open(const NornString *path, int64_t mode, const char *signature) {
    const char *text = string_text(path);
    if (memchr(text, 0, string_length(path))) {
        nr_release_string(path);
        return file_failure("open", EINVAL, signature);
    }
    register_managed_cleanup();
    NativeFile *file = allocate_managed(sizeof(*file), MANAGED_FILE);
    *file = (NativeFile){.stream = fopen(text, mode == 1 ? "wb" : mode == 2 ? "ab" : "rb"),
                         .path = path, .readable = mode == 0};
    int code = errno;
    if (!file->stream) {
        dispose_file(file);
        return file_failure("open", code, signature);
    }
    return (FileResult){0, (uintptr_t)file};
}
FileResult nr_file_read(NativeFile *file, const char *signature) {
    Reader *reader = file->stream == stdin ? input_reader() :
                     file->reader.buffer ? &file->reader : NULL;
    size_t used = 0, capacity = 4096;
    char *text = malloc(capacity);
    if (!text) fail("out of memory");
    for (;;) {
        size_t available = capacity - used - 1;
        errno = 0;
        size_t got = 0;
        if (reader && reader->offset < reader->size) {
            got = reader->size - reader->offset;
            if (got > available) got = available;
            memcpy(text + used, reader->buffer + reader->offset, got);
            reader->offset += got;
        }
        if (got < available && reader) {
            while (got < available) {
                ssize_t count = read_bytes(reader->fd, text + used + got, available - got);
                if (count < 0) {
                    int code = errno;
                    free(text);
                    return file_failure("read", code, signature);
                }
                if (count == 0) break;
                got += (size_t)count;
            }
        } else if (got < available) {
            got += fread(text + used + got, 1, available - got, file->stream);
        }
        used += got;
        if (got < available) {
            if (ferror(file->stream)) {
                int code = errno;
                free(text);
                return file_failure("read", code, signature);
            }
            break;
        }
        if (capacity > SIZE_MAX / 2) {
            free(text);
            return file_failure("read", EOVERFLOW, signature);
        }
        capacity *= 2;
        char *larger = realloc(text, capacity);
        if (!larger) { free(text); fail("out of memory"); }
        text = larger;
    }
    const NornString *value = string_word(copy_string_bytes(text, used));
    free(text);
    return (FileResult){0, (uintptr_t)value};
}
FileResult nr_file_write(NativeFile *file, const NornString *value, const char *signature) {
    const char *text = string_text(value);
    size_t length = string_length(value);
    errno = 0;
    size_t written = fwrite(text, 1, length, file->stream);
    int code = errno;
    nr_release_string(value);
    if (written != length) return file_failure("write", code, signature);
    return (FileResult){0, written};
}
FileResult nr_file_close(NativeFile *file, const char *signature) {
    int result = fclose(file->stream);
    int code = errno;
    dispose_file(file);
    if (result == EOF) return file_failure("close", code, signature);
    return (FileResult){0, 1};
}
NativeFile *nr_standard_input(void) {
    static NativeFile input;
    input.stream = stdin;
    input.readable = 1;
    return &input;
}
NativeFile *nr_standard_output(void) {
    static NativeFile output;
    output.stream = stdout;
    return &output;
}
static Reader *typed_data_reader(NativeFile *file) {
    if (file->stream == stdin) return input_reader();
    Reader *reader = &file->reader;
    if (!reader->buffer) {
        unsigned char *buffer = malloc(READER_BUFFER_SIZE);
        if (!buffer) fail("out of memory");
        *reader = (Reader){.file = file->stream, .buffer = buffer, .fd = fileno(file->stream),
                           .ch = ' ', .line = 1};
    }
    return reader;
}

static FileResult data_failure(NativeFile *file, size_t line, const char *reason,
                               const char *signature) {
    const NornString *path = file->path;
    if (!path) path = static_string(file->stream == stdin ? "<stdin>" : "<stdout>");
    nr_retain_string(path);
    RecordField fields[] = {
        {"file", 3, (uintptr_t)path},
        {"line", -1, line},
        {"reason", -3, (uintptr_t)reason}
    };
    NativeRecord *error = nr_record_new("data-error", "data-failure", signature, 3, fields);
    return (FileResult){1, (uintptr_t)error};
}

FileResult nr_file_read_line(NativeFile *file, int64_t limit, const char *success,
                             const char *failure) {
    if (!file->readable) return data_failure(file, 1, "io-error", failure);
    Reader *reader = typed_data_reader(file);
    size_t line = reader->line;
    if (limit < 0) return data_failure(file, line, "invalid-line-limit", failure);

    reader->recover_io = 1;
    if (!reader->has_lookahead) advance(reader);
    if (reader->ch == EOF && !reader->io_error) {
        reader->recover_io = 0;
        return (FileResult){0, (uintptr_t)nr_record_new("option", "none", success, 0, NULL)};
    }

    size_t length = 0;
    int too_long = 0;
    while (reader->ch != EOF && reader->ch != '\n') {
        if (length < (uint64_t)limit) {
            unsigned char byte = (unsigned char)reader->ch;
            append_token_bytes(&length, &byte, 1);
        } else {
            too_long = 1;
        }
        advance(reader);
    }
    if (reader->ch == '\n') {
        /* Consume LF without waiting for the first byte of the next line. */
        ++reader->line;
        reader->ch = ' ';
        reader->has_lookahead = 0;
    }
    reader->recover_io = 0;
    if (reader->io_error) return data_failure(file, line, "io-error", failure);
    if (too_long) return data_failure(file, line, "line-too-long", failure);

    const char *bytes = length ? (const char *)token_scratch : "";
    const NornString *value = string_word(copy_string_bytes(bytes, length));
    RecordField field = {"value", 3, (uintptr_t)value};
    return (FileResult){0, (uintptr_t)nr_record_new("option", "some", success, 1, &field)};
}

enum DataOperation { READ_FIXNUM, READ_STRING, ENTER_LIST, LEAVE_LIST, DATA_END, READ_FLOAT };
static int read_short_fixnum(Reader *reader, uint64_t *word) {
    if (!reader->offset || reader->offset > reader->size) return 0;
    const unsigned char *start = reader->buffer + reader->offset - 1;
    const unsigned char *end = reader->buffer + reader->size;
    int negative = *start == '-';
    if (negative || *start == '+') ++start;
    const unsigned char *cursor = start;
    uint64_t value = 0;
    /* Eighteen digits fit without an overflow check. Leave the reader
       untouched whenever the general token scanner needs to take over. */
    while (cursor != end && cursor - start < 18) {
        unsigned digit = (unsigned)*cursor - '0';
        if (digit > 9) break;
        value = value * 10 + digit;
        ++cursor;
    }
    if (cursor == start || cursor == end || !delimiter(*cursor)) return 0;
    reader->offset = (size_t)(cursor - reader->buffer) + 1;
    reader->ch = *cursor;
    *word = negative ? (uint64_t)0 - value : value;
    return 1;
}

FileResult nr_data_read(NativeFile *file, uint64_t operation, const char *signature) {
    if (!file->readable) return data_failure(file, 1, "io-error", signature);
    Reader *reader = typed_data_reader(file);
    reader->recover_io = 1;
    whitespace(reader);
    size_t line = reader->line;
    int ch = reader->ch;
    const char *reason = NULL;
    uint64_t word = 0;
    size_t string_length = 0;
    if (reader->io_error) reason = "io-error";
    else if (ch == EOF) {
        if (operation == DATA_END && !reader->list_depth) word = 1;
        else reason = "unexpected-end";
    } else {
        switch (operation) {
        case READ_FIXNUM:
            if (read_short_fixnum(reader, &word)) break;
            if (delimiter(ch)) reason = "expected-fixnum";
            else {
                TokenSpan token = scan_buffered_atom(reader);
                int64_t value;
                int kind = token_integer(token.text, token.length, &value);
                if (kind > 0) word = (uint64_t)value;
                else if (!reader->io_error && kind == 0 && number_prefix(token.text, token.length)) {
                    double ignored;
                    if (!token_float(token.text, token.length, &ignored))
                        unsupported_number(file->path ? string_text(file->path) : "<stdin>",
                                           line, token.text, token.length);
                    reason = "expected-fixnum";
                }
                else reason = kind < 0 ? "integer-out-of-range" : "expected-fixnum";
            }
            break;
        case READ_FLOAT:
            if (delimiter(ch)) reason = "expected-float";
            else {
                TokenSpan token = scan_buffered_atom(reader);
                double value;
                if (token_float(token.text, token.length, &value)) word = float_bits(value);
                else {
                    int64_t ignored;
                    if (!reader->io_error && number_prefix(token.text, token.length) &&
                        token_integer(token.text, token.length, &ignored) == 0)
                        unsupported_number(file->path ? string_text(file->path) : "<stdin>",
                                           line, token.text, token.length);
                    reason = "expected-float";
                }
            }
            break;
        case READ_STRING:
            if (ch != '"') {
                reason = "expected-string";
                break;
            }
            advance(reader);
            while (reader->ch != '"') {
                if (reader->ch == '\\') advance(reader);
                if (reader->ch == EOF) {
                    reason = "invalid-string";
                    break;
                }
                unsigned char byte = (unsigned char)reader->ch;
                append_token_bytes(&string_length, &byte, 1);
                advance(reader);
            }
            if (!reason) advance(reader);
            break;
        case ENTER_LIST:
            if (ch != '(') reason = "expected-list";
            else {
                ++reader->list_depth;
                advance(reader);
                word = 1;
            }
            break;
        case LEAVE_LIST:
            if (!reader->list_depth || ch != ')') reason = "expected-list-end";
            else {
                --reader->list_depth;
                advance(reader);
                word = 1;
            }
            break;
        case DATA_END:
            if (ch == ')' && !reader->list_depth) reason = "unexpected-list-end";
            break;
        default: fail("invalid data operation");
        }
    }
    if (reader->io_error) reason = "io-error";
    reader->recover_io = 0;
    if (reason) return data_failure(file, line, reason, signature);
    if (operation == READ_STRING) {
        word = (uintptr_t)string_word(copy_string_bytes((const char *)token_scratch, string_length));
    }
    return (FileResult){0, word};
}

struct WordPair *nr_command_line_arguments(void) {
    ValueBuilder builder;
    start_building_values(&builder);
    struct WordPair *args = NULL;
    for (int i = program_argc - 1; i > 0; --i) {
        const NornString *word = read_counted_string(program_argv[i]);
        nr_retain_string(word);
        args = nr_word_cons((uintptr_t)word, args, WORD_STRING);
    }
    finish_building_values(&builder);
    return args;
}

NativeArray *nr_array_new(int64_t length, uint64_t initializer, int kind) {
    if (length < 0 || (uint64_t)length > (SIZE_MAX - sizeof(NativeArray)) / sizeof(uint64_t))
        fail("invalid array length. Use a nonnegative length that fits in memory");
    register_managed_cleanup();
    NativeArray *array = allocate_managed(sizeof(*array) + (size_t)length * sizeof(uint64_t),
                                          MANAGED_ARRAY);
    array->length = (uint64_t)length;
    array->element_kind = kind;
    for (uint64_t i = 0; i < array->length; ++i) {
        if (i && kind >= 0) retain_array_element(initializer, kind);
        array->items[i] = initializer;
    }
    if (!length) release_global_reference(initializer, kind);
    return array;
}

void nr_array_drop(NativeArray *array) {
    if (!array) return;
    if (array->element_kind >= 0)
        for (uint64_t i = 0; i < array->length; ++i)
            release_global_reference(array->items[i], array->element_kind);
    free_managed(array);
}

void nr_array_own(ArrayOwner *owner, NativeArray *array) {
    *owner = (ArrayOwner){array, array_owners, &array_owners};
    if (array_owners) array_owners->previous = &owner->next;
    array_owners = owner;
}

void nr_array_drop_owner(ArrayOwner *owner) {
    *owner->previous = owner->next;
    if (owner->next) owner->next->previous = owner->previous;
    uintptr_t value = (uintptr_t)owner->value;
    if (value & FILE_OWNER_BIT) nr_file_drop((NativeFile *)(value & ~(uintptr_t)FILE_OWNER_BIT));
    else nr_array_drop(owner->value);
}
void nr_file_own(ArrayOwner *owner, NativeFile *file) {
    nr_array_own(owner, (NativeArray *)((uintptr_t)file | FILE_OWNER_BIT));
}

_Noreturn void nr_array_bounds(void) {
    fail("array index out of bounds. Use an index from zero through length minus one");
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
    free(token_scratch);
    token_scratch = NULL;
    token_capacity = 0;
#ifdef NORN_RC_DEBUG
    if (array_owners || live_objects[MANAGED_ARRAY] || live_objects[MANAGED_FILE])
        abort();
#endif
    while (global_roots) {
        GlobalRoot *root = global_roots;
        global_roots = root->next;
        release_global_reference(*root->address, root->kind);
        free(root);
    }
    while (building_values) finish_building_values(building_values);
    destroy_macro_context(installed_macros);
    installed_macros = NULL;
    check_closures();
    check_lists();
    release_integer_storage();
#ifdef NORN_COMPILER_DRIVER
    free_local_module_graph();
#endif
    nr_release_string(source_path_string);
    source_path_string = NULL;
    check_strings();
    check_word_cells();
    clear_atom_table(symbol_table);
    clear_atom_table(string_literals);
#ifdef NORN_RC_DEBUG
    if (live_objects[MANAGED_SOURCE_NODE]) {
        fprintf(stderr, "norn: %zu live source nodes at exit\n", live_objects[MANAGED_SOURCE_NODE]);
        abort();
    }
    if (live_objects[MANAGED_RECORD]) {
        fprintf(stderr, "norn: %zu live records at exit\n", live_objects[MANAGED_RECORD]);
        abort();
    }
    if (live_objects[MANAGED_MACRO_DATA]) {
        fprintf(stderr, "norn: %zu live macro metadata objects at exit\n",
                live_objects[MANAGED_MACRO_DATA]);
        abort();
    }
    if (live_objects[MANAGED_BOOTSTRAP]) {
        fprintf(stderr, "norn: %zu live bootstrap records at exit\n", live_objects[MANAGED_BOOTSTRAP]);
        abort();
    }
#endif
}

static _Noreturn void norn_exit(int status) {
    free(token_scratch);
    token_scratch = NULL;
    token_capacity = 0;
    while (array_owners) nr_array_drop_owner(array_owners);
#ifdef NORN_RC_DEBUG
    if (live_objects[MANAGED_ARRAY]) {
        fprintf(stderr, "norn: %zu live arrays after error cleanup\n", live_objects[MANAGED_ARRAY]);
        abort();
    }
#endif
    /* All remaining references belong to frames that will never resume.
       Free each allocation once without traversing edges into freed data. */
#ifdef NORN_RC_DEBUG
    while (managed_allocations) free_managed(managed_allocations + 1);
#endif
    while (global_roots) {
        GlobalRoot *root = global_roots;
        global_roots = root->next;
        free(root);
    }
    building_values = NULL;
    installed_macros = NULL;
#ifdef NORN_RC_DEBUG
    integer_boxes = NULL;
#endif
#ifdef NORN_RC_DEBUG
    string_boxes = NULL;
#endif
    source_path_string = NULL;

#ifdef NORN_COMPILER_DRIVER
    free_local_module_graph();
    remove_temps();
#endif
    exit(status);
}

struct WordPair *nr_unbox_word_list(Value *value, uint64_t element_type) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return NULL;
    if (decoded.tag != TYPED_LIST || word_pair_type(decoded.as.typed_list) != element_type)
        fail("typed list does not match parameter type");
    return decoded.as.typed_list;
}
struct Pair *nr_list_cons_integer(int64_t head, struct Pair *tail) {
    Value *word = box_integer(head);
    return make_mixed_pair(word, tail);
}
Value *nr_read_sexp(void) {
    ValueBuilder builder;
    start_building_values(&builder);
    Reader *reader = input_reader();
#ifndef NORN_COMPILER_DRIVER
    reader->data = 1;
#endif
    Value *result = take_read_value(read_form(reader, 0));
    reader->data = 0;
    finish_building_values(&builder);
    return result;
}
struct Pair *nr_expand_program_word(struct Pair *forms) {
    ValueBuilder builder;
    start_building_values(&builder);
#ifdef NORN_COMPILER_DRIVER
    Value value = expand_project_program(list_as_sexp(forms));
#else
    Value value = expand_program(list_as_sexp(forms));
#endif
    retain_value(value);
    finish_building_values(&builder);
    nr_mixed_list_release(forms);
    return list_view(value);
}
void nr_print_sexp(Value *value) { print_value(sexp_value(value)); }
void nr_print_string(const NornString *word) { print_string(word); }
uint64_t nr_print_word(uint64_t word, uint64_t type) {
    print_value(unpack_word(word, type));
    return word;
}
void nr_finish_line(void) { putchar('\n'); }
void nr_emit_symbol(const char *text) {
    if (!text) fail("emit expects a symbol");
    fputs(text, stdout);
}
Value *nr_cons_owned(Value *head, Value *tail) {
    Value rest = sexp_value(tail);
    if (rest.tag != NIL && rest.tag != PAIR && rest.tag != TYPED_LIST)
        fail("cons expects a list tail");
    return nr_box_list(make_mixed_pair(head, list_view(rest)));
}
Value *nr_cons(Value *head, Value *tail) {
    nr_sexp_retain(head);
    nr_sexp_retain(tail);
    return nr_cons_owned(head, tail);
}
int nr_truth(Value *value) {
#ifdef NORN_RC_DEBUG
    return truth(sexp_value(value));
#else
    return ((uintptr_t)value & 7) || value->tag != NIL;
#endif
}
int64_t nr_unbox_integer(Value *value) { return number(sexp_value(value)); }
int64_t nr_unbox_boolean(Value *value) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return 0;
    if (decoded.tag == SYM && strcmp(decoded.as.symbol, "t") == 0) return 1;
    fail("expected a boolean");
}
Value *nr_boolean(int64_t value) { return value ? &static_true : &static_nil; }
_Noreturn void nr_overflow(void) { fail("integer overflow"); }

void nr_check_stack(void) {
#ifdef __APPLE__
    static _Thread_local uintptr_t limit;
    char stack_marker;
    if (!limit) {
        pthread_t thread = pthread_self();
        uintptr_t top = (uintptr_t)pthread_get_stackaddr_np(thread);
        size_t size = pthread_get_stacksize_np(thread);
        if (pthread_main_np()) {
            struct rlimit resource;
            if (getrlimit(RLIMIT_STACK, &resource) == 0 && resource.rlim_cur < size)
                size = (size_t)resource.rlim_cur;
        }
        // Leave space for the callee's frame and the diagnostic.
        const size_t reserve = 32 * 1024;
        limit = top - size + (size < reserve ? size : reserve);
    }
    if ((uintptr_t)&stack_marker <= limit)
        fail("call stack exhausted (non-tail recursion)");
#endif
}

_Noreturn void nr_uninitialized(void) { fail("global used before initialization"); }


typedef struct WordCell {
    uint64_t value;
    size_t references;
    int kind;
} WordCell;

WordCell *nr_word_cell(uint64_t value, int kind) {
    register_managed_cleanup();
    WordCell *cell = allocate_managed(sizeof(*cell), MANAGED_CELL);
    if (!cell) fail("out of memory");
    *cell = (WordCell){.value = value, .references = 1, .kind = kind};
    return cell;
}
void nr_word_cell_retain(WordCell *cell) {
    if (cell->references == SIZE_MAX) fail("cell reference count overflow");
    ++cell->references;
}
void nr_word_cell_release(WordCell *cell) {
    if (--cell->references) return;
    release_global_reference(cell->value, cell->kind);
    free_managed(cell);
}
static void check_word_cells(void) {
#ifdef NORN_RC_DEBUG
    if (live_word_cells) {
        fprintf(stderr, "norn: %zu live mutable cells at exit\n", live_word_cells);
        abort();
    }
#endif
}

enum CaptureKind {
    CAPTURE_UNCOUNTED, CAPTURE_SEXP, CAPTURE_LIST, CAPTURE_FUNCTION, CAPTURE_STRING, CAPTURE_CELL,
    CAPTURE_MIXED_LIST, CAPTURE_RECORD
};


struct Function *nr_word_closure(size_t arity, const char *signature, NativeCode code,
                                size_t count, const uint64_t *source) {
    if (count > (SIZE_MAX - sizeof(struct Function)) / (2 * sizeof(*source)))
        fail("too many captures");
    size_t bytes = count * 2 * sizeof(*source);
    register_managed_cleanup();
    struct Function *function = allocate_managed(sizeof(*function) + bytes, MANAGED_CLOSURE);
    uint64_t *captures = (uint64_t *)(function + 1);
    if (count) memcpy(captures, source, bytes);
    *function = (struct Function){.arity = arity, .captures = captures, .capture_count = count,
                                  .references = 1,
                                  .code = code, .signature = signature,
                                  .as_sexp = {.tag = FN, .as.function = function}};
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
    queue_dead_closure(&pending_closures, function);
    drain_reference_queue();
}

static void destroy_closure(struct Function *dead) {
    if (dead->interpreted) {
        struct EvalFunction *code = dead->interpreted;
        release_value(code->params);
        release_value(code->body);
        while (code->env) {
            EvalBinding *binding = code->env;
            code->env = binding->next;
            release_macro_binding(binding);
        }
    }
    for (size_t i = 0; i < dead->capture_count; ++i) {
        uint64_t word = dead->captures[i * 2];
        switch (dead->captures[i * 2 + 1]) {
        case CAPTURE_SEXP: nr_sexp_release((Value *)(uintptr_t)word); break;
        case CAPTURE_LIST: nr_word_list_release((struct WordPair *)(uintptr_t)word); break;
        case CAPTURE_FUNCTION: queue_dead_closure(&pending_closures, (struct Function *)(uintptr_t)word); break;
        case CAPTURE_STRING: nr_release_string((const NornString *)(uintptr_t)word); break;
        case CAPTURE_CELL: nr_word_cell_release((WordCell *)(uintptr_t)word); break;
        case CAPTURE_MIXED_LIST: nr_mixed_list_release((struct Pair *)(uintptr_t)word); break;
        case CAPTURE_RECORD: nr_record_release((NativeRecord *)(uintptr_t)word); break;
        }
    }
    free_managed(dead);
}

static void drain_reference_queue(void) {
    static int draining;
    if (draining) return;
    draining = 1;
    while (pending_pairs || pending_lists || pending_closures || pending_records || pending_sources) {
        if (pending_pairs) {
            struct Pair *dead = pending_pairs;
            pending_pairs = dead->next;
            release_value(dead->first);
            release_value(dead->rest);
#ifndef NORN_RC_DEBUG
            if (cached_mixed_pairs < CELL_CACHE_LIMIT) {
                dead->next = reusable_mixed_pair;
                reusable_mixed_pair = dead;
                ++cached_mixed_pairs;
                continue;
            }
#endif
            free_managed(dead);
        } else if (pending_lists) {
            struct WordPair *dead = pending_lists;
            pending_lists = (struct WordPair *)(uintptr_t)(dead->metadata & ~(uint64_t)7);
            destroy_word_pair(dead);
        } else if (pending_sources) {
            SourceNode *dead = pending_sources;
            pending_sources = dead->pending;
            queue_source_node(dead->sibling);
            if (dead->kind == SOURCE_FORM) queue_source_node(dead->child.form);
            else if (dead->kind == SOURCE_DATUM) nr_sexp_release(dead->child.datum);
            free_managed(dead);
        } else if (pending_records) {
            NativeRecord *dead = pending_records;
            pending_records = dead->pending;
            for (size_t i = 0; i < dead->size; ++i)
                release_global_reference(dead->fields[i].word, (int)dead->fields[i].kind);
            free_managed(dead);
        } else {
            struct Function *dead = pending_closures;
            pending_closures = dead->pending;
            destroy_closure(dead);
        }
    }
    draining = 0;
}

const uint64_t *nr_closure_captures(struct Function *function) {
    return function->captures;
}

Value *nr_box_function(struct Function *function) { return &function->as_sexp; }

static void check_closures(void) {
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
    case 'h': case 'i': case 'b': case 's': case 't': case 'L': case 'x': case 'F':
        return type;
    case 'l': case 'r': case 'a': case 'm': case 'o': return skip_abi_type(type);
    case 'R':
        while (*type >= '0' && *type <= '9') ++type;
        if (*type++ != ':') fail("invalid record signature");
        while (*type != ';') type = skip_abi_type(type);
        return type + 1;
    case 'g': case 'f': {
        int failing = type[-1] == 'g';
        if (*type++ != '(') fail("invalid function signature");
        while (*type != ')') type = skip_abi_type(type);
        type = skip_abi_type(type + 1);
        return failing ? skip_abi_type(type) : type;
    }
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
static Value *native_primitive(Primitive primitive, const Value *arguments) {
    if (primitive == prim_read) return nr_read_sexp();
    ValueBuilder builder;
    start_building_values(&builder);
    Value *result = box(primitive(arguments));
    finish_building_values(&builder);
    return result;
}
#define PRIMITIVE_ABI_0(id) \
    Value *nr_primitive_##id(void) { return native_primitive(prim_##id, NULL); }
#define PRIMITIVE_ABI_1(id) \
    Value *nr_primitive_##id(Value *a) { return native_primitive(prim_##id, (Value[]){sexp_value(a)}); }
#define PRIMITIVE_ABI_2(id) \
    Value *nr_primitive_##id(Value *a, Value *b) { \
        if (prim_##id == prim_cons) return nr_cons(a, b); \
        if (prim_##id == prim_eql) return nr_boolean(nr_equal_sexp(a, b)); \
        return native_primitive(prim_##id, (Value[]){sexp_value(a), sexp_value(b)}); \
    }
#define PRIMITIVE_ABI(text, id, count, a, b, result) PRIMITIVE_ABI_##count(id)
NORN_PRIMITIVES_PRIMARY(PRIMITIVE_ABI)
NORN_FLOAT_PRIMITIVES(PRIMITIVE_ABI)
#undef PRIMITIVE_ABI
#undef PRIMITIVE_ABI_0
#undef PRIMITIVE_ABI_1
#undef PRIMITIVE_ABI_2

#ifndef NORN_C_BOOTSTRAP
#ifdef NORN_COMPILER_DRIVER
static int run_compiler(const char *compiler, char *const args[]) {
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

/* Resolve the runtime relative to the compiler, including invocations via PATH. */
static char *runtime_path(void) {
    const char *override = getenv("NORN_RUNTIME");
    if (override && *override) {
        char *resolved = realpath(override, NULL);
        if (!resolved) perror(override);
        return resolved;
    }

    uint32_t size = 0;
    (void)_NSGetExecutablePath(NULL, &size);
    if (!size) fail("could not locate nornc");
    char *executable = malloc(size);
    if (!executable) fail("out of memory");
    if (_NSGetExecutablePath(executable, &size) != 0) fail("could not locate nornc");
    char *resolved = realpath(executable, NULL);
    free(executable);
    if (!resolved) {
        perror("nornc");
        return NULL;
    }
    size_t directory = (size_t)(strrchr(resolved, '/') - resolved) + 1;
    const char relative[] = "build/norn-runtime.o";
    char *runtime = realloc(resolved, directory + sizeof(relative));
    if (!runtime) fail("out of memory");
    memcpy(runtime + directory, relative, sizeof(relative));
    if (access(runtime, R_OK) != 0) {
        fprintf(stderr, "norn: cannot read %s. Run just build next to nornc or set NORN_RUNTIME.\n", runtime);
        free(runtime);
        return NULL;
    }
    return runtime;
}

static int compile_ir(const char *source, const char *object, const char *executable) {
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
    char *runtime = executable ? runtime_path() : NULL;
    if (executable && !runtime) return 1;

    char *const compile[] = {(char *)compiler, "-arch", (char *)arch, "-x", "ir",
                             "-O3", "-Wno-override-module", "-c", (char *)source,
                             "-o", (char *)object, NULL};
    fprintf(stderr, "nornc: compiling native object (%s)\n", arch);
    int result = run_compiler(compiler, compile);
    if (!result && executable) {
        char *const link[] = {(char *)compiler, "-arch", (char *)arch, "-Wl,-dead_strip",
                              (char *)object, runtime, "-o", (char *)executable, NULL};
        fputs("nornc: linking executable\n", stderr);
        result = run_compiler(compiler, link);
    }
    free(runtime);
    return result;
}

static const char *ir_temp;
static const char *object_temp;
static const char *output_temp;
static char *output_template;
static void remove_temps(void) {
    if (ir_temp) unlink(ir_temp);
    if (object_temp) unlink(object_temp);
    if (output_temp) unlink(output_temp);
    ir_temp = object_temp = output_temp = NULL;
    free(output_template);
    output_template = NULL;
}

static FILE *open_project_manifest(const char *input, char path[PATH_MAX]) {
    struct stat info;
    if (fstat(STDIN_FILENO, &info) != 0 || !S_ISREG(info.st_mode)) return NULL;

    char resolved[PATH_MAX];
    if (!realpath(input, resolved)) {
        perror(input);
        norn_exit(1);
    }

    const char *slash;
    while ((slash = strrchr(resolved, '/')) != NULL) {
        size_t length = (size_t)(slash - resolved);
        int size = snprintf(path, PATH_MAX, "%.*s/norn.project", (int)length, resolved);
        if (size < 0 || size >= PATH_MAX) fail("project manifest path too long");
        if (stat(path, &info) == 0) {
            if (!S_ISREG(info.st_mode)) {
                fprintf(stderr, "%s: project manifest must be a regular file\n", path);
                norn_exit(1);
            }
            FILE *manifest = fopen(path, "rb");
            if (manifest) return manifest;
        }
        if (errno != ENOENT) {
            perror(path);
            norn_exit(1);
        }
        resolved[length] = '\0';
    }
    return NULL;
}

static char project_root[PATH_MAX];

static void check_project_manifest(const char *input) {
    char path[PATH_MAX];
    FILE *file = open_project_manifest(input, path);
    if (!file) return;

    const char *previous_filename = source_filename;
    source_filename = path;
    Reader reader = {.file = file, .ch = ' ', .line = 1};
    ValueBuilder builder;
    start_building_values(&builder);
    Value manifest = read_form(&reader, 0);
    Value head = manifest.tag == PAIR ? first(manifest) : nil();
    Value arguments = manifest.tag == PAIR ? rest(manifest) : nil();
    if (head.tag != SYM || strcmp(head.as.symbol, "project") != 0 ||
        arguments.tag != PAIR || first(arguments).tag != SYM) {
        reader.line = manifest.source_line ? manifest.source_line : 1;
        read_error(&reader, "expected a (project NAME ...) manifest");
    }
    whitespace(&reader);
    if (reader.ch != EOF) read_error(&reader, "expected one project manifest form");
    finish_building_values(&builder);
    fclose(file);
    source_filename = previous_filename;
    size_t length = (size_t)(strrchr(path, '/') - path);
    memcpy(project_root, path, length);
    project_root[length] = '\0';
    if (length == 0) strcpy(project_root, "/");
}

typedef struct LocalModule {
    const char *name;
    char path[PATH_MAX];
    const char *library_root;
    Value package;
    struct LocalModule *next;
    struct LocalModule *parent;
    struct LocalModule *ready_next;
    Value forms;
    Value functions;
    Value variables;
    Value types;
    Value cases;
    Value exports;
    Value aliases;
    Value selective;
    size_t source_id;
    int loaded;
} LocalModule;

static LocalModule *local_modules;
static size_t local_module_count;

static const char *module_source_path(size_t file_id) {
    for (const LocalModule *module = local_modules; module; module = module->next)
        if (module->source_id == file_id) return module->path;
    fail("unknown module source location");
}
static LocalModule *current_module;
static LocalModule *ready_modules;
static LocalModule **ready_tail = &ready_modules;

static void free_local_module_graph(void) {
    current_module = NULL;
    local_module_count = 0;
    ready_modules = NULL;
    ready_tail = &ready_modules;
    while (local_modules) {
        LocalModule *module = local_modules;
        local_modules = module->next;
        free(module);
    }
}

static _Noreturn void module_error(Value form, const char *message) {
    SourceLocation location = source_location(form.source_line);
    fprintf(stderr, "%s:%zu: %s\n", location.path, location.line, message);
    describe_module_macro_expansion();
    norn_exit(1);
}

static Value module_entry(Value table, const char *name);

static Value project_dependencies, locked_packages, verified_packages;

static _Noreturn void package_error(const char *path, const char *message) {
    fprintf(stderr, "%s: %s\n", path, message);
    norn_exit(1);
}

static void require_package_path(int size, const char *path) {
    if (size < 0 || size >= PATH_MAX) package_error(path, "package path is too long");
}

static Value package_read(const char *path) {
    struct stat info;
    if (lstat(path, &info) != 0 || !S_ISREG(info.st_mode))
        package_error(path, "expected a regular package metadata file");
    FILE *file = fopen(path, "rb");
    if (!file) package_error(path, "could not read package metadata");
    const char *previous = source_filename;
    source_filename = path;
    Reader reader = {.file = file, .ch = ' ', .line = 1};
    Value form = read_form(&reader, 0);
    whitespace(&reader);
    if (form.tag != PAIR || reader.ch != EOF)
        read_error(&reader, "expected one metadata form");
    fclose(file);
    source_filename = previous;
    return form;
}

static int compare_package_entries(const struct dirent **left, const struct dirent **right) {
    return strcmp((*left)->d_name, (*right)->d_name);
}

static void package_digest_tree(CC_SHA256_CTX *digest, const char *root, const char *relative,
                                unsigned depth) {
    if (depth > 64) package_error(root, "vendored package directory is too deep");
    char path[PATH_MAX];
    require_package_path(snprintf(path, sizeof(path), "%s%s%s", root,
                                 *relative ? "/" : "", relative), root);
    struct dirent **entries;
    int count = scandir(path, &entries, NULL, compare_package_entries);
    if (count < 0) package_error(path, "could not list vendored package");
    for (int i = 0; i < count; ++i) {
        const char *name = entries[i]->d_name;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
            free(entries[i]);
            continue;
        }
        char child[PATH_MAX], full[PATH_MAX];
        require_package_path(snprintf(child, sizeof(child), "%s%s%s", relative,
                                     *relative ? "/" : "", name), path);
        require_package_path(snprintf(full, sizeof(full), "%s/%s", root, child), path);
        struct stat info;
        if (lstat(full, &info) != 0) package_error(full, "could not inspect vendored file");
        if (S_ISDIR(info.st_mode)) {
            package_digest_tree(digest, root, child, depth + 1);
        } else if (S_ISREG(info.st_mode)) {
            FILE *file = fopen(full, "rb");
            if (!file) package_error(full, "could not read vendored file");
            char length[32];
            int size = snprintf(length, sizeof(length), "%lld", (long long)info.st_size);
            CC_SHA256_Update(digest, child, (CC_LONG)(strlen(child) + 1));
            CC_SHA256_Update(digest, length, (CC_LONG)(size + 1));
            unsigned char buffer[8192];
            size_t bytes;
            uint64_t total = 0;
            while ((bytes = fread(buffer, 1, sizeof(buffer), file)) != 0) {
                CC_SHA256_Update(digest, buffer, (CC_LONG)bytes);
                total += bytes;
            }
            if (ferror(file) || total != (uint64_t)info.st_size)
                package_error(full, "vendored file changed or could not be read");
            fclose(file);
        } else {
            package_error(full, "vendored packages must contain only directories and regular files");
        }
        free(entries[i]);
    }
    free(entries);
}

static int package_text(Value value) {
    return value.tag == STR && string_length(value.as.string) > 0 &&
        strlen(string_text(value.as.string)) == string_length(value.as.string);
}

static int package_text_equal(Value left, Value right) {
    return package_text(left) && package_text(right) && equal_strings(left.as.string, right.as.string);
}

static int package_hex(Value value, size_t size) {
    return package_text(value) && string_length(value.as.string) == size &&
        strspn(string_text(value.as.string), "0123456789abcdef") == size;
}

static Value package_property(Value options, const char *key) {
    Value found = {.tag = UNSET};
    for (; options.tag == PAIR; options = rest(rest(options))) {
        if (rest(options).tag != PAIR)
            package_error(source_filename, "missing package metadata property value");
        if (!word(first(options), key)) continue;
        if (found.tag != UNSET) package_error(source_filename, "duplicate package metadata property");
        found = first(rest(options));
    }
    return found;
}

static Value package_field(Value fields, const char *key) {
    return module_entry(fields, key);
}

static Value package_single(Value form) {
    return form.tag == PAIR && rest(form).tag == NIL ? first(form) : nil();
}

static int valid_local_module_name(Value name) {
    if (name.tag != SYM || name.as.symbol[0] < 'a' || name.as.symbol[0] > 'z')
        return 0;
    return name.as.symbol[strspn(name.as.symbol, "abcdefghijklmnopqrstuvwxyz0123456789-_")] == '\0';
}

static Value exact_package_spec(Value declarations, Value name, const char *path) {
    Value properties = module_entry(declarations, name.as.symbol);
    if (properties.tag != PAIR)
        package_error(path, "external import requires a declared dependency with version and source");
    return properties;
}

static Value verify_locked_package(Value declarations, Value name, unsigned depth) {
    if (depth > 64) package_error(source_filename, "package dependency graph is too deep");
    Value expected = exact_package_spec(declarations, name, source_filename);
    Value locked = module_entry(locked_packages, name.as.symbol);
    Value version = package_property(locked, ":version");
    Value expected_source = package_property(expected, ":source");
    Value pinned_source = package_property(locked, ":source");
    if (!package_text_equal(package_property(expected, ":version"), version) ||
        !starts(expected_source, "git") || !starts(pinned_source, "git") ||
        rest(expected_source).tag != PAIR || rest(pinned_source).tag != PAIR ||
        rest(rest(expected_source)).tag != NIL ||
        !package_text_equal(first(rest(expected_source)), first(rest(pinned_source))) ||
        !package_hex(package_property(rest(rest(pinned_source)), ":commit"), 40))
        package_error(source_filename, "norn.lock is stale or missing a declared package revision");
    Value existing = module_entry(verified_packages, name.as.symbol);
    if (existing.tag == PAIR) {
        if (first(existing).tag == NIL)
            package_error(source_filename, "cycle in locked package dependency graph");
        return first(existing);
    }

    char root[PATH_MAX], path[PATH_MAX], canonical[PATH_MAX];
    require_package_path(snprintf(root, sizeof(root), "%s/packages/%s", project_root,
                                 name.as.symbol), project_root);
    if (!realpath(root, canonical) || strcmp(root, canonical) != 0)
        package_error(root, "missing vendored package or package path contains a symbolic link");
    require_package_path(snprintf(path, sizeof(path), "%s/norn.project", root), root);
    Value hash = package_property(locked, ":digest");
    Value expected_hash = starts(hash, "sha256") ? package_single(rest(hash)) : nil();
    if (!package_hex(expected_hash, CC_SHA256_DIGEST_LENGTH * 2))
        package_error(path, "norn.lock must pin a SHA-256 package content digest");
    CC_SHA256_CTX digest;
    unsigned char bytes[CC_SHA256_DIGEST_LENGTH];
    char hex[CC_SHA256_DIGEST_LENGTH * 2 + 1];
    CC_SHA256_Init(&digest);
    package_digest_tree(&digest, root, "", 0);
    CC_SHA256_Final(bytes, &digest);
    for (size_t i = 0; i < sizeof(bytes); ++i)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned)bytes[i]);
    if (strcmp(hex, string_text(expected_hash.as.string)) != 0)
        package_error(root, "vendored package content digest does not match norn.lock");

    Value form = package_read(path);
    if (!starts(form, "package") || rest(form).tag != PAIR ||
        !word(first(rest(form)), name.as.symbol))
        package_error(path, "package manifest name does not match the dependency");
    Value fields = rest(rest(form));
    if (!package_text_equal(package_single(package_field(fields, "version")), version))
        package_error(path, "package version does not match norn.lock");
    Value state = cons(nil(), nil());
    verified_packages = cons(cons(name, state), verified_packages);
    Value requires = package_field(fields, "dependencies");
    Value pin_requires = package_property(locked, ":dependencies");
    for (Value entries = requires; entries.tag == PAIR; entries = rest(entries)) {
        Value entry = first(entries);
        if (entry.tag != PAIR || !valid_local_module_name(first(entry)))
            package_error(path, "expected a named dependency in package manifest");
        Value dependency = first(entry);
        int declared_in_lock = 0;
        for (Value names = pin_requires; names.tag == PAIR; names = rest(names))
            declared_in_lock |= word(first(names), dependency.as.symbol);
        if (!declared_in_lock) package_error(path, "norn.lock is missing a transitive package dependency");
        verify_locked_package(requires, dependency, depth + 1);
    }
    for (Value names = pin_requires; names.tag == PAIR; names = rest(names)) {
        Value dependency = first(names);
        if (!valid_local_module_name(dependency) ||
            module_entry(requires, dependency.as.symbol).tag == NIL)
            package_error(path, "norn.lock contains a stale transitive dependency");
    }
    if (pin_requires.tag != PAIR && pin_requires.tag != NIL)
        package_error(path, "locked package dependencies must be a list");
    state.as.pair->first = fields;
    return fields;
}

static void load_package_lock(void) {
    if (locked_packages.tag != UNSET) return;
    char path[PATH_MAX];
    require_package_path(snprintf(path, sizeof(path), "%s/norn.project", project_root), project_root);
    Value manifest = package_read(path);
    project_dependencies = package_field(rest(rest(manifest)), "dependencies");
    require_package_path(snprintf(path, sizeof(path), "%s/norn.lock", project_root), project_root);
    Value lock = package_read(path);
    if (!starts(lock, "lock")) package_error(path, "expected a (lock ...) form");
    Value format = package_single(package_field(rest(lock), "format"));
    if (format.tag != INT || format.as.integer != 1) package_error(path, "unsupported lock format");
    locked_packages = package_field(rest(lock), "packages");
    verified_packages = nil();
    for (Value entries = project_dependencies; entries.tag == PAIR; entries = rest(entries)) {
        Value entry = first(entries);
        if (entry.tag != PAIR || !valid_local_module_name(first(entry)))
            package_error(path, "locked dependencies must declare a name, version, and source");
        verify_locked_package(project_dependencies, first(entry), 0);
    }
    for (Value entries = locked_packages; entries.tag == PAIR; entries = rest(entries)) {
        Value entry = first(entries);
        if (entry.tag != PAIR || !valid_local_module_name(first(entry)) ||
            module_entry(verified_packages, first(entry).as.symbol).tag == NIL)
            package_error(path, "norn.lock contains an undeclared package");
        if (module_entry(rest(entries), first(entry).as.symbol).tag != NIL)
            package_error(path, "norn.lock contains duplicate package entries");
    }
}

typedef struct {
    Value name, package, qualifier;
    const char *library_root;
    const char *path;
} ModulePath;

static ModulePath resolve_module_path(Value form, const LocalModule *parent) {
    Value args = rest(form);
    if (args.tag != PAIR) module_error(form, "import expects a module path");
    Value requested = first(args), name = nil(), package = nil(), library = nil(), public_name = nil();
    const char *root = parent && parent->library_root ? parent->library_root : project_root;
    if (starts(requested, "local")) {
        name = package_single(rest(requested));
        if (parent) package = parent->package;
    } else {
        load_package_lock();
        if (requested.tag == SYM) {
            const char *text = requested.as.symbol;
            const char *colon = strchr(text, ':');
            if (!colon || colon == text || (size_t)(colon - text) >= PATH_MAX)
                module_error(form, "expected package:public-module");
            char prefix[PATH_MAX];
            memcpy(prefix, text, (size_t)(colon - text));
            prefix[colon - text] = '\0';
            package = symbol(intern_symbol(prefix));
            public_name = symbol(colon + 1);
            if (!valid_local_module_name(public_name))
                module_error(form, "invalid public module name");
        } else if (requested.tag == PAIR && rest(requested).tag == PAIR &&
                   rest(rest(requested)).tag == PAIR && rest(rest(rest(requested))).tag == NIL) {
            package = first(requested);
            library = first(rest(requested));
            name = first(rest(rest(requested)));
        } else {
            module_error(form, "expected (package library module) or package:public-module");
        }
        if (!valid_local_module_name(package) || word(package, "local"))
            module_error(form, "invalid dependency package name");
        Value declarations = project_dependencies;
        Value metadata = nil();
        if (parent && parent->package.tag == SYM) {
            Value owner = first(module_entry(verified_packages, parent->package.as.symbol));
            if (word(parent->package, package.as.symbol))
                metadata = owner;
            else
                declarations = package_field(owner, "dependencies");
        }
        if (metadata.tag == NIL) metadata = verify_locked_package(declarations, package, 0);
        if (public_name.tag == SYM) {
            Value mapping = module_entry(package_field(metadata, "public-modules"), public_name.as.symbol);
            Value target = package_single(mapping);
            if (target.tag != PAIR || rest(target).tag != PAIR || rest(rest(target)).tag != NIL)
                module_error(form, "package does not publish this module shortcut");
            library = first(target);
            name = first(rest(target));
        }
        if (!valid_local_module_name(library))
            module_error(form, "invalid library name");
        char path[PATH_MAX];
        require_package_path(snprintf(path, sizeof(path), "%s/packages/%s/libraries/%s",
                                     project_root, package.as.symbol, library.as.symbol), project_root);
        root = intern_symbol(path);
    }
    if (!valid_local_module_name(name))
        module_error(form, "invalid module name");
    char path[PATH_MAX];
    require_package_path(snprintf(path, sizeof(path), "%s/src/modules/%s.norn", root,
                                 name.as.symbol), root);
    Value qualifier = public_name.tag == SYM ? public_name : name;
    return (ModulePath){name, package, qualifier, root, intern_symbol(path)};
}

static Value normalize_package_imports(Value forms) {
    Value result = nil();
    Value *tail = &result;
    for (; forms.tag == PAIR; forms = rest(forms)) {
        Value form = first(forms);
        Value args = starts(form, "import") ? rest(form) : nil();
        Value path = args.tag == PAIR ? first(args) : nil();
        if (path.tag != PAIR || starts(path, "local") || rest(path).tag != PAIR ||
            rest(rest(path)).tag != NIL) {
            *tail = cons(form, nil());
            tail = &tail->as.pair->rest;
            continue;
        }
        Value group = rest(args);
        if (group.tag != PAIR) module_error(form, "grouped import needs at least one module");
        for (; group.tag == PAIR; group = rest(group)) {
            Value clause = first(group);
            if (clause.tag != PAIR || !valid_local_module_name(first(clause)))
                module_error(form, "expected a module clause in grouped import");
            Value full_path = list3(first(path), first(rest(path)), first(clause));
            Value declaration = cons(first(form), cons(full_path, rest(clause)));
            *tail = cons(at_line(declaration, clause.source_line ? clause.source_line : form.source_line), nil());
            tail = &tail->as.pair->rest;
        }
    }
    return result;
}

static void print_module_cycle(const LocalModule *current, const LocalModule *first) {
    if (current != first) print_module_cycle(current->parent, first);
    fprintf(stderr, "%s -> ", current->name);
}

static void visit_local_imports(Value forms, LocalModule *parent, size_t depth,
                                Value *first_import);

static void visit_local_module(Value form, ModulePath target, LocalModule *parent,
                               size_t depth, Value *first_import) {
    if (depth >= 256) module_error(form, "local module graph is too deep");
    for (LocalModule *module = local_modules; module; module = module->next) {
        if (strcmp(module->path, target.path) != 0) continue;
        if (module->loaded) return;
        SourceLocation location = source_location(form.source_line);
        fprintf(stderr, "%s:%zu: circular import: ", location.path, location.line);
        print_module_cycle(parent, module);
        fprintf(stderr, "%s\n", module->name);
        norn_exit(1);
    }

    LocalModule *module = calloc(1, sizeof(*module));
    if (!module) fail("out of memory");
    module->name = target.name.as.symbol;
    module->library_root = target.library_root;
    module->package = target.package;
    if (local_module_count == UINT32_MAX) module_error(form, "too many local modules");
    module->source_id = ++local_module_count;
    module->parent = parent;
    module->next = local_modules;
    local_modules = module;
    strcpy(module->path, target.path);

    struct stat info;
    if (stat(module->path, &info) != 0 || !S_ISREG(info.st_mode)) {
        SourceLocation location = source_location(form.source_line);
        fprintf(stderr, "%s:%zu: expected local module at %s\n", location.path,
                location.line, module->path);
        norn_exit(1);
    }
    FILE *file = fopen(module->path, "rb");
    if (!file) {
        perror(module->path);
        norn_exit(1);
    }
    const char *importer = source_filename;
    source_filename = module->path;
    Reader reader = {.file = file, .ch = ' ', .line = 1, .source_file_id = module->source_id};
    Value forms = nil();
    Value *tail = &forms;
    for (Value item = read_form(&reader, 0); item.tag != END; item = read_form(&reader, 0)) {
        *tail = cons(item, nil());
        tail = &tail->as.pair->rest;
    }
    fclose(file);
    module->forms = normalize_package_imports(forms);
    visit_local_imports(module->forms, module, depth + 1, first_import);
    source_filename = importer;
    module->loaded = 1;
    *ready_tail = module;
    ready_tail = &module->ready_next;
}

static void visit_local_imports(Value forms, LocalModule *parent, size_t depth,
                                Value *first_import) {
    for (; forms.tag == PAIR; forms = rest(forms)) {
        Value form = first(forms);
        if (!starts(form, "import")) continue;
        if (first_import->tag == NIL) *first_import = form;
        visit_local_module(form, resolve_module_path(form, parent), parent, depth, first_import);
    }
}

static Value module_entry(Value table, const char *name) {
    for (; table.tag == PAIR; table = rest(table)) {
        Value entry = first(table);
        if (entry.tag == PAIR && word(first(entry), name)) return rest(entry);
    }
    return nil();
}

static LocalModule *find_local_module(Value name) {
    for (LocalModule *module = local_modules; module; module = module->next)
        if (word(name, module->path)) return module;
    fail("missing loaded module");
}

static Value lookup_module_name(Value form, Value name, const char *kind) {
    const LocalModule *scope = current_module;
    size_t file_id = name.source_line >> 32;
    if (file_id) {
        for (const LocalModule *module = local_modules; module; module = module->next) {
            if (module->source_id != file_id) continue;
            scope = module;
            break;
        }
    }
    const char *colon = strchr(name.as.symbol, ':');
    if (colon && colon != name.as.symbol) {
        for (Value aliases = scope->aliases; aliases.tag == PAIR; aliases = rest(aliases)) {
            Value alias = first(aliases);
            const char *prefix = first(alias).as.symbol;
            size_t length = (size_t)(colon - name.as.symbol);
            if (strlen(prefix) != length || memcmp(prefix, name.as.symbol, length) != 0)
                continue;
            LocalModule *module = find_local_module(first(rest(alias)));
            Value entry = module_entry(module->exports, colon + 1);
            if (entry.tag == PAIR) {
                if (kind && !word(first(rest(entry)), kind))
                    module_error(form, "exported name has the wrong kind for this use");
                return entry;
            }
            SourceLocation location = source_location(form.source_line);
            fprintf(stderr, "%s:%zu: module %s does not export %s\n",
                    location.path, location.line,
                    module->name, colon + 1);
            describe_module_macro_expansion();
            norn_exit(1);
        }
        module_error(form, "unknown local module qualifier");
    }
    Value bindings = scope->functions;
    if (strcmp(kind, "variable") == 0) bindings = scope->variables;
    if (strcmp(kind, "type") == 0) bindings = scope->types;
    if (strcmp(kind, "case") == 0) bindings = scope->cases;
    Value entry = module_entry(bindings, name.as.symbol);
    if (entry.tag == PAIR) return entry;
    entry = module_entry(scope->selective, name.as.symbol);
    if (entry.tag == PAIR && word(first(rest(rest(entry))), kind)) return entry;
    return nil();
}

static Value resolve_module_function(Value form, Value name) {
    if (!current_module || name.tag != SYM) return name;
    /* The evaluator synthesizes unlocated operators such as quasiquote's cons. */
    if (evaluating_macro && !name.source_line) return name;
    Value binding = lookup_module_name(form, name, "callable");
    return binding.tag == PAIR ? first(binding) : name;
}

static int resolving_module_names(void) {
    return current_module != NULL;
}

static Value resolve_module_variable(Value name, Value lexical) {
    if (!current_module || name.tag != SYM || name.as.symbol[0] == ':') return name;
    for (; lexical.tag == PAIR; lexical = rest(lexical)) {
        Value binding = first(lexical);
        if (binding.tag == SYM && (binding.source_line >> 32) == (name.source_line >> 32) &&
            word(binding, name.as.symbol)) return name;
    }
    Value entry = lookup_module_name(name, name, "variable");
    return entry.tag == PAIR ? at_line(first(entry), name.source_line) : name;
}

static Value rewrite_module_type(Value type, Value bound) {
    if (!current_module) return type;
    if (type.tag == SYM) {
        if (type.as.symbol[0] == ':') return type;
        for (Value vars = bound; vars.tag == PAIR; vars = rest(vars))
            if (word(first(vars), type.as.symbol)) return type;
        Value binding = lookup_module_name(type, type, "type");
        return binding.tag == PAIR ? at_line(first(binding), type.source_line) : type;
    }
    if (type.tag != PAIR) return type;
    if (starts(type, "forall") && rest(type).tag == PAIR && rest(rest(type)).tag == PAIR) {
        Value variables = first(rest(type));
        if ((variables.tag != PAIR && variables.tag != NIL) ||
            rest(rest(rest(type))).tag != NIL) return type;
        return at_line(list3(first(type), variables,
                            rewrite_module_type(first(rest(rest(type))), concatenate(variables, bound))),
                       type.source_line);
    }
    Value result = nil();
    Value *tail = &result;
    for (Value items = type; items.tag == PAIR; items = rest(items)) {
        *tail = cons(rewrite_module_type(first(items), bound), nil());
        tail = &tail->as.pair->rest;
    }
    return at_line(result, type.source_line);
}

static Value resolve_module_type(Value type) {
    return rewrite_module_type(type, nil());
}

static Value resolve_module_annotations(Value form) {
    if (!current_module) return form;
    Value result = cons(first(form), nil());
    Value *tail = &result.as.pair->rest;
    for (Value specs = rest(form); specs.tag == PAIR; specs = rest(specs)) {
        Value spec = first(specs);
        if (starts(spec, "type") && rest(spec).tag == PAIR) {
            Value args = rest(spec);
            spec = at_line(cons(first(spec), cons(resolve_module_type(first(args)), rest(args))),
                           spec.source_line);
        }
        *tail = cons(spec, nil());
        tail = &tail->as.pair->rest;
    }
    return at_line(result, form.source_line);
}

static Value resolve_module_pattern(Value pattern, Value location, unsigned depth) {
    if (depth > 1024) module_error(location, "module match pattern is too deeply nested");
    if (pattern.tag != PAIR || starts(pattern, "var")) return pattern;
    Value head = first(pattern);
    if (head.tag == SYM && !word(head, "list") && !word(head, "cons")) {
        Value binding = lookup_module_name(at_line(head, location.source_line), head, "case");
        if (binding.tag == PAIR) head = at_line(first(binding), head.source_line);
    }
    Value result = cons(head, nil());
    Value *tail = &result.as.pair->rest;
    for (Value children = rest(pattern); children.tag == PAIR; children = rest(children)) {
        *tail = cons(resolve_module_pattern(first(children), location, depth + 1), nil());
        tail = &tail->as.pair->rest;
    }
    return at_line(result, pattern.source_line);
}

static Value resolve_module_match(Value form) {
    if (!current_module || !starts(form, "match") || rest(form).tag != PAIR)
        return form;
    Value args = rest(form);
    Value result = list2(first(form), first(args));
    Value *tail = &rest(result).as.pair->rest;
    for (Value clauses = rest(args); clauses.tag == PAIR; clauses = rest(clauses)) {
        Value clause = first(clauses);
        if (clause.tag == PAIR)
            clause = at_line(cons(resolve_module_pattern(first(clause), form, 0), rest(clause)),
                             clause.source_line);
        *tail = cons(clause, nil());
        tail = &tail->as.pair->rest;
    }
    return at_line(result, form.source_line);
}

static Value module_function_name(Value form) {
    Value args = rest(form);
    if (args.tag != PAIR || first(args).tag != SYM)
        module_error(form, "expected a function name");
    return first(args);
}

static void check_module_expanded_form(Value form) {
    if (!current_module || form.tag != PAIR) return;
    Value op = first(form);
    if (word(op, "%struct") || word(op, "%union") ||
        word(op, "defstruct") || word(op, "defunion"))
        module_error(form, "this definition is not supported in local module projects yet");
    if (word(op, "declaim")) {
        for (Value specs = rest(form); specs.tag == PAIR; specs = rest(specs)) {
            Value spec = first(specs);
            if (!starts(spec, "%struct") && !starts(spec, "%union")) continue;
            Value args = rest(spec);
            Value name = args.tag == PAIR ? first(args) : nil();
            if (name.tag == PAIR) name = first(name);
            if (name.tag != SYM || name.as.symbol[0] != '\001')
                module_error(form, "macro-generated aggregate declarations are not supported in modules yet");
        }
    }
    if ((word(op, "defun") || word(op, "defmacro") ||
         word(op, "defvar") || word(op, "defparameter")) &&
        module_function_name(form).as.symbol[0] != '\001')
        module_error(form, "macro-generated top-level definitions are not supported in modules yet");
}

static Value module_aggregate_name(Value left, Value right) {
    Value separator[] = {left, symbol("-")};
    Value joined[] = {prim_join_names(separator), right};
    return prim_join_names(joined);
}

static void add_module_callable(LocalModule *module, Value form, Value name, Value target) {
    if (strchr(name.as.symbol, ':'))
        module_error(form, "a module definition needs an unqualified name");
    if (module_entry(module->functions, name.as.symbol).tag != NIL)
        module_error(form, "duplicate callable definition in module");
    module->functions = cons(list2(name, target), module->functions);
}

static void add_module_aggregate_operation(LocalModule *module, Value form,
                                        Value prefix, Value suffix,
                                        Value internal_prefix, Value internal_suffix) {
    Value name = module_aggregate_name(prefix, suffix);
    Value target = module_aggregate_name(internal_prefix, internal_suffix);
    add_module_callable(module, form, name, target);
}

static Value module_aggregate_head(Value form) {
    Value args = rest(form);
    if (args.tag != PAIR)
        module_error(form, "expected an aggregate name");
    Value head = first(args);
    if (head.tag != SYM && (head.tag != PAIR || first(head).tag != SYM))
        module_error(form, "expected an aggregate name or a parameterized aggregate name");
    return head;
}

static void index_module_fields(LocalModule *module, Value form, Value fields,
                                Value owner, Value internal) {
    for (; fields.tag == PAIR; fields = rest(fields)) {
        Value field = first(fields);
        if (field.tag != PAIR || first(field).tag != SYM || rest(field).tag != PAIR ||
            rest(rest(field)).tag != NIL)
            module_error(form, "expected an aggregate field of the form (NAME TYPE)");
        Value name = first(field);
        add_module_aggregate_operation(module, form, owner, name, internal, name);
    }
}

static void index_module_aggregate(LocalModule *module, Value form) {
    int union_type = starts(form, "defunion");
    Value head = module_aggregate_head(form);
    Value name = head.tag == PAIR ? first(head) : head;
    if (strchr(name.as.symbol, ':'))
        module_error(form, "a module type needs an unqualified name");
    if (module_entry(module->types, name.as.symbol).tag != NIL)
        module_error(form, "duplicate nominal type in module");
    static const char *const reserved[] = {"array-of", "list-of", "function", "mut", "move",
        "fixnum", "integer", "float", "boolean", "symbol", "string", "list", "sexp",
        "forall", "file", "t"};
    for (size_t i = 0; i < sizeof(reserved) / sizeof(*reserved); ++i)
        if (word(name, reserved[i])) module_error(form, "record name conflicts with a built-in type");
    Value internal = prim_gensym(NULL);
    module->types = cons(list2(name, internal), module->types);
    Value make = symbol("make"), copy = symbol("copy"), predicate = symbol("p");
    add_module_aggregate_operation(module, form, name, predicate, internal, predicate);
    Value members = rest(rest(form));
    if (!union_type) {
        add_module_aggregate_operation(module, form, make, name, make, internal);
        add_module_aggregate_operation(module, form, copy, name, copy, internal);
        index_module_fields(module, form, members, name, internal);
        return;
    }
    for (; members.tag == PAIR; members = rest(members)) {
        Value variant = first(members);
        if (variant.tag != PAIR || first(variant).tag != SYM)
            module_error(form, "expected a union case of the form (NAME FIELD ...)");
        Value case_name = first(variant);
        if (strchr(case_name.as.symbol, ':') || word(case_name, "var") ||
            word(case_name, "list") || word(case_name, "cons") || word(case_name, "t"))
            module_error(form, "union case needs an unqualified, non-reserved name");
        if (module_entry(module->cases, case_name.as.symbol).tag != NIL)
            module_error(form, "duplicate union case in module");
        Value internal_case = prim_gensym(NULL);
        module->cases = cons(list2(case_name, internal_case), module->cases);
        add_module_aggregate_operation(module, form, make, case_name, make, internal_case);
        index_module_fields(module, form, rest(variant), case_name, internal_case);
    }
}

static void index_module_functions(LocalModule *module) {
    for (Value forms = module->forms; forms.tag == PAIR; forms = rest(forms)) {
        Value form = first(forms);
        if (starts(form, "defstruct") || starts(form, "defunion"))
            index_module_aggregate(module, form);
        else if (starts(form, "defun") || starts(form, "defmacro"))
            add_module_callable(module, form, module_function_name(form), prim_gensym(NULL));
        else if (starts(form, "defvar") || starts(form, "defparameter")) {
            Value name = module_function_name(form);
            if (word(name, "t") || strchr(name.as.symbol, ':'))
                module_error(form, "a module variable needs an unqualified, non-reserved name");
            if (module_entry(module->variables, name.as.symbol).tag == NIL)
                module->variables = cons(list2(name, prim_gensym(NULL)), module->variables);
        } else
            check_module_expanded_form(form);
    }
}

static void bind_module_import(LocalModule *module, Value form) {
    Value args = rest(form);
    SourceLocation location = source_location(form.source_line);
    ModulePath path = resolve_module_path(form, module);
    Value target_name = symbol(path.path);
    LocalModule *target = find_local_module(target_name);
    Value alias = nil(), names = nil();
    int selective = 0;
    for (Value options = rest(args); options.tag == PAIR;) {
        Value option = first(options);
        options = rest(options);
        if (options.tag != PAIR) module_error(form, "missing local import option value");
        Value value = first(options);
        options = rest(options);
        if (word(option, ":as") && alias.tag == NIL && valid_local_module_name(value))
            alias = value;
        else if (word(option, ":only") && !selective && (value.tag == PAIR || value.tag == NIL)) {
            names = value;
            selective = 1;
        } else
            module_error(form, "expected :as ALIAS or :only (NAME ...) on local import");
    }
    if (!selective && alias.tag == NIL) alias = path.qualifier;
    if (alias.tag != NIL) {
        Value prior = module_entry(module->aliases, alias.as.symbol);
        if (prior.tag == PAIR && !word(first(prior), target->path)) {
            fprintf(stderr, "%s:%zu: module alias %s conflicts between %s and %s\n",
                    location.path, location.line, alias.as.symbol,
                    find_local_module(first(prior))->name, target->name);
            norn_exit(1);
        }
        if (prior.tag == NIL)
            module->aliases = cons(list2(alias, target_name), module->aliases);
    }
    for (; names.tag == PAIR; names = rest(names)) {
        Value name = first(names);
        if (name.tag != SYM) module_error(form, "expected a name in :only");
        Value entry = module_entry(target->exports, name.as.symbol);
        if (entry.tag == NIL) {
            fprintf(stderr, "%s:%zu: module %s does not export %s\n",
                    location.path, location.line, target->name, name.as.symbol);
            norn_exit(1);
        }
        Value prior = module_entry(module->selective, name.as.symbol);
        if (module_entry(module->functions, name.as.symbol).tag != NIL ||
            module_entry(module->variables, name.as.symbol).tag != NIL ||
            module_entry(module->types, name.as.symbol).tag != NIL ||
            module_entry(module->cases, name.as.symbol).tag != NIL ||
            (prior.tag != NIL && !word(first(prior), first(entry).as.symbol))) {
            Value origin = prior.tag == PAIR ? first(rest(prior)) : symbol(module->name);
            fprintf(stderr, "%s:%zu: import %s conflicts between %s and %s\n",
                    location.path, location.line, name.as.symbol,
                    origin.as.symbol, target->name);
            norn_exit(1);
        }
        if (prior.tag == NIL)
            module->selective = cons(cons(name, cons(first(entry), list2(symbol(target->name), first(rest(entry))))),
                                     module->selective);
    }
}

static void collect_module_exports(LocalModule *module, Value form) {
    for (Value names = rest(form); names.tag == PAIR; names = rest(names)) {
        Value name = first(names), binding = nil(), kind = nil();
        if (name.tag == PAIR) {
            Value target = first(name), options = rest(name);
            if (target.tag != SYM || !strchr(target.as.symbol, ':') || target.as.symbol[0] == ':' ||
                !starts(options, ":as") || rest(options).tag != PAIR || rest(rest(options)).tag != NIL)
                module_error(form, "expected a re-export of the form (alias:name :as NAME)");
            name = first(rest(options));
            binding = lookup_module_name(form, target, NULL);
            kind = first(rest(binding));
        } else if (name.tag == SYM) {
            Value callable = module_entry(module->functions, name.as.symbol);
            Value type = module_entry(module->types, name.as.symbol);
            Value variant = module_entry(module->cases, name.as.symbol);
            Value variable = module_entry(module->variables, name.as.symbol);
            if ((callable.tag == PAIR) + (type.tag == PAIR) +
                (variant.tag == PAIR) + (variable.tag == PAIR) > 1)
                module_error(form, "export name belongs to more than one kind of definition");
            if (callable.tag == PAIR) {
                binding = callable;
                kind = symbol("callable");
            } else if (type.tag == PAIR) {
                binding = type;
                kind = symbol("type");
            } else if (variant.tag == PAIR) {
                binding = variant;
                kind = symbol("case");
            } else {
                binding = variable;
                kind = symbol("variable");
            }
        }
        if (name.tag != SYM || strchr(name.as.symbol, ':'))
            module_error(form, "expected an unqualified name in export");
        if (binding.tag != PAIR) module_error(form, "export names an undefined local definition");
        if (module_entry(module->exports, name.as.symbol).tag != NIL)
            module_error(form, "duplicate exported name");
        module->exports = cons(list3(name, first(binding), kind), module->exports);
    }
}

static Value rename_module_declaration(Value form) {
    Value specifications = nil();
    Value *tail = &specifications;
    for (Value entries = rest(form); entries.tag == PAIR; entries = rest(entries)) {
        Value spec = first(entries);
        int function_type = starts(spec, "ftype");
        if ((!function_type && !starts(spec, "type")) || rest(spec).tag != PAIR)
            module_error(form, "expected an ftype or type declaration in module");
        Value bindings = function_type ? current_module->functions : current_module->variables;
        Value args = rest(spec);
        Value names = nil();
        Value *name_tail = &names;
        for (Value cursor = rest(args); cursor.tag == PAIR; cursor = rest(cursor)) {
            Value name = first(cursor);
            Value entry = name.tag == SYM ? module_entry(bindings, name.as.symbol) : nil();
            if (entry.tag != PAIR) module_error(form, "declaration must name a definition in this module");
            *name_tail = cons(first(entry), nil());
            name_tail = &name_tail->as.pair->rest;
        }
        *tail = cons(cons(first(spec), cons(resolve_module_type(first(args)), names)), nil());
        tail = &tail->as.pair->rest;
    }
    return at_line(cons(first(form), specifications), form.source_line);
}

static Value rename_module_fields(Value items, Value parameters) {
    Value fields = nil();
    Value *tail = &fields;
    for (; items.tag == PAIR; items = rest(items)) {
        Value field = first(items);
        Value type = rewrite_module_type(first(rest(field)), parameters);
        *tail = cons(list2(first(field), type), nil());
        tail = &tail->as.pair->rest;
    }
    return fields;
}

static Value rename_module_aggregate(Value form) {
    int union_type = starts(form, "defunion");
    Value head = module_aggregate_head(form);
    Value name = head.tag == PAIR ? first(head) : head;
    Value parameters = head.tag == PAIR ? rest(head) : nil();
    Value internal = first(module_entry(current_module->types, name.as.symbol));
    if (head.tag == PAIR) internal = cons(internal, parameters);
    Value members = rest(rest(form)), body = nil();
    if (union_type) {
        Value *tail = &body;
        for (; members.tag == PAIR; members = rest(members)) {
            Value variant = first(members);
            Value case_name = first(variant);
            Value target = first(module_entry(current_module->cases, case_name.as.symbol));
            *tail = cons(cons(target, rename_module_fields(rest(variant), parameters)), nil());
            tail = &tail->as.pair->rest;
        }
    } else {
        body = rename_module_fields(members, parameters);
    }
    Value spec = cons(symbol(union_type ? "%union" : "%struct"), cons(internal, body));
    return at_line(list2(symbol("declaim"), spec), form.source_line);
}

static Value expand_local_module(LocalModule *module, MacroContext *context) {
    current_module = module;
    module->functions = module->variables = module->types = module->cases = nil();
    module->exports = module->aliases = module->selective = nil();
    index_module_functions(module);
    for (Value forms = module->forms; forms.tag == PAIR; forms = rest(forms))
        if (starts(first(forms), "import")) bind_module_import(module, first(forms));
    Value program = nil();
    Value *tail = &program;
    for (Value forms = module->forms; forms.tag == PAIR; forms = rest(forms)) {
        Value form = first(forms);
        if (starts(form, "import")) continue;
        if (starts(form, "export")) {
            collect_module_exports(module, form);
            continue;
        }
        if (starts(form, "defun") || starts(form, "defmacro")) {
            Value name = module_function_name(form);
            Value entry = module_entry(module->functions, name.as.symbol);
            form = at_line(cons(first(form), cons(first(entry), rest(rest(form)))), form.source_line);
        } else if (starts(form, "defvar") || starts(form, "defparameter")) {
            Value name = module_function_name(form);
            Value entry = module_entry(module->variables, name.as.symbol);
            form = at_line(cons(first(form), cons(first(entry), rest(rest(form)))), form.source_line);
        } else if (starts(form, "defstruct") || starts(form, "defunion")) {
            form = rename_module_aggregate(form);
        } else if (starts(form, "declaim")) {
            form = rename_module_declaration(form);
        }
        *tail = cons(form, nil());
        tail = &tail->as.pair->rest;
    }
    Value installation;
    Value expanded = expand_program_forms(program, context, &installation);
    if (installation.tag != NIL) module_error(installation, "macroexpand is not supported in local modules yet");
    for (Value declarations = expanded; declarations.tag == PAIR; declarations = rest(declarations)) {
        Value form = first(declarations);
        if (starts(form, "export") || starts(form, "import"))
            module_error(form, "module declarations must be written at top level");
    }
    current_module = NULL;
    return expanded;
}

static Value expand_project_program(Value forms) {
    if (!project_root[0]) return expand_program(forms);
    forms = normalize_package_imports(forms);
    Value first_import = nil();
    visit_local_imports(forms, NULL, 0, &first_import);
    if (first_import.tag == NIL) return expand_program(forms);

    const char *entry_path = source_filename;
    LocalModule entry = {.name = "entry", .forms = forms, .package = nil()};
    *ready_tail = &entry;
    MacroContext *context = macro_context(1);
    Value program = nil();
    Value *tail = &program;
    for (LocalModule *module = ready_modules; module; module = module->ready_next) {
        source_filename = module == &entry ? entry_path : module->path;
        Value expanded = expand_local_module(module, context);
        for (; expanded.tag == PAIR; expanded = rest(expanded)) {
            *tail = cons(first(expanded), nil());
            tail = &tail->as.pair->rest;
        }
    }
    source_filename = entry_path;
#ifndef NORN_ARCHIVED_MACROS
    program = include_core_library(program, context);
#endif
    destroy_macro_context(context);
    ready_modules = NULL;
    ready_tail = &ready_modules;
    return program;
}

int main(int argc, char **argv) {
    if (argc == 2 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-v"))) {
        puts(NORN_VERSION);
        return 0;
    }
    program_argc = argc;
    program_argv = argv;
    const char *input = NULL, *output = NULL;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc && !output) output = argv[++i];
        else if ((!strcmp(argv[i], "-") || argv[i][0] != '-') && !input) input = argv[i];
        else fail("usage: nornc [input|-] [-o executable|object.o]");
    }
    if (input && strcmp(input, "-") != 0) {
        if (!freopen(input, "rb", stdin)) {
            perror(input);
            return 1;
        }
        check_project_manifest(input);
    }
    initialize_source_path(input && strcmp(input, "-") != 0 ? input : NULL);
    if (!output) {
        norn_entry(NULL);
        if (fflush(stdout) == EOF) fail("output write failed");
        release_managed_storage();
            return 0;
    }

    struct timespec start;
    int timed = clock_gettime(CLOCK_MONOTONIC, &start) == 0;
    static char ir[] = "/tmp/norn-ir-XXXXXX";
    size_t length = strlen(output);
    const char suffix[] = ".tmp.XXXXXX";
    if (length > SIZE_MAX - sizeof(suffix)) fail("output path too long");
    if (atexit(remove_temps) != 0) fail("could not register temporary cleanup");
    char *temporary = malloc(length + sizeof(suffix));
    if (!temporary) fail("out of memory");
    output_template = temporary;
    memcpy(temporary, output, length);
    memcpy(temporary + length, suffix, sizeof(suffix));

    int fd = mkstemp(ir);
    if (fd < 0) { perror("mkstemp"); return 1; }
    ir_temp = ir;
    if (dup2(fd, STDOUT_FILENO) < 0) { perror("dup2"); return 1; }
    if (fd != STDOUT_FILENO) close(fd);

    fprintf(stderr, "nornc: checking and emitting LLVM IR (%s)\n", source_filename);
    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("IR write failed");
    fd = mkstemp(temporary);
    if (fd < 0) { perror(output); return 1; }
    output_temp = temporary;
    close(fd);
    int object_only = length >= 2 && strcmp(output + length - 2, ".o") == 0;
    static char object[] = "/tmp/norn-object-XXXXXX";
    if (!object_only) {
        fd = mkstemp(object);
        if (fd < 0) { perror("mkstemp"); return 1; }
        object_temp = object;
        close(fd);
    }
    int result = compile_ir(ir, object_only ? temporary : object, object_only ? NULL : temporary);
    if (!result && rename(temporary, output) != 0) { perror(output); result = 1; }
    remove_temps();
    release_managed_storage();
    if (!result) {
        struct timespec end;
        if (timed && clock_gettime(CLOCK_MONOTONIC, &end) == 0) {
            double seconds = (double)(end.tv_sec - start.tv_sec)
                           + (double)(end.tv_nsec - start.tv_nsec) / 1e9;
            fprintf(stderr, "nornc: built %s in %.2f s\n", output, seconds);
        } else {
            fprintf(stderr, "nornc: built %s\n", output);
        }
    }
    return result;
}
#else
int main(int argc, char **argv) {
    program_argc = argc;
    program_argv = argv;
    initialize_source_path(NULL);
    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("output write failed");
    release_managed_storage();
    return 0;
}
#endif

#endif
