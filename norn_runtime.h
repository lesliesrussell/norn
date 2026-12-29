#ifndef NORN_RUNTIME_H
#define NORN_RUNTIME_H

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef NORN_EXIT
#define NORN_EXIT exit
#endif

static const char *source_filename = "<stdin>";
static const struct NornString *source_path_string;
static size_t source_line;
static const char *source_function;
static int evaluating_macro;

static inline _Noreturn void fail(const char *message) {
    if (evaluating_macro) {
        fprintf(stderr, "%s:%zu: %s during macro evaluation\n", source_filename,
                source_line ? source_line : 1, message);
        fputs("help: check the arguments and predicates in the macro body\n", stderr);
    } else fprintf(stderr, "norn: %s\n", message);
    NORN_EXIT(1);
}

typedef struct Value Value;
typedef struct Env Env;
typedef Value (*Body)(Env *, const Value *);
typedef Value (*Primitive)(const Value *);
typedef void (*NativeCode)(void);
enum Tag { UNSET, NIL, INT, SYM, STR, PAIR, TYPED_LIST, FN, END, RECORD };
struct Value {
    enum Tag tag;
    union {
        int64_t integer;
        const char *symbol;
        const struct NornString *string;
        struct Pair *pair;
        struct WordPair *typed_list;
        struct Function *function;
        struct NativeRecord *record;
    } as;
    size_t source_line;
    void *integer_owner;
};
struct Pair {
    Value first, rest;
    size_t references;
    struct Pair *next;
    Value as_sexp;
};
struct WordPair {
    uint64_t head;
    struct WordPair *tail;
    uint64_t metadata;
};
enum WordType { WORD_INT = 1, WORD_BOOL, WORD_SYMBOL, WORD_STRING, WORD_LIST };
static const uint64_t WORD_TYPE_BASE = 8;
/* Seven bits encode nesting depth and one of four terminal element types.
   The remaining bits count owners until the cell enters the release queue. */
enum { WORD_KIND_MASK = 127, WORD_REFERENCE = 128 };

static inline uint64_t word_pair_type(const struct WordPair *cell) {
    unsigned kind = cell->metadata & WORD_KIND_MASK;
    uint64_t type = kind % 4 + 1;
    for (unsigned depth = kind / 4; depth; --depth)
        type = WORD_LIST + WORD_TYPE_BASE * type;
    return type;
}

struct Function {
    size_t arity;
    Body body;
    Primitive primitive;
    Env *env;
    NativeCode code;
    const uint64_t *captures;
    size_t capture_count;
    size_t references;
    struct Function *pending;
    const char *signature;
    struct EvalFunction *interpreted;
    Value as_sexp;
    struct Function *build_next;
};
struct Env { int id; Value value; Env *outer, *temporary_next; };

