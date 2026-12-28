#define _POSIX_C_SOURCE 200809L
static _Noreturn void norn_exit(int status);
#define NORN_EXIT norn_exit
#include "norn_runtime.h"

extern void norn_entry(Env *);

#ifdef NORN_COMPILER_DRIVER
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
static void remove_temps(void);
#endif

/* Fatal diagnostics do not return to generated frames. Keep their
   allocations available for process teardown, independently of RC. */
enum ManagedKind {
    MANAGED_INTEGER, MANAGED_STRING, MANAGED_MIXED_PAIR, MANAGED_TYPED_PAIR,
    MANAGED_CELL, MANAGED_CLOSURE, MANAGED_MACRO_DATA, MANAGED_BOOTSTRAP, MANAGED_KIND_COUNT
};
#ifdef NORN_RC_DEBUG
static size_t live_objects[MANAGED_KIND_COUNT];
#define live_integer_boxes live_objects[MANAGED_INTEGER]
#define live_string_boxes live_objects[MANAGED_STRING]
#define live_mixed_pairs live_objects[MANAGED_MIXED_PAIR]
#define live_typed_pairs live_objects[MANAGED_TYPED_PAIR]
#define live_word_cells live_objects[MANAGED_CELL]
#define live_closures live_objects[MANAGED_CLOSURE]
#endif
union ManagedAllocation {
    struct {
        union ManagedAllocation *next, **previous;
#ifdef NORN_RC_DEBUG
        enum ManagedKind kind;
#endif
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
#ifdef NORN_RC_DEBUG
    entry->links.kind = kind;
    ++live_objects[kind];
#else
    (void)kind;
#endif
    return entry + 1;
}

static void free_managed(void *allocation) {
    if (!allocation) return;
    ManagedAllocation *entry = (ManagedAllocation *)allocation - 1;
    *entry->links.previous = entry->links.next;
    if (entry->links.next) entry->links.next->links.previous = entry->links.previous;
#ifdef NORN_RC_DEBUG
    --live_objects[entry->links.kind];
#endif
    free(entry);
}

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
    char text[];
};
static AtomEntry *symbol_table[ATOM_BUCKETS], *string_literals[ATOM_BUCKETS];
static void register_managed_cleanup(void);

static Value *interned_symbol(const char *name) {
    size_t hash = 0;
    for (const unsigned char *byte = (const unsigned char *)name; *byte; ++byte)
        hash = hash * 33 + *byte;
    AtomEntry **bucket = &symbol_table[hash % ATOM_BUCKETS];
    for (AtomEntry *entry = *bucket; entry; entry = entry->next)
        if (strcmp(entry->text, name) == 0) return &entry->value;
    size_t size = strlen(name) + 1;
    if (size > SIZE_MAX - sizeof(AtomEntry)) fail("symbol too long");
    register_managed_cleanup();
    AtomEntry *entry = malloc(sizeof(*entry) + size);
    if (!entry) fail("out of memory");
    memcpy(entry->text, name, size);
    *entry = (AtomEntry){.next = *bucket, .value = {.tag = SYM, .as.symbol = entry->text}};
    entry->value.integer_owner = &entry->value;
    *bucket = entry;
    return &entry->value;
}

static const char *intern_symbol(const char *name) { return interned_symbol(name)->as.symbol; }

static Value *constant_string_value(const char *text) {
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

static void release_managed_storage(void);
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
static struct Pair *reusable_mixed_pair;
#endif
static struct WordPair *pending_lists;
static struct Function *pending_closures;

static struct Pair *new_mixed_pair(void) {
    register_managed_cleanup();
    struct Pair *pair = NULL;
#ifndef NORN_RC_DEBUG
    pair = reusable_mixed_pair;
    reusable_mixed_pair = NULL;
#endif
    if (!pair) pair = allocate_managed(sizeof(*pair), MANAGED_MIXED_PAIR);
    *pair = (struct Pair){.references = 1, .as_sexp = {.tag = PAIR, .as.pair = pair}};
    return pair;
}

static struct Pair *new_interpreted_pair(void) {
    if (!building_values) fail("missing value construction scope");
    struct Pair *pair = new_mixed_pair();
    pair->next = building_values->pairs;
    building_values->pairs = pair;
    return pair;
}

static struct Pair *make_mixed_pair(Value first, Value rest) {
    struct Pair *pair = new_mixed_pair();
    pair->first = first;
    pair->rest = rest;
    return pair;
}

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
        free_managed(box);
    }
}

