#define NORN_SEED_READER
#define NORN_C_BOOTSTRAP
#include "native_runtime.c"

enum {
    T_NIL = 1 << NIL, T_INT = 1 << INT, T_SYM = 1 << SYM, T_STR = 1 << STR,
    T_FLT = 1 << FLT, T_NUM = T_INT | T_FLT,
    T_PAIR = 1 << PAIR, T_FN = 1 << FN, T_END = 1 << END,
    T_LIST = T_NIL | T_PAIR | (1 << TYPED_LIST), T_BOOL = T_NIL | T_SYM, T_ANY = T_LIST | T_NUM | T_SYM | T_STR | T_FN | T_END
};
typedef struct {
    unsigned mask;
    int arity;                   /* -1 when the function signature is unknown */
    unsigned args[2], result;    /* Argument constraints for primitives */
} Type;
static const Type unknown = {T_ANY, -1, {T_ANY, T_ANY}, T_ANY};
#define TYPE(mask) ((Type){T_##mask, -1, {T_ANY, T_ANY}, T_ANY})

typedef struct Binding Binding;
struct Binding {
    const char *name;
    Type type;
    int id;
    Binding *next;
};
typedef struct { int id; Type type; } Expr;
typedef struct Form Form;
struct Form {
    Value value;
    size_t line;
    Binding *definition;
    Expr code;
    Form *next;
};

static Binding *globals, *functions;
static Value assigned;
static int next_binding, next_expr;
static size_t line;

static _Noreturn void compile_error(const char *message, const char *name) {
    fprintf(stderr, "norn:%zu: %s%s%s\n", line, message, name ? ": " : "", name ? name : "");
    NORN_EXIT(1);
}

static int named(Value v, const char *name) {
    return v.tag == SYM && strcmp(v.as.symbol, name) == 0;
}

static int reserved(Value name) {
    return named(name, "t") || named(name, "defun") || named(name, "defvar") ||
           named(name, "defparameter") || named(name, "lambda") || named(name, "if") ||
           named(name, "let*") || named(name, "quote") || named(name, "progn") ||
           named(name, "cond") || named(name, "setq") || named(name, "setf") ||
           named(name, "function") || named(name, "funcall") ||
           named(name, "borrow") || named(name, "move");
}

static const char *identifier(Value name) {
    if (name.tag != SYM || reserved(name)) compile_error("expected a binding name", NULL);
    return name.as.symbol;
}

static int is_list(Value value) { return value.tag == NIL || value.tag == PAIR; }

static int length(Value v) {
    int n = 0;
    for (; v.tag == PAIR; v = rest(v)) {
        if (n == INT_MAX) compile_error("list too long", NULL);
        ++n;
    }
    return n;
}

static void count(Value list, int n, const char *form) {
    if (!is_list(list) || length(list) != n) compile_error("wrong number of operands", form);
}

static Binding *find(Binding *scope, const char *name) {
    for (; scope; scope = scope->next)
        if (strcmp(scope->name, name) == 0) return scope;
    return NULL;
}

static Binding *add(Binding *scope, const char *name, Type type) {
    if (next_binding == INT_MAX) compile_error("too many bindings", NULL);
    Binding *b = bootstrap_record(sizeof(*b));
    *b = (Binding){name, type, next_binding++, scope};
    return b;
}

static void free_bindings(Binding *scope, Binding *outer) {
    while (scope != outer) {
        Binding *binding = scope;
        scope = scope->next;
        free_managed(binding);
    }
}