static inline Value nil(void) { return (Value){.tag = NIL}; }
static inline Value integer(int64_t n) { return (Value){.tag = INT, .as.integer = n}; }
static inline Value symbol(const char *s) { return (Value){.tag = SYM, .as.symbol = s}; }
typedef struct NornString { size_t length; } NornString;
enum { STRING_BOX_TAG = 4 };
typedef struct StringBox StringBox;
struct StringBox {
#ifdef NORN_RC_DEBUG
    StringBox *next, **previous;
#endif
    size_t references;
    StringBox *build_next;
    NornString string;
    char text[];
};
static inline StringBox *string_box_word(const NornString *word) {
    uintptr_t bits = (uintptr_t)word;
    return (bits & 7) == STRING_BOX_TAG ? (StringBox *)(bits & ~(uintptr_t)7) : NULL;
}
static inline size_t string_length(const NornString *word) {
    StringBox *box = string_box_word(word);
    return (box ? &box->string : word)->length;
}
static inline const char *string_text(const NornString *word) {
    StringBox *box = string_box_word(word);
    return box ? box->text : (const char *)(word + 1);
}
static inline int equal_strings(const NornString *left, const NornString *right) {
    size_t length = string_length(left);
    return length == string_length(right) && memcmp(string_text(left), string_text(right), length) == 0;
}
static inline Value string(const NornString *s) { return (Value){.tag = STR, .as.string = s}; }
static struct Pair *new_interpreted_pair(void);
static inline Value cons(Value first, Value rest) {
    if (rest.tag != NIL && rest.tag != PAIR && rest.tag != TYPED_LIST) fail("cons expects a list tail");
    struct Pair *p = new_interpreted_pair();
    p->first = first;
    p->rest = rest;
    return (Value){.tag = PAIR, .as.pair = p};
}
enum { COMPACT_PAIR_BIT = 2, SOURCE_NODE_BIT = 4 };
static inline int is_compact_pair(const struct Pair *pair) {
    return ((uintptr_t)pair & COMPACT_PAIR_BIT) != 0;
}
static inline int is_source_node(const struct Pair *pair) {
    return ((uintptr_t)pair & SOURCE_NODE_BIT) != 0;
}
static Value source_node_first(struct Pair *pair);
static Value source_node_rest(struct Pair *pair);
static Value prim_program_tree(const Value *args);
static inline struct Pair *pair_identity(struct Pair *pair) {
    if (!is_compact_pair(pair) && !is_source_node(pair) && pair->as_sexp.integer_owner)
        return pair->as_sexp.integer_owner;
    return pair;
}
static Value compact_first(struct Pair *pair);
static Value compact_rest(struct Pair *pair);
static inline Value first(Value v) {
    if (v.tag != PAIR) fail("first expects a nonempty list");
    struct Pair *pair = pair_identity(v.as.pair);
    if (is_source_node(pair)) return source_node_first(pair);
    return is_compact_pair(pair) ? compact_first(pair) : pair->first;
}
static inline Value rest(Value v) {
    if (v.tag != PAIR) fail("rest expects a nonempty list");
    struct Pair *pair = pair_identity(v.as.pair);
    if (is_source_node(pair)) return source_node_rest(pair);
    return is_compact_pair(pair) ? compact_rest(pair) : pair->rest;
}
static inline int64_t number(Value v) {
    if (v.tag != INT) fail("expected an integer");
    return v.as.integer;
}
static inline int truth(Value v) {
    return v.tag != NIL;
}
static inline Value boolean(int value) { return value ? symbol("t") : nil(); }
static inline Value typed_list(struct WordPair *head, uint64_t element_type) {
    if (!head) return nil();
    (void)element_type;
    return (Value){.tag = TYPED_LIST, .as.typed_list = head};
}
static inline Value unpack_word(uint64_t bits, uint64_t type) {
    switch (type % WORD_TYPE_BASE) {
    case WORD_INT: return integer((int64_t)bits);
    case WORD_BOOL: return boolean(bits != 0);
    case WORD_SYMBOL: return bits ? symbol((const char *)(uintptr_t)bits) : nil();
    case WORD_STRING: return string((const NornString *)(uintptr_t)bits);
    case WORD_LIST: return typed_list((struct WordPair *)(uintptr_t)bits, type / WORD_TYPE_BASE);
    default: fail("invalid word type");
    }
}
#ifdef NORN_C_BOOTSTRAP
static inline Env *bind(Env *outer, int id, Value value);
static inline Value closure(size_t arity, Body body, Env *env);
#endif
static inline Value *slot(Env *env, int id) {
    for (; env; env = env->outer) if (env->id == id) return &env->value;
    fail("missing lexical binding");
}
static inline Value lookup(Env *env, int id) { return *slot(env, id); }
static inline Value global(Value v) {
    if (v.tag == UNSET) fail("global used before initialization");
    return v;
}
static inline Value apply(Value v, size_t argc, const Value *argv) {
    if (v.tag != FN) fail("application expects a function");
    struct Function *f = v.as.function;
    if (f->arity != argc) fail("wrong number of arguments");
    if (f->primitive) return f->primitive(argv);
    return f->body(f->env, argv);
}

typedef struct {
    FILE *file;
    unsigned char *buffer;
    size_t offset;
    size_t size;
    int interactive;
    int data;
    int fd;
    int recover_io;
    int io_error;
    size_t list_depth;
    int ch;
    size_t line;
} Reader;
enum { READER_BUFFER_SIZE = 65536 };
static inline ssize_t read_bytes(int fd, void *destination, size_t size) {
    ssize_t count;
    do {
        count = read(fd, destination, size);
    } while (count < 0 && errno == EINTR);
    return count;
}
static inline void advance(Reader *r) {
    if (r->ch == '\n') ++r->line;
    if (r->buffer) {
        if (r->offset == r->size) {
            if (r->interactive && fflush(stdout) == EOF) fail("output write failed");
            ssize_t count = read_bytes(r->fd, r->buffer, READER_BUFFER_SIZE);
            if (count < 0) {
                if (!r->recover_io) fail("source read failed");
                r->io_error = errno;
                count = 0;
            }
            r->offset = 0;
            r->size = (size_t)count;
        }
        r->ch = r->offset < r->size ? r->buffer[r->offset++] : EOF;
    } else {
        r->ch = fgetc(r->file);
        if (r->ch == EOF && ferror(r->file)) fail("source read failed");
    }
}
static inline _Noreturn void read_error(Reader *r, const char *message) {
    fprintf(stderr, "%s:%zu: %s\n", source_filename, r->line, message);
    fputs("help: check the form and its delimiters at this line\n", stderr);
    NORN_EXIT(1);
}
static inline int delimiter(int ch) {
    return ch == EOF || isspace(ch) || ch == '(' || ch == ')' || ch == '\'' || ch == ';' || ch == '|' || ch == '#' || ch == '`' || ch == ',' || ch == '"';
}
static inline void whitespace(Reader *r) {
    while (r->ch != EOF) {
        if (isspace(r->ch)) advance(r);
        else if (r->ch == ';') {
            while (r->ch != EOF && r->ch != '\n') advance(r);
        } else break;
    }
}
static inline int number_prefix(const unsigned char *text, size_t length) {
    if (length == 2 && text[0] == '1' && (text[1] == '+' || text[1] == '-'))
        return 0;
    size_t i = length && (text[0] == '+' || text[0] == '-');
    if (i < length && text[i] == '.') ++i;
    return i < length && text[i] >= '0' && text[i] <= '9';
}
static inline _Noreturn void unsupported_number(const char *path, size_t line,
                                                const unsigned char *text, size_t length) {
    fprintf(stderr, "%s:%zu: unsupported number: ", path, line);
    fwrite(text, 1, length, stderr);
    fputc('\n', stderr);
    NORN_EXIT(1);
}
static const char *intern_symbol(const char *name);
static const NornString *read_counted_string_bytes(const char *text, size_t length);
static Value *interned_symbol_span(const unsigned char *text, size_t length, int fold);
static unsigned char *token_scratch;
static size_t token_capacity;