static Value *box_integer(int64_t value) {
    if (value >= inline_integer_min && value <= inline_integer_max)
        return (Value *)(uintptr_t)(((uint64_t)value << 1) | INLINE_INTEGER_TAG);
    register_managed_cleanup();
    IntegerBox *box = allocate_managed(sizeof(*box), MANAGED_INTEGER);
    if (!box) fail("out of memory");
    *box = (IntegerBox){integer_boxes, &integer_boxes, 1, value};
    if (integer_boxes) integer_boxes->previous = &box->next;
    integer_boxes = box;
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
    free_managed(box);
}

#ifdef NORN_RC_DEBUG
size_t nr_live_integer_boxes(void) { return live_integer_boxes; }
#endif

static StringBox *string_boxes;
#ifdef NORN_RC_DEBUG
size_t nr_live_string_boxes(void) { return live_string_boxes; }
#endif

static StringBox *checked_string_box(const char *word) {
    StringBox *box = string_box_word(word);
#ifdef NORN_RC_DEBUG
    if (box) {
        for (StringBox *live = string_boxes; live; live = live->next)
            if (live == box) return live;
        fail("use of a released string");
    }
#endif
    return box;
}

void nr_retain_string(const char *word) {
    StringBox *box = checked_string_box(word);
    if (!box) return;
    if (box->references == SIZE_MAX) fail("string reference count overflow");
    ++box->references;
}

void nr_release_string(const char *word) {
    StringBox *box = checked_string_box(word);
    if (!box || --box->references) return;
    *box->previous = box->next;
    if (box->next) box->next->previous = box->previous;
    free_managed(box);
}

static const char *read_counted_string(const char *text) {
    size_t length = strlen(text) + 1;
    if (length > SIZE_MAX - sizeof(StringBox)) fail("string too long");
    register_managed_cleanup();
    StringBox *box = allocate_managed(sizeof(*box) + length, MANAGED_STRING);
    if (!box) fail("out of memory");
    *box = (StringBox){.next = string_boxes, .previous = &string_boxes, .references = 1,
                       .build_next = building_values->strings};
    if (string_boxes) string_boxes->previous = &box->next;
    string_boxes = box;
    building_values->strings = box;
    memcpy(box->text, text, length);
    return (const char *)((uintptr_t)box | STRING_BOX_TAG);
}

static void check_strings(void) {
#ifdef NORN_RC_DEBUG
    if (live_string_boxes) {
        fprintf(stderr, "norn: %zu live strings at exit\n", live_string_boxes);
        abort();
    }
#endif
}

static void retain_value(Value value) {
    switch (value.tag) {
    case INT:
        if (value.integer_owner) nr_integer_box_retain(value.integer_owner);
        break;
    case STR: nr_retain_string(value.as.string); break;
    case PAIR:
        if (value.as.pair->references) {
            if (value.as.pair->references == SIZE_MAX) fail("list reference count overflow");
            ++value.as.pair->references;
        }
        break;
    case TYPED_LIST: nr_word_list_retain(value.as.typed_list->head); break;
    case FN: nr_closure_retain(value.as.function); break;
    default: break;
    }
}