static Type primitive_type(const char *name) {
#define MATCH(text, id, count, a, b, result) \
    if (strcmp(name, text) == 0) return (Type){T_FN, count, {T_##a, T_##b}, T_##result};
    NORN_PRIMITIVES(MATCH)
#undef MATCH
    return (Type){0};
}

static Type literal_type(Value v) {
    return (Type){1u << v.tag, -1, {T_ANY, T_ANY}, T_ANY};
}

static Type function_type(Value params) {
    if (params.tag != NIL && params.tag != PAIR)
        compile_error("lambda expects a parameter list", NULL);
    Type type = TYPE(FN);
    type.arity = length(params);
    return type;
}

static Type join(Type a, Type b) {
    if (a.mask == b.mask && a.arity == b.arity && a.args[0] == b.args[0] &&
        a.args[1] == b.args[1] && a.result == b.result) return a;
    Type type = unknown;
    type.mask = a.mask | b.mask;
    return type;
}

static Expr start(Type type) {
    if (next_expr == INT_MAX) compile_error("too many expressions", NULL);
    Expr e = {next_expr++, type};
    printf("static Value e%d(Env *env) { (void)env;\n", e.id);
    return e;
}

static Expr finish(Expr e) {
    puts("}");
    return e;
}

static void literal(Value v) {
    switch (v.tag) {
    case NIL: fputs("nil()", stdout); break;
    case INT:
        fputs("integer(", stdout);
        c_integer(v.as.integer);
        putchar(')');
        break;
    case FLT:
        printf("floating(float_from_bits(UINT64_C(%" PRIu64 ")))", float_bits(v.as.floating));
        break;
    case SYM:
        fputs("symbol(", stdout);
        c_string(v.as.symbol);
        putchar(')');
        break;
    default: fail("invalid atomic literal");
    }
}

static Expr quoted(Value v) {
    if (v.tag == PAIR) {
        Expr head = quoted(first(v)), tail = quoted(rest(v));
        Expr e = start(TYPE(PAIR));
        printf("return cons(e%d(env), e%d(env));\n", head.id, tail.id);
        return finish(e);
    }
    Expr e = start(literal_type(v));
    if (v.tag == STR) {
        fputs("return string(static_string_bytes(", stdout);
        c_string_bytes(string_text(v.as.string), string_length(v.as.string));
        printf(", %zu));\n", string_length(v.as.string));
        return finish(e);
    }
    fputs("return ", stdout);
    literal(v);
    puts(";");
    return finish(e);
}

static Expr compile(Value v, Binding *locals);

static Expr compile_progn(Value forms, Binding *locals);

static Expr global_reference(Binding *binding) {
    Expr e = start(binding->type);
    printf("return global(g%d);\n", binding->id);
    return finish(e);
}

static Expr compile_symbol(const char *name, Binding *locals) {
    Binding *b = find(locals, name);
    if (b) {
        Expr e = start(b->type);
        printf("return lookup(env, %d);\n", b->id);
        return finish(e);
    }
    b = find(globals, name);
    if (!b) compile_error("unbound symbol", name);
    return global_reference(b);
}

static Expr function_reference(const char *name) {
    Binding *b = find(functions, name);
    if (b) return global_reference(b);
    Type type = primitive_type(name);
    if (!type.mask) compile_error("undefined function", name);
    Expr e = start(type);
    /* A seed expression always refers to the same primitive. The generated
       program runs on one thread, so it can resolve each site just once. */
    fputs("static struct Function *primitive;\n"
          "if (!primitive) primitive = builtin(", stdout);
    c_string(name);
    puts(").as.function;\n"
         "return (Value){.tag = FN, .as.function = primitive};");
    return finish(e);
}

/* The seed keeps captured environments alive until the build ends.
   Bindings in scopes that cannot create a closure can use the C frame. */
static int can_capture_environment(Value form) {
    while (form.tag == PAIR) {
        Value head = first(form);
        if (named(head, "lambda") || can_capture_environment(head)) return 1;
        form = rest(form);
    }
    return 0;
}

static Expr compile_fn(Value args, Binding *locals) {
    if (args.tag != PAIR) compile_error("lambda expects a parameter list", NULL);
    Value params = first(args);
    Type type = function_type(params);
    Binding *scope = locals;
    for (Value p = params; p.tag == PAIR; p = rest(p)) {
        const char *name = identifier(first(p));
        for (Binding *b = scope; b != locals; b = b->next)
            if (strcmp(b->name, name) == 0) compile_error("duplicate parameter", name);
        scope = add(scope, name, unknown);
    }
    Value body_forms = rest(args);
    while (body_forms.tag == PAIR && first(body_forms).tag == PAIR &&
           named(first(first(body_forms)), "declare"))
        body_forms = rest(body_forms);
    Expr body = compile_progn(body_forms, scope);
    type.result = body.type.mask;
    printf("static Value body%d(Env *env, const Value *args) { (void)args;\n", body.id);
    int heap_bindings = can_capture_environment(body_forms);
    int index = type.arity;
    for (Binding *b = scope; b != locals; b = b->next) {
        --index;
        if (heap_bindings)
            printf("env = bind_value(env, %d, args[%d]);\n", b->id, index);
        else
            printf("Env local%d = {.id = %d, .value = args[%d], .outer = env}; env = &local%d;\n",
                   b->id, b->id, index, b->id);
    }
    printf("return e%d(env);\n}\n", body.id);
    Expr e = start(type);
    printf("return closure(%d, body%d, env);\n", type.arity, body.id);
    free_bindings(scope, locals);
    return finish(e);
}

static int is_assigned(const char *name) {
    for (Value p = assigned; p.tag == PAIR; p = rest(p))
        if (named(first(p), name)) return 1;
    return 0;
}

static Expr compile_let(Value args, Binding *locals) {
    if (args.tag != PAIR) compile_error("let* expects a binding list", NULL);
    Value bindings = first(args);
    if (bindings.tag != NIL && bindings.tag != PAIR)
        compile_error("let* expects a binding list", NULL);
    int n = length(bindings);
    int heap_bindings = can_capture_environment(args);
    typedef struct { int id; Expr initializer; } Init;
    Init *inits = n ? bootstrap_record((size_t)n * sizeof(*inits)) : NULL;
    Binding *scope = locals;
    for (int i = 0; i < n; ++i, bindings = rest(bindings)) {
        Value pair = first(bindings);
        Value name_value = pair, init = nil();
        if (pair.tag == PAIR) {
            if (length(pair) > 2) compile_error("invalid let* binding", NULL);
            name_value = first(pair);
            if (rest(pair).tag == PAIR) init = first(rest(pair));
        }
        const char *name = identifier(name_value);
        Expr initializer = compile(init, scope);
        scope = add(scope, name, is_assigned(name) ? unknown : initializer.type);
        inits[i] = (Init){scope->id, initializer};
    }
    Expr body = compile_progn(rest(args), scope);
    Expr e = start(body.type);
    for (int i = 0; i < n; ++i) {
        int id = inits[i].id, initializer = inits[i].initializer.id;
        if (heap_bindings)
            printf("env = bind_value(env, %d, e%d(env));\n", id, initializer);
        else
            printf("Env local%d = {.id = %d, .value = e%d(env), .outer = env}; env = &local%d;\n",
                   id, id, initializer, id);
    }
    printf("return e%d(env);\n", body.id);
    free_managed(inits);
    free_bindings(scope, locals);
    return finish(e);
}

static Expr compile_list(Value args, Binding *locals) {
    int n = length(args);
    Expr *items = n ? bootstrap_record((size_t)n * sizeof(*items)) : NULL;
    for (int i = 0; i < n; ++i, args = rest(args))
        items[i] = compile(first(args), locals);
    Expr result = start(TYPE(LIST));
    for (int i = 0; i < n; ++i)
        printf("Value item%d = e%d(env);\n", i, items[i].id);
    puts("Value list = nil();");
    for (int i = n; i-- > 0;)
        printf("list = cons(item%d, list);\n", i);
    puts("return list;");
    free_managed(items);
    return finish(result);
}

static Expr compile_call(Expr fn, Value args, Binding *locals, const char *name) {
    if (!(fn.type.mask & T_FN)) compile_error("application expects a function", NULL);
    int n = length(args);
    if (fn.type.arity >= 0 && fn.type.arity != n)
        compile_error("wrong number of arguments", NULL);
    Expr *argv = n ? bootstrap_record((size_t)n * sizeof(*argv)) : NULL;
    for (int i = 0; i < n; ++i, args = rest(args)) {
        argv[i] = compile(first(args), locals);
        if (i < 2 && !(argv[i].type.mask & fn.type.args[i]))
            compile_error("argument type mismatch", name);
    }
    Type result = unknown;
    result.mask = fn.type.result;
    if (name && n == 2 && !find(functions, name)) {
        if (strcmp(name, "/") == 0 && argv[0].type.mask == T_INT && argv[1].type.mask == T_INT)
            compile_error("/ needs a float operand. Use truncate or float", NULL);
        if (result.mask == T_NUM) {
            if (argv[0].type.mask == T_FLT || argv[1].type.mask == T_FLT)
                result.mask = T_FLT;
            else if (argv[0].type.mask == T_INT && argv[1].type.mask == T_INT)
                result.mask = T_INT;
        }
    }
    Expr e = start(result);
    printf("Value fn = e%d(env);\n", fn.id);
    if (n) {
        printf("Value args[%d];\n", n);
        for (int i = 0; i < n; ++i) printf("args[%d] = e%d(env);\n", i, argv[i].id);
    }
    printf("return apply(fn, %d, %s);\n", n, n ? "args" : "NULL");
    free_managed(argv);
    return finish(e);
}

static Expr compile_progn(Value forms, Binding *locals) {
    if (forms.tag == NIL) return quoted(nil());
    int n = length(forms);
    Expr *items = bootstrap_record((size_t)n * sizeof(*items));
    for (int i = 0; i < n; ++i, forms = rest(forms))
        items[i] = compile(first(forms), locals);
    if (n == 1) {
        Expr result = items[0];
        free_managed(items);
        return result;
    }
    Expr e = start(items[n - 1].type);
    for (int i = 0; i < n - 1; ++i) printf("(void)e%d(env);\n", items[i].id);
    printf("return e%d(env);\n", items[n - 1].id);
    free_managed(items);
    return finish(e);
}

static Expr compile_cond(Value clauses, Binding *locals) {
    if (clauses.tag == NIL) return quoted(nil());
    Value clause = first(clauses);
    if (clause.tag != PAIR) compile_error("cond expects nonempty clauses", NULL);
    Expr test = compile(first(clause), locals);
    int has_body = rest(clause).tag == PAIR;
    Expr yes = has_body ? compile_progn(rest(clause), locals) : test;
    Expr no = compile_cond(rest(clauses), locals);
    Expr e = start(join(yes.type, no.type));
    printf("Value test = e%d(env);\n", test.id);
    if (has_body) printf("if (truth(test)) return e%d(env);\n", yes.id);
    else puts("if (truth(test)) return test;");
    printf("return e%d(env);\n", no.id);
    return finish(e);
}

static Expr compile_assignment(Value args, Binding *locals) {
    if (args.tag == NIL) return quoted(nil());
    int n = length(args);
    if (n % 2) compile_error("assignment expects name/value pairs", NULL);
    typedef struct { Binding *binding; int local; Expr value; } Assignment;
    Assignment *items = bootstrap_record((size_t)(n / 2) * sizeof(*items));
    for (int i = 0; i < n / 2; ++i, args = rest(rest(args))) {
        const char *name = identifier(first(args));
        Binding *local = find(locals, name);
        Binding *target = local ? local : find(globals, name);
        if (!target) compile_error("unbound assignment target", name);
        items[i] = (Assignment){target, local != NULL, compile(first(rest(args)), locals)};
    }
    Expr e = start(items[n / 2 - 1].value.type);
    for (int i = 0; i < n / 2; ++i) {
        Assignment item = items[i];
        if (i == n / 2 - 1) fputs("return ", stdout);
        if (item.local) printf("*slot(env, %d)", item.binding->id);
        else printf("g%d", item.binding->id);
        printf(" = e%d(env);\n", item.value.id);
    }
    free_managed(items);
    return finish(e);
}

enum Definition { EXPRESSION, DEFUN, DEFVAR, DEFPARAMETER };

static enum Definition definition(Value v) {
    if (v.tag != PAIR) return EXPRESSION;
    Value op = first(v);
    if (named(op, "defun")) return DEFUN;
    if (named(op, "defvar")) return DEFVAR;
    if (named(op, "defparameter")) return DEFPARAMETER;
    return EXPRESSION;
}

static Expr compile(Value v, Binding *locals) {
    if (v.tag == SYM) return named(v, "t") ? quoted(v) : compile_symbol(v.as.symbol, locals);
    if (v.tag != PAIR) return quoted(v);
    Value op = first(v), args = rest(v);
    if (definition(v)) compile_error("definition is only allowed at top level", NULL);
    if (named(op, "quote")) {
        count(args, 1, "quote");
        return quoted(first(args));
    }
    /* The seed builds the Norn compiler. Native generations enforce transfers. */
    if (named(op, "borrow") || named(op, "move")) {
        count(args, 1, op.as.symbol);
        return compile(first(args), locals);
    }
    if (named(op, "lambda")) return compile_fn(args, locals);
    if (named(op, "let*")) return compile_let(args, locals);
    if (named(op, "progn")) return compile_progn(args, locals);
    if (named(op, "cond")) return compile_cond(args, locals);
    if (named(op, "setq") || named(op, "setf")) return compile_assignment(args, locals);
    if (named(op, "function")) {
        count(args, 1, "function");
        Value target = first(args);
        if (target.tag == SYM) return function_reference(target.as.symbol);
        if (target.tag == PAIR && named(first(target), "lambda"))
            return compile_fn(rest(target), locals);
        compile_error("function expects a name or lambda", NULL);
    }
    if (named(op, "funcall")) {
        if (args.tag != PAIR) compile_error("funcall expects a function", NULL);
        Expr fn = compile(first(args), locals);
        return compile_call(fn, rest(args), locals, NULL);
    }
    if (named(op, "if")) {
        int n = length(args);
        if (n != 2 && n != 3) compile_error("wrong number of operands", "if");
        Expr condition = compile(first(args), locals);
        Expr yes = compile(first(rest(args)), locals);
        Value otherwise = rest(rest(args));
        Expr no = compile(n == 3 ? first(otherwise) : nil(), locals);
        Expr e = start(join(yes.type, no.type));
        printf("return truth(e%d(env)) ? e%d(env) : e%d(env);\n", condition.id, yes.id, no.id);
        return finish(e);
    }
    if (named(op, "list") && !find(functions, "list")) return compile_list(args, locals);
    if (op.tag == SYM) return compile_call(function_reference(op.as.symbol), args, locals, op.as.symbol);
    if (op.tag == PAIR && named(first(op), "lambda"))
        return compile_call(compile_fn(rest(op), locals), args, locals, NULL);
    compile_error("operator must be a function name or lambda", NULL);
}

/* A name assigned anywhere may change type. Treat matching lexical bindings
   conservatively, including bindings with the same name in different scopes. */
static void collect_assignments(Value v) {
    if (v.tag != PAIR || named(first(v), "quote")) return;
    Value op = first(v), args = rest(v);
    if (named(op, "setq") || named(op, "setf")) {
        while (args.tag == PAIR && rest(args).tag == PAIR) {
            Value name = first(args);
            if (name.tag == SYM && !is_assigned(name.as.symbol))
                assigned = cons(name, assigned);
            collect_assignments(first(rest(args)));
            args = rest(rest(args));
        }
        return;
    }
    for (; v.tag == PAIR; v = rest(v)) collect_assignments(first(v));
}

static Binding *register_definition(Value form, enum Definition kind) {
    Value args = rest(form);
    int n = length(args);
    if (n < (kind == DEFVAR ? 1 : 2) || (kind != DEFUN && n > 2))
        compile_error("wrong number of definition operands", NULL);
    const char *name = identifier(first(args));
    Binding **scope = kind == DEFUN ? &functions : &globals;
    Binding *previous = find(*scope, name);
    if (previous) {
        if (kind == DEFUN) compile_error("duplicate function definition", name);
        return previous;
    }
    Type type = kind == DEFUN ? function_type(first(rest(args))) : unknown;
    *scope = add(*scope, name, type);
    return *scope;
}

int main(int argc, char **argv) {
    if (argc > 2) fail("usage: nornc [source.norn]");
    FILE *input = argc == 2 && strcmp(argv[1], "-") != 0 ? fopen(argv[1], "rb") : stdin;
    if (!input) { perror(argv[1]); return 1; }
    initialize_source_path(input != stdin ? argv[1] : NULL);
    ValueBuilder builder;
    start_building_values(&builder);
    Reader reader = {.file = input, .ch = ' ', .line = 1};
    assigned = nil();
    Value source = nil();
    Value *remaining = &source;
    for (;;) {
        Value form = read_form(&reader, 0);
        if (form.tag == END) break;
        *remaining = cons(form, nil());
        remaining = &remaining->as.pair->rest;
    }
    if (input != stdin) fclose(input);

    Form *forms = NULL;
    Form **tail = &forms;
    for (Value program = expand_program(source); program.tag == PAIR; program = rest(program)) {
        Value v = first(program);
        line = form_line(v);
        if (v.tag == PAIR && named(first(v), "declaim")) continue;
        Form *form = bootstrap_record(sizeof(*form));
        *form = (Form){.value = v, .line = line};
        *tail = form;
        tail = &form->next;
        enum Definition kind = definition(v);
        if (kind) form->definition = register_definition(v, kind);
        collect_assignments(v);
    }
    puts("#define NORN_C_BOOTSTRAP\n#include \"native_runtime.c\"");
    for (Binding *b = globals; b; b = b->next) printf("static Value g%d;\n", b->id);
    for (Binding *b = functions; b; b = b->next) printf("static Value g%d;\n", b->id);
    for (Form *form = forms; form; form = form->next) {
        line = form->line;
        Value v = form->value;
        enum Definition kind = definition(v);
        if (kind == DEFUN) {
            form->code = compile_fn(rest(rest(v)), NULL);
            form->definition->type = form->code.type;
        } else if (kind == EXPRESSION) {
            form->code = compile(v, NULL);
        } else {
            Value init = rest(rest(v));
            if (init.tag == PAIR) form->code = compile(first(init), NULL);
            else form->code.id = -1;
        }
    }
    puts("int main(void) {\ninitialize_source_path(NULL);\nValueBuilder builder;\nstart_building_values(&builder);");
    for (Form *form = forms; form; form = form->next) {
        if (form->code.id < 0) {
            /* Refer to the slot even when a declaration has no initializer. */
            printf("(void)g%d;\n", form->definition->id);
            continue;
        }
        if (definition(form->value) == DEFVAR)
            printf("if (g%d.tag == UNSET) ", form->definition->id);
        if (form->definition) printf("g%d = ", form->definition->id);
        else fputs("(void)", stdout);
        printf("e%d(NULL);\n", form->code.id);
    }
    puts("if (fflush(stdout) == EOF) fail(\"output write failed\");"
         "\nfinish_building_values(&builder);\nrelease_managed_storage();\nreturn 0;\n}");
    if (fflush(stdout) == EOF) fail("output write failed");
    while (forms) {
        Form *form = forms;
        forms = form->next;
        free_managed(form);
    }
    free_bindings(globals, NULL);
    free_bindings(functions, NULL);
    finish_building_values(&builder);
    release_managed_storage();
    return 0;
}