static inline void append_token_bytes(size_t *length, const unsigned char *text, size_t size) {
    if (size > SIZE_MAX - *length) fail("token too large");
    size_t total = *length + size;
    if (total > token_capacity) {
        size_t capacity = token_capacity ? token_capacity : 128;
        while (capacity < total) {
            if (capacity > SIZE_MAX / 2) fail("token too large");
            capacity *= 2;
        }
        unsigned char *larger = realloc(token_scratch, capacity);
        if (!larger) fail("out of memory");
        token_scratch = larger;
        token_capacity = capacity;
    }
    if (size) memcpy(token_scratch + *length, text, size);
    *length = total;
}

static inline int token_integer(const unsigned char *text, size_t length, int64_t *result) {
    int negative = length && text[0] == '-';
    size_t index = length && (negative || text[0] == '+');
    if (index == length) return 0;
    uint64_t value = 0;
    uint64_t limit = (uint64_t)INT64_MAX + negative;
    int overflow = 0;
    for (; index < length; ++index) {
        unsigned digit = (unsigned)text[index] - '0';
        if (digit > 9) return 0;
        if (value > limit / 10 || (value == limit / 10 && digit > limit % 10))
            overflow = 1;
        value = value * 10 + digit;
    }
    if (overflow) return -1;
    *result = negative ? (value == limit ? INT64_MIN : -(int64_t)value) : (int64_t)value;
    return 1;
}

typedef struct { const unsigned char *text; size_t length; } TokenSpan;

static inline TokenSpan scan_buffered_atom(Reader *r) {
    if (!r->buffer || !r->offset || r->offset > r->size || r->size > READER_BUFFER_SIZE)
        read_error(r, "invalid buffered atom position");
    size_t length = 0;
    const unsigned char *text = NULL;
    for (;;) {
        const unsigned char *start = r->buffer + r->offset - 1;
        const unsigned char *end = r->buffer + r->size;
        const unsigned char *stop = start;
        while (stop != end && !delimiter(*stop)) {
            if (*stop <= 1 && !r->recover_io) read_error(r, "reserved control byte in source");
            ++stop;
        }
        if (stop != end) {
            r->offset = (size_t)(stop - r->buffer) + 1;
            r->ch = *stop;
            if (!length) {
                text = start;
                length = (size_t)(stop - start);
            } else append_token_bytes(&length, start, (size_t)(stop - start));
            break;
        }
        append_token_bytes(&length, start, (size_t)(stop - start));
        r->offset = r->size;
        advance(r);
        if (delimiter(r->ch)) break;
    }
    return (TokenSpan){text ? text : token_scratch, length};
}

static inline Value read_atom(Reader *r) {
    int escaped = r->ch == '|';
    size_t line = r->line;
    size_t length = 0;
    const unsigned char *text = NULL;
    if (!escaped && r->buffer) {
        TokenSpan token = scan_buffered_atom(r);
        text = token.text;
        length = token.length;
    } else {
        if (escaped) advance(r);
        while (escaped ? r->ch != '|' : !delimiter(r->ch)) {
            if (r->ch == EOF || r->ch <= 1)
                read_error(r, r->ch == EOF ? "unterminated escaped symbol" : "reserved control byte in source");
            if (escaped && r->ch == '\\') {
                advance(r);
                if (r->ch == EOF || r->ch <= 1) read_error(r, "invalid symbol escape");
            }
            unsigned char byte = (unsigned char)r->ch;
            append_token_bytes(&length, &byte, 1);
            advance(r);
        }
        if (escaped) advance(r);
    }
    if (!text) text = token_scratch;
    if (length == 3 && (escaped ? !memcmp(text, "nil", 3) :
                       tolower(text[0]) == 'n' && tolower(text[1]) == 'i' && tolower(text[2]) == 'l'))
        return nil();
    if (!escaped && length == 1 && text[0] == '.') read_error(r, "dotted lists are unsupported");
    int64_t number;
    int integer_kind = escaped ? 0 : token_integer(text, length, &number);
    if (integer_kind < 0) read_error(r, "integer out of range");
    if (integer_kind) return integer(number);
    if (!escaped && number_prefix(text, length))
        unsupported_number(source_filename, line, text, length);
    return *interned_symbol_span(text, length, !escaped);
}