static void release_value(Value value) {
    switch (value.tag) {
    case INT:
        if (value.integer_owner) nr_integer_box_release(value.integer_owner);
        break;
    case STR: nr_release_string(value.as.string); break;
    case PAIR: {
        struct Pair *pair = value.as.pair;
        if (pair->references && --pair->references == 0) {
            pair->next = pending_pairs;
            pending_pairs = pair;
            drain_reference_queue();
        }
        break;
    }
    case TYPED_LIST: nr_word_list_release(value.as.typed_list->head); break;
    case FN: nr_closure_release(value.as.function); break;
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

static inline Env *bind(Env *outer, int id, Value value) {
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
        nr_release_string((const char *)((uintptr_t)box | STRING_BOX_TAG));
    }
#ifdef NORN_C_BOOTSTRAP
    while (builder->environments) {
        Env *env = builder->environments;
        builder->environments = env->temporary_next;
        free_managed(env);
    }
#endif
}

static Value sexp_value(Value *word) {
    uintptr_t bits = (uintptr_t)word;
    if (bits & INLINE_INTEGER_TAG) {
        uint64_t payload = bits >> 1;
        if (payload & (UINT64_C(1) << 62))
            return integer(-(int64_t)((UINT64_C(1) << 63) - payload));
        return integer((int64_t)payload);
    }
    if (checked_string_box((const char *)word)) return string((const char *)word);
    IntegerBox *box = integer_box(word);
    if (!box) return *word;
    Value value = integer(box->value);
    value.integer_owner = word;
    return value;
}

static Value *box(Value value) {
    if (value.tag == INT) {
        if (!value.integer_owner) return box_integer(value.as.integer);
        nr_integer_box_retain(value.integer_owner);
        return value.integer_owner;
    }
    if (value.integer_owner) return value.integer_owner;
    if (value.tag == PAIR && value.as.pair->as_sexp.tag == PAIR) {
        retain_value(value);
        if (value.source_line && value.as.pair->references)
            value.as.pair->as_sexp.source_line = value.source_line;
        return &value.as.pair->as_sexp;
    }
    if (value.tag == TYPED_LIST) {
        retain_value(value);
        return &value.as.typed_list->as_sexp;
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

void nr_sexp_retain(Value *word) { retain_value(sexp_value(word)); }
void nr_sexp_release(Value *word) { release_value(sexp_value(word)); }

Value *nr_nil(void) { return box(nil()); }
Value *nr_integer(int64_t n) { return box(integer(n)); }
Value *nr_symbol(const char *s) { return box(symbol(s)); }
Value *nr_string(const char *s) {
    if (checked_string_box(s)) return (Value *)s;
    return box(string(s));
}
const char *nr_unbox_string(Value *value) {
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
int nr_string_equal(const char *left, const char *right) {
    (void)checked_string_box(left);
    (void)checked_string_box(right);
    return strcmp(string_text(left), string_text(right)) == 0;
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
        return (Value){.tag = TYPED_LIST, .as.typed_list = (struct TypedList *)(bits & ~(uintptr_t)1)};
    return (Value){.tag = PAIR, .as.pair = list};
}

struct Pair *nr_print_mixed_list(struct Pair *list) {
    print_value(list_as_sexp(list));
    return list;
}

void nr_mixed_list_retain(struct Pair *list) { retain_value(list_as_sexp(list)); }
void nr_mixed_list_release(struct Pair *list) { release_value(list_as_sexp(list)); }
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
    Value value = list_as_sexp(list);
    if (value.tag == PAIR) return &value.as.pair->as_sexp;
    if (value.tag == TYPED_LIST) return &value.as.typed_list->as_sexp;
    return &static_nil;
}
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
    if (!((uintptr_t)list & 1)) return box(list->first);
    Value value = list_as_sexp(list);
    return box(prim_car(&value));
}
struct Pair *nr_list_cons(Value *head, struct Pair *tail) {
    return make_mixed_pair(sexp_value(head), list_as_sexp(tail));
}
_Noreturn void nr_scalar_error(const char *message) { fail(message ? message : "nil"); }

#ifndef NORN_RC_DEBUG
static struct WordPair *reusable_pair;
#endif
#ifdef NORN_RC_DEBUG
size_t nr_live_typed_pairs(void) { return live_typed_pairs; }
#endif
struct WordPair *nr_word_cons(uint64_t head, struct WordPair *tail, uint64_t element_type) {
    register_managed_cleanup();
    struct WordPair *pair = NULL;
#ifndef NORN_RC_DEBUG
    pair = reusable_pair;
    reusable_pair = NULL;
#endif
    if (!pair) pair = allocate_managed(sizeof(*pair), MANAGED_TYPED_PAIR);
    if (!pair) fail("out of memory");
    *pair = (struct WordPair){.head = head, .tail = tail, .element_type = element_type,
                             .references = 1};
    pair->view = (struct TypedList){.head = pair, .element_type = element_type,
                    .as_sexp = {.tag = TYPED_LIST, .as.typed_list = &pair->view}};
    return pair;
}
struct WordPair *nr_checked_list(Value *value, uint64_t element_type) {
    Value list = sexp_value(value);
    /* Validation may report an error and exit. Complete it before creating nodes. */
    (void)copy_checked_list(list, element_type, NULL, NULL, NULL);
    return copy_checked_list(list, element_type, nr_word_cons, nr_retain_string, NULL);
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
    queue_dead_list(&pending_lists, list);
    drain_reference_queue();
}
static void destroy_word_pair(struct WordPair *dead) {
    queue_dead_list(&pending_lists, dead->tail);
    if (dead->element_type % WORD_TYPE_BASE == WORD_LIST)
        queue_dead_list(&pending_lists, (struct WordPair *)(uintptr_t)dead->head);
    else if (dead->element_type % WORD_TYPE_BASE == WORD_STRING)
        nr_release_string((const char *)(uintptr_t)dead->head);
#ifndef NORN_RC_DEBUG
    if (!reusable_pair) {
        reusable_pair = dead;
        return;
    }
#endif
    free_managed(dead);
}
uint64_t nr_word_car(struct WordPair *list) {
    if (!list) fail("car of an empty typed list");
    return list->head;
}
struct WordPair *nr_take_word_cdr(struct WordPair *list) {
    if (!list) return NULL;
    struct WordPair *tail = list->tail;
    if (list->references == 1) list->tail = NULL;
    else nr_word_list_retain(tail);
    nr_word_list_release(list);
    return tail;
}
struct Pair *nr_take_mixed_cdr(struct Pair *list) {
    if (!list) return NULL;
    Value value = list_as_sexp(list);
    if (value.tag == TYPED_LIST) {
        struct WordPair *tail = nr_take_word_cdr(value.as.typed_list->head);
        return tail ? list_view(typed_list(tail, tail->element_type)) : NULL;
    }
    Value tail = value.as.pair->rest;
    if (value.as.pair->references == 1) value.as.pair->rest = nil();
    else retain_value(tail);
    release_value(value);
    return list_view(tail);
}
static void check_lists(void) {
#ifndef NORN_RC_DEBUG
    free_managed(reusable_pair);
    free_managed(reusable_mixed_pair);
    reusable_pair = NULL;
    reusable_mixed_pair = NULL;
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
    return list ? &list->view.as_sexp : &static_nil;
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
    case 3: nr_release_string((const char *)(uintptr_t)value); break;
    case 4: nr_mixed_list_release((struct Pair *)(uintptr_t)value); break;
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
    while (building_values) finish_building_values(building_values);
    destroy_macro_context(installed_macros);
    installed_macros = NULL;
    check_closures();
    check_lists();
    release_integer_storage();
    check_strings();
    check_word_cells();
    clear_atom_table(symbol_table);
    clear_atom_table(string_literals);
#ifdef NORN_RC_DEBUG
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
    /* All remaining references belong to frames that will never resume.
       Free each allocation once without traversing edges into freed data. */
    while (managed_allocations) free_managed(managed_allocations + 1);
    while (global_roots) {
        GlobalRoot *root = global_roots;
        global_roots = root->next;
        free(root);
    }
    building_values = NULL;
    installed_macros = NULL;
    integer_boxes = NULL;
    string_boxes = NULL;
#ifndef NORN_RC_DEBUG
    reusable_pair = NULL;
    reusable_mixed_pair = NULL;
#endif
#ifdef NORN_COMPILER_DRIVER
    remove_temps();
#endif
    exit(status);
}

struct WordPair *nr_unbox_word_list(Value *value, uint64_t element_type) {
    Value decoded = sexp_value(value);
    if (decoded.tag == NIL) return NULL;
    if (decoded.tag != TYPED_LIST || decoded.as.typed_list->element_type != element_type)
        fail("typed list does not match parameter type");
    return decoded.as.typed_list->head;
}
struct Pair *nr_list_cons_integer(int64_t head, struct Pair *tail) {
    Value *word = box_integer(head);
    return make_mixed_pair(sexp_value(word), list_as_sexp(tail));
}
Value *nr_read_sexp(void) {
    ValueBuilder builder;
    start_building_values(&builder);
    Value *result = box(read_input());
    finish_building_values(&builder);
    return result;
}
struct Pair *nr_expand_program_word(struct Pair *forms) {
    ValueBuilder builder;
    start_building_values(&builder);
    Value value = expand_program(list_as_sexp(forms));
    retain_value(value);
    finish_building_values(&builder);
    nr_mixed_list_release(forms);
    return list_view(value);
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
Value *nr_cons_owned(Value *head, Value *tail) {
    Value rest = sexp_value(tail);
    if (rest.tag != NIL && rest.tag != PAIR && rest.tag != TYPED_LIST)
        fail("cons expects a list tail");
    return &make_mixed_pair(sexp_value(head), rest)->as_sexp;
}
Value *nr_cons(Value *head, Value *tail) {
    nr_sexp_retain(head);
    nr_sexp_retain(tail);
    return nr_cons_owned(head, tail);
}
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
    CAPTURE_MIXED_LIST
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
        case CAPTURE_STRING: nr_release_string((const char *)(uintptr_t)word); break;
        case CAPTURE_CELL: nr_word_cell_release((WordCell *)(uintptr_t)word); break;
        case CAPTURE_MIXED_LIST: nr_mixed_list_release((struct Pair *)(uintptr_t)word); break;
        }
    }
    free_managed(dead);
}