static Value read_compact_list(Reader *r, unsigned depth);
static Value read_compact_quote(const char *operator, Value operand);
static inline Value read_form(Reader *r, unsigned depth) {
    if (depth > 1024) read_error(r, "source nesting too deep");
    whitespace(r);
    if (r->ch == EOF) return (Value){.tag = END};
    size_t start_line = r->line;
    if (r->ch == ')') read_error(r, "unexpected ')'");
    if (r->ch == '\'' || r->ch == '#' || r->ch == '`' || r->ch == ',') {
        const char *op;
        switch (r->ch) {
        case '\'': op = "quote"; advance(r); break;
        case '`': op = "quasiquote"; advance(r); break;
        case ',':
            advance(r);
            if (r->ch == '@') {
                advance(r);
                op = "unquote-splicing";
            } else op = "unquote";
            break;
        default:
            advance(r);
            if (r->ch != '\'') read_error(r, "expected #' reader syntax");
            advance(r);
            op = "function";
        }
        Value quoted = read_form(r, depth + 1);
        if (quoted.tag == END) read_error(r, "missing quoted form");
        if (r->data) return read_compact_quote(op, quoted);
        Value form = cons(symbol(op), cons(quoted, nil()));
        form.source_line = start_line;
        return form;
    }
    if (r->ch == '(') {
        advance(r);
        if (r->data) return read_compact_list(r, depth);
        Value list = nil();
        Value *tail = &list;
        whitespace(r);
        while (r->ch != ')') {
            if (r->ch == EOF) read_error(r, "unterminated list");
            *tail = cons(read_form(r, depth + 1), nil());
            tail = &tail->as.pair->rest;
            whitespace(r);
        }
        advance(r);
        list.source_line = start_line;
        return list;
    }
    if (r->ch == '"') {
        advance(r);
        size_t size = 0, capacity = 32;
        char *text = malloc(capacity);
        if (!text) fail("out of memory");
        while (r->ch != '"') {
            if (r->ch == '\\') advance(r);
            if (r->ch == EOF) {
                free(text);
                read_error(r, "unterminated string");
            }
            if (size == capacity - 1) {
                if (capacity > SIZE_MAX / 2) {
                    free(text);
                    fail("string too long");
                }
                capacity *= 2;
                char *next = realloc(text, capacity);
                if (!next) {
                    free(text);
                    fail("out of memory");
                }
                text = next;
            }
            text[size++] = (char)r->ch;
            advance(r);
        }
        advance(r);
        Value value = string(read_counted_string_bytes(text, size));
        free(text);
        value.source_line = start_line;
        return value;
    }
    Value atom = read_atom(r);
    atom.source_line = start_line;
    return atom;
}

static inline void print_symbol(const char *name) {
    if (*name == 1) {
        printf("#:%s", name + 1);
        return;
    }
    int escaped = !*name || number_prefix((const unsigned char *)name, strlen(name)) || strcmp(name, ".") == 0;
    for (const unsigned char *p = (const unsigned char *)name; *p && !escaped; ++p)
        escaped = delimiter(*p) || tolower(*p) != *p || *p == '\\';
    if (!escaped) {
        fputs(name, stdout);
        return;
    }
    putchar('|');
    for (; *name; ++name) {
        if (*name == '|' || *name == '\\') putchar('\\');
        putchar((unsigned char)*name);
    }
    putchar('|');
}
static inline void print_value(Value v);
static void print_record(const struct NativeRecord *record);
static inline void print_typed_items(const struct WordPair *list) {
    for (const struct WordPair *p = list; p; p = p->tail) {
        if (p != list) putchar(' ');
        print_value(unpack_word(p->head, word_pair_type(list)));
    }
}
static inline void print_value(Value v) {
    switch (v.tag) {
    case NIL: fputs("nil", stdout); break;
    case INT: printf("%" PRId64, v.as.integer); break;
    case SYM: print_symbol(v.as.symbol); break;
    case STR:
        putchar('"');
        { const unsigned char *text = (const unsigned char *)string_text(v.as.string);
          size_t length = string_length(v.as.string);
          for (size_t i = 0; i < length; ++i) {
              if (text[i] == '"' || text[i] == '\\') putchar('\\');
              putchar(text[i]);
          }
        }
        putchar('"');
        break;
    case FN: fputs("<fn>", stdout); break;
    case END: fputs("<eof>", stdout); break;
    case RECORD: print_record(v.as.record); break;
    case PAIR:
        putchar('(');
        while (v.tag == PAIR) {
            print_value(first(v));
            v = rest(v);
            if (v.tag == PAIR || v.tag == TYPED_LIST) putchar(' ');
        }
        if (v.tag == TYPED_LIST) print_typed_items(v.as.typed_list);
        putchar(')');
        break;
    case TYPED_LIST:
        putchar('(');
        print_typed_items(v.as.typed_list);
        putchar(')');
        break;
    default: fail("invalid value");
    }
}

static inline void c_string_bytes(const char *s, size_t length) {
    putchar('"');
    for (size_t i = 0; i < length; ++i) printf("\\%03o", (unsigned char)s[i]);
    putchar('"');
}
static inline void c_string(const char *s) { c_string_bytes(s, strlen(s)); }
static inline void c_integer(int64_t n) {
    if (n == INT64_MIN) fputs("INT64_MIN", stdout);
    else if (n < 0) printf("(-INT64_C(%" PRId64 "))", -n);
    else printf("INT64_C(%" PRId64 ")", n);
}

static inline Value prim_add(const Value *a) {
    int64_t x = number(a[0]), y = number(a[1]);
    if ((y > 0 && x > INT64_MAX - y) || (y < 0 && x < INT64_MIN - y))
        fail("integer overflow");
    return integer(x + y);
}
static inline Value prim_sub(const Value *a) {
    int64_t x = number(a[0]), y = number(a[1]);
    if ((y > 0 && x < INT64_MIN + y) || (y < 0 && x > INT64_MAX + y))
        fail("integer overflow");
    return integer(x - y);
}
static inline Value prim_mul(const Value *a) {
    int64_t x = number(a[0]), y = number(a[1]);
    if ((y > 0 && (x > INT64_MAX / y || x < INT64_MIN / y)) ||
        (y < 0 && ((x > 0 && y < INT64_MIN / x) || (x < 0 && x < INT64_MAX / y))))
        fail("integer overflow");
    return integer(x * y);
}
static inline int64_t checked_divide(int64_t x, int64_t y) {
    if (!y) fail("division by zero");
    if (x == INT64_MIN && y == -1) fail("integer overflow");
    return x / y;
}
static inline Value prim_div(const Value *a) {
    return integer(checked_divide(number(a[0]), number(a[1])));
}
static inline Value prim_lt(const Value *a) { return boolean(number(a[0]) < number(a[1])); }
static inline Value prim_gt(const Value *a) { return boolean(number(a[0]) > number(a[1])); }
static inline Value prim_le(const Value *a) { return boolean(number(a[0]) <= number(a[1])); }
static inline Value prim_ge(const Value *a) { return boolean(number(a[0]) >= number(a[1])); }
static inline Value prim_num_ne(const Value *a) { return boolean(number(a[0]) != number(a[1])); }
static inline Value prim_num_eq(const Value *a) { return boolean(number(a[0]) == number(a[1])); }
static inline Value prim_eql(const Value *a) {
    Value x = a[0], y = a[1];
    if (x.tag != y.tag) return nil();
    switch (x.tag) {
    case INT: return boolean(x.as.integer == y.as.integer);
    case SYM: return boolean(strcmp(x.as.symbol, y.as.symbol) == 0);
    case STR: return boolean(x.as.string == y.as.string);
    case PAIR: return boolean(pair_identity(x.as.pair) == pair_identity(y.as.pair));
    case TYPED_LIST: return boolean(x.as.typed_list == y.as.typed_list);
    case FN: return boolean(x.as.function == y.as.function);
    case RECORD: return boolean(x.as.record == y.as.record);
    default: return boolean(1);
    }
}
static inline Value prim_cons(const Value *a) { return cons(a[0], a[1]); }
static inline Value prim_car(const Value *a) {
    if (a[0].tag == TYPED_LIST) {
        struct WordPair *view = a[0].as.typed_list;
        return unpack_word(view->head, word_pair_type(view));
    }
    return a[0].tag == NIL ? nil() : first(a[0]);
}
static inline Value prim_cdr(const Value *a) {
    if (a[0].tag == TYPED_LIST) {
        struct WordPair *view = a[0].as.typed_list;
        return typed_list(view->tail, word_pair_type(view));
    }
    return a[0].tag == NIL ? nil() : rest(a[0]);
}
static inline int equal_values(Value left, Value right) {
    for (;;) {
        if (truth(prim_eql((Value[]){left, right}))) return 1;
        if (left.tag == STR && right.tag == STR)
            return equal_strings(left.as.string, right.as.string);
        if ((left.tag != PAIR && left.tag != TYPED_LIST) ||
            (right.tag != PAIR && right.tag != TYPED_LIST)) return 0;
        if (!equal_values(prim_car(&left), prim_car(&right))) return 0;
        left = prim_cdr(&left);
        right = prim_cdr(&right);
    }
}
static inline Value prim_equal(const Value *a) {
    return boolean(equal_values(a[0], a[1]));
}
static inline Value clone(Value v) {
    if (v.tag != PAIR) return v;
    Value result = nil();
    Value *tail = &result;
    while (v.tag == PAIR) {
        *tail = cons(clone(first(v)), nil());
        tail = &tail->as.pair->rest;
        v = rest(v);
    }
    return result;
}
static inline Value prim_sexp_list_view(const Value *a) {
    if (a[0].tag != NIL && a[0].tag != PAIR && a[0].tag != TYPED_LIST)
        fail("expected a list");
    return a[0];
}
static inline Value prim_to_sexp(const Value *a) { return a[0]; }
static inline Value prim_clone(const Value *a) { return clone(a[0]); }
static inline Value prim_null(const Value *a) { return boolean(a[0].tag == NIL); }
static inline Value prim_consp(const Value *a) { return boolean(a[0].tag == PAIR || a[0].tag == TYPED_LIST); }
static inline Value prim_symbolp(const Value *a) { return boolean(a[0].tag == SYM || a[0].tag == NIL); }
static inline Value prim_stringp(const Value *a) { return boolean(a[0].tag == STR); }
static inline Value prim_string_eq(const Value *a) {
    if (a[0].tag != STR || a[1].tag != STR) fail("string= expects strings");
    return boolean(equal_strings(a[0].as.string, a[1].as.string));
}
static inline Value prim_integerp(const Value *a) { return boolean(a[0].tag == INT); }
static inline Value prim_end(const Value *a) { return boolean(a[0].tag == END); }
static inline Reader *input_reader(void) {
    static Reader r = {.ch = ' ', .line = 1};
    static unsigned char buffer[READER_BUFFER_SIZE];
    if (!r.file) {
        r.file = stdin;
        struct stat info;
        r.interactive = fstat(STDIN_FILENO, &info) != 0 || !S_ISREG(info.st_mode);
        r.fd = STDIN_FILENO;
        r.buffer = buffer;
    }
    return &r;
}
static inline Value read_input(void) {
    return read_form(input_reader(), 0);
}
static inline Value prim_read(const Value *a) {
    (void)a;
    return read_input();
}
static inline Value prim_print(const Value *a) { print_value(a[0]); return a[0]; }
static inline Value prim_newline(const Value *a) { (void)a; putchar('\n'); return nil(); }
static inline Value prim_emit(const Value *a) {
    if (a[0].tag != SYM) fail("emit expects a symbol");
    fputs(a[0].as.symbol, stdout);
    return nil();
}
static inline Value prim_cstr(const Value *a) {
    if (a[0].tag == STR) c_string_bytes(string_text(a[0].as.string), string_length(a[0].as.string));
    else if (a[0].tag == SYM) c_string(a[0].as.symbol);
    else fail("emit-c-string expects a symbol or string");
    return nil();
}
static inline Value prim_cint(const Value *a) { c_integer(number(a[0])); return nil(); }
static inline Value prim_syntax_origin(const Value *a) {
    Value result = a[1];
    if (a[0].source_line) result.source_line = a[0].source_line;
    return result;
}