static void drain_reference_queue(void) {
    static int draining;
    if (draining) return;
    draining = 1;
    while (pending_pairs || pending_lists || pending_closures) {
        if (pending_pairs) {
            struct Pair *dead = pending_pairs;
            pending_pairs = dead->next;
            release_value(dead->first);
            release_value(dead->rest);
#ifndef NORN_RC_DEBUG
            if (!reusable_mixed_pair) {
                reusable_mixed_pair = dead;
                continue;
            }
#endif
            free_managed(dead);
        } else if (pending_lists) {
            struct WordPair *dead = pending_lists;
            pending_lists = dead->pending;
            destroy_word_pair(dead);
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
        return native_primitive(prim_##id, (Value[]){sexp_value(a), sexp_value(b)}); \
    }
#define PRIMITIVE_ABI(text, id, count, a, b, result) PRIMITIVE_ABI_##count(id)
NORN_PRIMITIVES_PRIMARY(PRIMITIVE_ABI)
#undef PRIMITIVE_ABI
#undef PRIMITIVE_ABI_0
#undef PRIMITIVE_ABI_1
#undef PRIMITIVE_ABI_2

#ifndef NORN_C_BOOTSTRAP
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
static char *output_template;
static void remove_temps(void) {
    if (ir_temp) unlink(ir_temp);
    if (object_temp) unlink(object_temp);
    ir_temp = object_temp = NULL;
    free(output_template);
    output_template = NULL;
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
            return 0;
    }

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

    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("IR write failed");
    fd = mkstemp(temporary);
    if (fd < 0) { perror(output); return 1; }
    object_temp = temporary;
    close(fd);
    int result = compile_ir(ir, temporary);
    if (!result && rename(temporary, output) != 0) { perror(output); result = 1; }
    remove_temps();
    release_managed_storage();
    return result;
}
#else
int main(void) {
    norn_entry(NULL);
    if (fflush(stdout) == EOF) fail("output write failed");
    release_managed_storage();
    return 0;
}
#endif

#endif