static inline Value prim_source_path(const Value *args) {
    (void)args;
    return string(source_path_string);
}
static inline Value prim_source_form_line(const Value *args) {
    return integer((int64_t)(args[0].source_line ? args[0].source_line : source_line));
}
static inline Value prim_source_context(const Value *a) {
    Value form = a[0];
    if (form.source_line) {
        source_line = form.source_line;
        source_function = NULL;
        if (form.tag == PAIR) {
            Value op = first(form), args = rest(form);
            if (op.tag == SYM && strcmp(op.as.symbol, "defun") == 0 && args.tag == PAIR) {
                Value name = first(args);
                if (name.tag == SYM) source_function = name.as.symbol;
            }
        }
    }
    return nil();
}

static inline Value prim_native_source_p(const Value *args) {
    (void)args;
#ifdef NORN_SEED_READER
    return nil();
#else
    return boolean(1);
#endif
}
static inline Value prim_join_names(const Value *args) {
    if (args[0].tag != SYM || args[1].tag != SYM) fail("join-names expects two symbols");
    size_t left = strlen(args[0].as.symbol), right = strlen(args[1].as.symbol);
    if (left > SIZE_MAX - right - 1) fail("symbol name too long");
    char *joined = malloc(left + right + 1);
    if (!joined) fail("out of memory");
    memcpy(joined, args[0].as.symbol, left);
    memcpy(joined + left, args[1].as.symbol, right + 1);
    const char *name = intern_symbol(joined);
    free(joined);
    return symbol(name);
}

/* IR fragments hold existing symbols and fixnums. Emit them without
   constructing intermediate strings or calling back into Norn per item. */
static inline Value prim_emit_ir_fragments(const Value *args) {
    for (Value parts = args[0]; parts.tag != NIL; parts = prim_cdr(&parts)) {
        Value part = prim_car(&parts);
        if (part.tag == INT) printf("%" PRId64, part.as.integer);
        else if (part.tag == SYM) fputs(part.as.symbol, stdout);
        else fail("expected an integer or symbol in an IR fragment");
    }
    return nil();
}

static inline Value prim_emit_llvm_string(const Value *args) {
    Value value = args[0];
    const char *data = value.tag == STR ? string_text(value.as.string) :
                       value.tag == SYM ? value.as.symbol : NULL;
    if (!data) fail("expected a string or symbol in LLVM constant");
    size_t length = value.tag == STR ? string_length(value.as.string) : strlen(data);
    if (value.tag == STR) printf("{ i64, [%zu x i8] } { i64 %zu, ", length + 1, length);
    printf("[%zu x i8] c\"", length + 1);
    for (size_t i = 0; i < length; ++i) printf("\\%02X", (unsigned char)data[i]);
    fputs("\\00\"", stdout);
    if (value.tag == STR) fputs(" }", stdout);
    return nil();
}

static size_t abi_mismatches;

static inline Value prim_abi_audit_p(const Value *args) {
    (void)args;
    const char *mode = getenv("NORN_ABI_AUDIT");
    return mode && strcmp(mode, "1") == 0 ? symbol("t") : nil();
}

static inline void print_abi_type(Value type) {
    if (type.tag == SYM) {
        fputs(type.as.symbol, stderr);
    } else if (type.tag == PAIR) {
        fputc('(', stderr);
        while (type.tag == PAIR) {
            print_abi_type(first(type));
            type = rest(type);
            if (type.tag == PAIR) fputc(' ', stderr);
        }
        fputc(')', stderr);
    } else {
        fputs(type.tag == NIL ? "nil" : "unknown", stderr);
    }
}

static inline Value prim_abi_mismatch(const Value *args) {
    Value form = args[0], types = args[1];
    fprintf(stderr, "%s:%zu: ", source_filename,
            form.source_line ? form.source_line : (source_line ? source_line : 1));
    if (source_function) fprintf(stderr, "in %s: ", source_function);
    if (form.tag == PAIR && first(form).tag == SYM)
        fprintf(stderr, "%s: ", first(form).as.symbol);
    fputs("expected ", stderr);
    print_abi_type(first(types));
    fputs(", actual ", stderr);
    print_abi_type(first(rest(types)));
    fputc('\n', stderr);
    ++abi_mismatches;
    return nil();
}

static inline Value prim_abi_audit_finish(const Value *args) {
    (void)args;
    fprintf(stderr, "ABI mismatches: %zu\n", abi_mismatches);
    NORN_EXIT(abi_mismatches ? 1 : 0);
}

static inline Value prim_capture_cycle_error(const Value *a) {
    fprintf(stderr, "%s:%zu: captured mutable binding %s has a type that can contain a closure\n",
            source_filename, a[0].source_line ? a[0].source_line : (source_line ? source_line : 1),
            a[0].tag == SYM ? a[0].as.symbol : "<unknown>");
    fputs("help: pass the changing value explicitly or declare a cycle-safe type\n", stderr);
    NORN_EXIT(1);
}

static inline Value prim_error(const Value *a) {
    if (a[0].tag != SYM) fail("error expects a symbol");
    const char *message = a[0].as.symbol;
    if (source_line) {
        fprintf(stderr, "%s:%zu: ", source_filename, source_line);
        if (source_function) fprintf(stderr, "in %s: ", source_function);
        fprintf(stderr, "%s\n", message);
        if (strstr(message, "type"))
            fputs("help: check the ftype declaration and guard mixed data with a predicate\n", stderr);
        else if (strstr(message, "move"))
            fputs("help: borrow before consuming the value, or use the new owner\n", stderr);
        else
            fputs("help: check the form and its operands at this line\n", stderr);
        NORN_EXIT(1);
    }
    fail(message);
}

static Value prim_length(const Value *args);
static Value prim_string_byte(const Value *args);
static Value prim_string_subseq(const Value *args);
static Value prim_string_subseq_from(const Value *args);
static Value prim_join_strings(const Value *args);
static Value prim_integer_to_string(const Value *args);

static inline Value builtin(const char *name);
static inline Value lookup_builtin(const char *name);
#include "macro_runtime.h"

#define NORN_PRIMITIVES_PRIMARY(X) \
 X("+", add, 2, INT, INT, INT) X("-", sub, 2, INT, INT, INT) \
 X("*", mul, 2, INT, INT, INT) X("/", div, 2, INT, INT, INT) \
 X("<", lt, 2, INT, INT, BOOL) X("=", num_eq, 2, INT, INT, BOOL) \
 X(">", gt, 2, INT, INT, BOOL) X("<=", le, 2, INT, INT, BOOL) \
 X(">=", ge, 2, INT, INT, BOOL) X("/=", num_ne, 2, INT, INT, BOOL) \
 X("eql", eql, 2, ANY, ANY, BOOL) X("equal", equal, 2, ANY, ANY, BOOL) \
 X("cons", cons, 2, ANY, LIST, PAIR) X("car", car, 1, LIST, ANY, ANY) \
 X("cdr", cdr, 1, LIST, ANY, LIST) X("null", null, 1, ANY, ANY, BOOL) \
 X("consp", consp, 1, ANY, ANY, BOOL) X("symbolp", symbolp, 1, ANY, ANY, BOOL) \
 X("integerp", integerp, 1, ANY, ANY, BOOL) X("end-of-input-p", end, 1, ANY, ANY, BOOL) \
 X("stringp", stringp, 1, ANY, ANY, BOOL) X("string=", string_eq, 2, STR, STR, BOOL) \
 X("read", read, 0, ANY, ANY, ANY) X("prin1", print, 1, ANY, ANY, ANY) \
 X("terpri", newline, 0, ANY, ANY, NIL) X("emit", emit, 1, SYM, ANY, NIL) \
 X("emit-c-string", cstr, 1, ANY, ANY, NIL) X("emit-c-integer", cint, 1, INT, ANY, NIL) \
 X("capture-cycle-error", capture_cycle_error, 1, SYM, ANY, ANY) \
 X("error", error, 1, SYM, ANY, ANY) X("clone", clone, 1, ANY, ANY, ANY) \
 X("source-path", source_path, 0, ANY, ANY, STR) \
 X("source-form-line", source_form_line, 1, ANY, ANY, INT) \
 X("source-context", source_context, 1, ANY, ANY, NIL) \
 X("native-source-p", native_source_p, 0, ANY, ANY, BOOL) \
 X("%program-tree", program_tree, 1, ANY, ANY, LIST) \
 X("join-names", join_names, 2, SYM, SYM, SYM) \
 X("emit-ir-fragments", emit_ir_fragments, 1, ANY, ANY, NIL) \
 X("emit-llvm-string", emit_llvm_string, 1, ANY, ANY, NIL) \
 X("abi-audit-p", abi_audit_p, 0, ANY, ANY, ANY) \
 X("abi-mismatch", abi_mismatch, 2, ANY, ANY, NIL) \
 X("abi-audit-finish", abi_audit_finish, 0, ANY, ANY, NIL) \
 X("syntax-origin", syntax_origin, 2, ANY, ANY, ANY) \
 X("sexp-list-view", sexp_list_view, 1, ANY, ANY, LIST) X("to-sexp", to_sexp, 1, ANY, ANY, ANY) \
 X("append", append, 2, LIST, LIST, LIST) X("%syntax-append", syntax_append, 2, LIST, LIST, LIST) X("gensym", gensym, 0, ANY, ANY, SYM) \
 X("macroexpand", macroexpand, 1, ANY, ANY, ANY) \
 X("macro-error", macro_error, 2, ANY, SYM, ANY) \
 X("expand-program", expand_program, 1, LIST, ANY, LIST) \
 X("install-macros", install_macros, 1, LIST, ANY, NIL)

#define NORN_PRIMITIVES(X) \
 NORN_PRIMITIVES_PRIMARY(X) \
 X("length", length, 1, ANY, ANY, INT) \
 X("string-byte", string_byte, 2, STR, INT, INT) \
 X("%string-subseq", string_subseq, 3, STR, INT, STR) \
 X("%string-subseq-from", string_subseq_from, 2, STR, INT, STR) \
 X("join-strings", join_strings, 1, LIST, ANY, STR) \
 X("integer-to-string", integer_to_string, 1, INT, ANY, STR) \
 X("truncate", div, 2, INT, INT, INT) X("eq", eql, 2, ANY, ANY, BOOL)

static inline Value lookup_builtin(const char *name) {
#define MATCH(text, id, count, a, b, result) \
    if (strcmp(name, text) == 0) { \
        static struct Function f = {.arity = count, .primitive = prim_##id, \
                                    .as_sexp = {.tag = FN, .as.function = &f}}; \
        return (Value){.tag = FN, .as.function = &f}; \
    }
    NORN_PRIMITIVES(MATCH)
#undef MATCH
    return (Value){.tag = UNSET};
}

static inline Value builtin(const char *name) {
    Value value = lookup_builtin(name);
    if (value.tag == UNSET) fail("unknown primitive");
    return value;
}
#endif
