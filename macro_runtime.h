#ifndef NORN_MACRO_RUNTIME_H
#define NORN_MACRO_RUNTIME_H

#include "norn_core_macros.h"

typedef struct EvalBinding EvalBinding;
typedef struct EvalDefinition EvalDefinition;
typedef struct MacroContext MacroContext;
typedef struct EvalFlags {
    size_t references;
    int captured, assigned;
} EvalFlags;

struct EvalBinding {
    const char *name;
    Value value;
    EvalBinding *next;
    EvalBinding *temporary_next;
    EvalFlags *flags;
};
struct EvalDefinition {
    const char *name;
    Value form, value;
    int loading;
    EvalDefinition *next;
};
struct MacroContext {
    EvalDefinition *macros, *functions, *variables;
    EvalDefinition *library_functions;
    EvalBinding *enclosing_env;
    size_t expansions, depth;
    unsigned long serial;
#ifdef NORN_COMPILER_DRIVER
    Value lexical;
#endif
    int compiling;
    int expanding_library;
    int iteration_depth, restart_iteration;
};
struct EvalFunction {
    Value params, body;
    EvalBinding *env;
    MacroContext *context;
};

static void *allocate_macro_data(size_t size);
static void free_macro_data(void *ptr);
static void retain_value(Value value);
static void release_value(Value value);
static Value native_macro_closure(Value args, EvalBinding *env, MacroContext *context);
static EvalBinding *native_macro_binding(EvalBinding *env, const char *name, Value value);

static inline void set_definition_value(EvalDefinition *definition, Value value) {
    retain_value(value);
    release_value(definition->value);
    definition->value = value;
}

static inline void destroy_macro_context(MacroContext *context) {
    if (!context) return;
    EvalDefinition *tables[] = {context->macros, context->functions, context->variables,
                                context->library_functions};
    for (size_t i = 0; i < sizeof(tables) / sizeof(*tables); ++i) {
        for (EvalDefinition *definition = tables[i]; definition;) {
            EvalDefinition *next = definition->next;
            release_value(definition->form);
            release_value(definition->value);
            free_macro_data(definition);
            definition = next;
        }
    }
    free_macro_data(context);
}

static MacroContext *active_macros, *installed_macros;
static unsigned long runtime_gensyms;

static inline int word(Value v, const char *name) {
    return v.tag == SYM && strcmp(v.as.symbol, name) == 0;
}
static inline size_t form_line(Value v) {
    return v.source_line;
}
static inline Value at_line(Value v, size_t line) {
    if (!v.source_line) v.source_line = line;
    return v;
}
static inline _Noreturn void macro_fail(Value form, const char *message, const char *hint) {
    SourceLocation location = source_location(form_line(form));
    fprintf(stderr, "%s:%zu: %s\nhelp: %s\n", location.path,
            location.line, message, hint);
    describe_module_macro_expansion();
    NORN_EXIT(1);
}
static inline const char *eval_name(Value name) {
    if (name.tag != SYM || word(name, "t"))
        macro_fail(name, "expected a binding name", "use a variable name other than t or nil");
    return name.as.symbol;
}
static inline Value list2(Value a, Value b) { return cons(a, cons(b, nil())); }
static inline Value list3(Value a, Value b, Value c) { return cons(a, list2(b, c)); }
static inline Value only_operand(Value form) {
    Value args = rest(form);
    if (args.tag != PAIR || rest(args).tag != NIL)
        macro_fail(form, "expected exactly one operand", "supply one expression");
    return first(args);
}
static inline Value reverse_list(Value items) {
    Value result = nil();
    for (; items.tag == PAIR; items = rest(items)) result = cons(first(items), result);
    return result;
}
static inline Value concatenate(Value prefix, Value tail) {
    if ((prefix.tag != NIL && prefix.tag != PAIR) || (tail.tag != NIL && tail.tag != PAIR))
        macro_fail(nil(), "append expects proper lists", "splice a list or nil");
    Value result = nil();
    Value *next = &result;
    for (; prefix.tag == PAIR; prefix = rest(prefix)) {
        *next = cons(first(prefix), nil());
        next = &next->as.pair->rest;
    }
    *next = tail;
    return result;
}
static inline Value prim_append(const Value *a) { return concatenate(a[0], a[1]); }
static inline Value prim_syntax_append(const Value *a) { return concatenate(a[0], a[1]); }

static inline Value quotation(Value value) { return list2(symbol("quote"), value); }
static Value quasiquote(Value value, unsigned depth);
static inline Value qq_pair(Value head, Value tail) { return list3(symbol("cons"), head, tail); }
static inline int starts(Value v, const char *head) {
    return v.tag == PAIR && word(first(v), head);
}
static Value quasiquote(Value value, unsigned depth) {
    if (value.tag != PAIR) return quotation(value);
    if (starts(value, "unquote") || starts(value, "unquote-splicing")) {
        Value arg = only_operand(value);
        if (depth == 1) {
            if (starts(value, "unquote")) return arg;
            macro_fail(value, "unquote-splicing is outside a list element",
                       "use ,@ inside a backquoted list");
        }
        return qq_pair(quotation(first(value)),
                       qq_pair(quasiquote(arg, depth - 1), quotation(nil())));
    }
    if (starts(value, "quasiquote"))
        return qq_pair(quotation(first(value)),
                       qq_pair(quasiquote(only_operand(value), depth + 1), quotation(nil())));

    /* Walk the spine separately: a cdr beginning with the symbol unquote
       is ordinary data, not an unquote expression. */
    Value elements = reverse_list(value);
    Value result = quotation(nil());
    for (; elements.tag == PAIR; elements = rest(elements)) {
        Value element = first(elements);
        if (depth == 1 && starts(element, "unquote-splicing"))
            result = list3(symbol("append"), only_operand(element), result);
        else result = qq_pair(quasiquote(element, depth), result);
    }
    return result;
}

static inline EvalDefinition *find_definition(EvalDefinition *table, const char *name) {
    for (; table; table = table->next)
        if (strcmp(table->name, name) == 0) return table;
    return NULL;
}
static inline EvalDefinition *define_eval(EvalDefinition **table, Value form) {
    if (rest(form).tag != PAIR)
        macro_fail(form, "missing definition name", "supply a name after the defining operator");
    const char *name = eval_name(first(rest(form)));
    EvalDefinition *definition = find_definition(*table, name);
    if (!definition) {
        definition = allocate_macro_data(sizeof(*definition));
        *definition = (EvalDefinition){.name = name, .next = *table};
        *table = definition;
    }
    retain_value(form);
    release_value(definition->form);
    definition->form = form;
    set_definition_value(definition, (Value){.tag = UNSET});
    return definition;
}
static inline Value eval_closure(Value args, EvalBinding *env, MacroContext *context) {
    if (args.tag != PAIR || (first(args).tag != NIL && first(args).tag != PAIR))
        macro_fail(args, "expected a parameter list", "use a list of parameter names");
    return native_macro_closure(args, env, context);
}
static inline void register_macro(MacroContext *context, Value form) {
    EvalDefinition *definition = define_eval(&context->macros, form);
    set_definition_value(definition, eval_closure(rest(rest(form)), NULL, context));
}
static inline void index_eval_functions(MacroContext *context, Value forms) {
    for (; forms.tag == PAIR; forms = rest(forms)) {
        Value form = first(forms);
        if (starts(form, "progn")) {
            index_eval_functions(context, rest(form));
            continue;
        }
        if (form.tag != PAIR || rest(form).tag != PAIR ||
            first(rest(form)).tag != SYM || word(first(rest(form)), "t")) continue;
        if (starts(form, "defun")) define_eval(&context->functions, form);
        else if (starts(form, "defvar") || starts(form, "defparameter"))
            define_eval(&context->variables, form);
    }
}
static inline MacroContext *macro_context(int compiling) {
    MacroContext *context = allocate_macro_data(sizeof(*context));
    *context = (MacroContext){.compiling = compiling};
    FILE *file = fmemopen(norn_core_macros, sizeof(norn_core_macros) - 1, "r");
    if (!file) fail("cannot read built-in macro source");
    Reader reader = {.file = file, .ch = ' ', .line = 1};
    for (;;) {
        Value form = read_form(&reader, 0);
        if (form.tag == END) break;
        if (starts(form, "defmacro")) register_macro(context, form);
        else if (starts(form, "defun")) define_eval(&context->functions, form);
    }
    fclose(file);
    return context;
}
static inline EvalBinding *bind_eval(EvalBinding *env, Value name, Value value) {
    return native_macro_binding(env, eval_name(name), value);
}
static Value eval_form(Value form, EvalBinding *env, MacroContext *context);
static Value macroexpand_in(Value form, MacroContext *context);

static inline Value eval_sequence(Value forms, EvalBinding *env, MacroContext *context) {
    Value result = nil();
    for (; forms.tag == PAIR; forms = rest(forms)) result = eval_form(first(forms), env, context);
    return result;
}
static inline EvalBinding *bind_macro_args(EvalBinding *env, Value params, Value args) {
    while (params.tag == PAIR) {
        Value name = first(params);
        params = rest(params);
        if (word(name, "&rest") || word(name, "&body")) {
            if (params.tag != PAIR || rest(params).tag != NIL)
                macro_fail(params, "expected one rest parameter", "put a name after &rest or &body");
            return bind_eval(env, first(params), args);
        }
        if (args.tag != PAIR)
            macro_fail(nil(), "too few arguments during macro evaluation", "check the parameter list");
        Value arg = first(args);
        if (name.tag == PAIR || name.tag == NIL) {
            if (arg.tag != PAIR && arg.tag != NIL)
                macro_fail(arg, "expected a list to destructure", "supply a list with the requested shape");
            env = bind_macro_args(env, name, arg);
        } else env = bind_eval(env, name, arg);
        args = rest(args);
    }
    if (args.tag != NIL)
        macro_fail(nil(), "too many arguments during macro evaluation", "check the parameter list");
    return env;
}
static inline Value invoke_eval(struct EvalFunction *function, Value args) {
    EvalBinding *env = bind_macro_args(function->env, function->params, args);
    MacroContext *context = function->context;
    EvalBinding *previous = context->enclosing_env;
    context->enclosing_env = function->env;
    Value result = eval_sequence(function->body, env, context);
    context->enclosing_env = previous;
    return result;
}
static inline Value eval_apply(Value function, Value args) {
    if (function.tag != FN)
        macro_fail(nil(), "expected a function during macro evaluation", "use a function or a lambda");
    if (function.as.function->interpreted) return invoke_eval(function.as.function->interpreted, args);
    Value argv[2] = {0};
    size_t count = 0;
    for (; args.tag == PAIR; args = rest(args)) {
        if (count == 2)
            macro_fail(nil(), "too many arguments during macro evaluation", "check the primitive's arity");
        argv[count++] = first(args);
    }
    if (count != function.as.function->arity)
        macro_fail(nil(), "wrong number of arguments during macro evaluation", "check the primitive's arity");
    return apply(function, count, argv);
}
#ifndef NORN_ARCHIVED_MACROS
static EvalDefinition *eval_library_function(Value name, MacroContext *context);
#endif
#ifdef NORN_COMPILER_DRIVER
static Value resolve_module_function(Value form, Value name);
static Value resolve_module_variable(Value name, Value lexical);
static int resolving_module_names(void);
static Value resolve_module_type(Value type);
static Value resolve_module_match(Value form);
static Value resolve_module_annotations(Value form);
static void check_module_expanded_form(Value form);

static Value resolve_module_call(Value form) {
    if (form.tag != PAIR) return form;
    Value op = first(form);
    Value resolved = resolve_module_function(form, op);
    return op.tag != SYM || resolved.as.symbol == op.as.symbol
        ? form : at_line(cons(resolved, rest(form)), form_line(form));
}
#endif

static inline Value eval_function(Value name, EvalBinding *env, MacroContext *context) {
#ifdef NORN_COMPILER_DRIVER
    name = resolve_module_function(name, name);
#endif
    if (starts(name, "lambda")) return eval_closure(rest(name), env, context);
    if (name.tag != SYM)
        macro_fail(name, "invalid macro helper function", "use a function name or a lambda");
    EvalDefinition *definition = find_definition(context->functions, name.as.symbol);
    if (!definition) {
        Value primitive = lookup_builtin(name.as.symbol);
        if (primitive.tag != UNSET) return primitive;
#ifndef NORN_ARCHIVED_MACROS
        definition = eval_library_function(name, context);
#endif
        if (!definition)
            macro_fail(name, "undefined macro helper function", "define the helper before expanding the macro");
    }
    if (definition->value.tag == UNSET)
        set_definition_value(definition, eval_closure(rest(rest(definition->form)), NULL, context));
    return definition->value;
}
static inline Value *eval_variable(Value name, EvalBinding *env, MacroContext *context,
                                   int reading, EvalDefinition **global) {
    const char *text = eval_name(name);
    int captured = 0;
    for (; env; env = env->next) {
        if (env == context->enclosing_env) captured = 1;
        if (strcmp(text, env->name) != 0) continue;
        env->flags->captured |= captured;
        env->flags->assigned |= !reading;
        int invalid = env->flags->captured && env->flags->assigned;
        if (invalid) {
            SourceLocation location = source_location(form_line(name));
            fprintf(stderr, "%s:%zu: captured mutable macro binding %s has type sexp\n",
                    location.path, location.line, text);
            fputs("help: pass the changing value explicitly\n", stderr);
            NORN_EXIT(1);
        }
        return &env->value;
    }
#ifdef NORN_COMPILER_DRIVER
    text = eval_name(resolve_module_variable(name, nil()));
#endif
    EvalDefinition *definition = find_definition(context->variables, text);
    if (!definition)
        macro_fail(name, "unbound variable in macro evaluation", "bind the variable or quote the symbol");
    if (reading && definition->value.tag == UNSET) {
        if (definition->loading)
            macro_fail(name, "cycle in macro initializer", "remove the recursive global reference");
        if (rest(rest(definition->form)).tag != PAIR)
            macro_fail(name, "uninitialized macro variable", "give the variable an initializer");
        definition->loading = 1;
        set_definition_value(definition, eval_form(first(rest(rest(definition->form))), NULL, context));
        definition->loading = 0;
    }
    if (global) *global = definition;
    return &definition->value;
}
static inline Value eval_args(Value args, EvalBinding *env, MacroContext *context) {
    Value result = nil();
    Value *tail = &result;
    for (; args.tag == PAIR; args = rest(args)) {
        *tail = cons(eval_form(first(args), env, context), nil());
        tail = &tail->as.pair->rest;
    }
    return result;
}
static inline Value prim_gensym(const Value *a);

/* Lower only non-binary calls. Bind every argument before any arithmetic or
   comparison so side effects occur once, in source order. */
static Value expand_numeric_call(Value form, MacroContext *context) {
    Value op = first(form), args = rest(form);
    if (op.tag != SYM) return form;
    if (args.tag == PAIR && rest(args).tag == PAIR && rest(rest(args)).tag == NIL) {
        const char *bounded = word(op, "truncate") ? "%truncate-div" : word(op, "floor") ? "%floor-div" :
                              word(op, "ceiling") ? "%ceiling-div" : word(op, "round") ? "%round-div" :
                              word(op, "atan") ? "%atan2" : NULL;
#ifndef NORN_ARCHIVED_MACROS
        if (bounded && !find_definition(context->functions, op.as.symbol))
            return cons(symbol(bounded), args);
#else
        (void)bounded;
#endif
        return form;
    }
    int arithmetic = word(op, "+") || word(op, "-") || word(op, "*");
    int distinct = word(op, "/=");
    if (!arithmetic && !distinct && !word(op, "=") && !word(op, "<") &&
        !word(op, ">") && !word(op, "<=") && !word(op, ">="))
        return form;
    if (find_definition(context->functions, op.as.symbol)) return form;

    if (args.tag == NIL) {
        if (word(op, "+")) return integer(0);
        if (word(op, "*")) return integer(1);
        macro_fail(form, "numeric operator needs at least one argument", "supply an operand");
    }

    Value bindings = nil(), names = nil();
    Value *binding_tail = &bindings, *name_tail = &names;
    for (; args.tag == PAIR; args = rest(args)) {
        Value name = prim_gensym(NULL);
        *binding_tail = cons(list2(name, first(args)), nil());
        binding_tail = &binding_tail->as.pair->rest;
        *name_tail = cons(name, nil());
        name_tail = &name_tail->as.pair->rest;
    }

    if (arithmetic && rest(names).tag == NIL) {
        Value operand = first(names);
        Value unary = symbol(word(op, "-") ? "%negate" : "%unary-plus");
        if (word(op, "*")) return list3(symbol("let*"), bindings, list3(op, integer(1), operand));
        return list3(symbol("let*"), bindings, list2(unary, operand));
    }

    Value promoted = nil();
    Value *promoted_tail = &promoted;
    for (Value cursor = names; cursor.tag == PAIR; cursor = rest(cursor)) {
        Value name = first(cursor), converted = prim_gensym(NULL);
        *binding_tail = cons(list2(converted, list3(symbol("%number-peer"), name, quotation(names))), nil());
        binding_tail = &binding_tail->as.pair->rest;
        *promoted_tail = cons(converted, nil());
        promoted_tail = &promoted_tail->as.pair->rest;
    }
    names = promoted;

    if (arithmetic) {
        Value accumulator = first(names);
        Value remaining = rest(names);
        for (; remaining.tag == PAIR; remaining = rest(remaining)) {
            Value next = prim_gensym(NULL);
            *binding_tail = cons(list2(next, list3(op, accumulator, first(remaining))), nil());
            binding_tail = &binding_tail->as.pair->rest;
            accumulator = next;
        }
        return list3(symbol("let*"), bindings, accumulator);
    }

    /* Validate all operands even if an earlier comparison is false. */
    for (Value cursor = names; cursor.tag == PAIR; cursor = rest(cursor)) {
        Value checked = prim_gensym(NULL);
        *binding_tail = cons(list2(checked, list3(symbol("+"), integer(0), first(cursor))), nil());
        binding_tail = &binding_tail->as.pair->rest;
        cursor.as.pair->first = checked;
    }
    Value result = prim_gensym(NULL);
    *binding_tail = cons(list2(result, symbol("t")), nil());
    Value body = nil();
    Value *body_tail = &body;
    for (; rest(names).tag == PAIR; names = rest(names)) {
        for (Value right = rest(names); right.tag == PAIR; right = rest(right)) {
            Value compare = list3(op, first(names), first(right));
            Value assign = list3(symbol("setq"), result, compare);
            *body_tail = cons(list3(symbol("if"), result, assign), nil());
            body_tail = &body_tail->as.pair->rest;
            if (!distinct) break;
        }
    }
    *body_tail = cons(result, nil());
    return cons(symbol("let*"), cons(bindings, body));
}
static Value eval_step(Value form, EvalBinding *env, MacroContext *context) {
    if (form.tag == SYM)
        return word(form, "t") ? form : *eval_variable(form, env, context, 1, NULL);
    if (form.tag != PAIR) return form;
    Value expanded = macroexpand_in(form, context);
    if (expanded.tag == PAIR) expanded = expand_numeric_call(expanded, context);
    if (expanded.tag != PAIR) return eval_form(expanded, env, context);
    Value op = first(expanded), args = rest(expanded);
    if (word(op, "%number-peer")) {
        Value value = eval_form(first(args), env, context);
        for (Value names = first(rest(first(rest(args)))); names.tag == PAIR; names = rest(names))
            if (eval_form(first(names), env, context).tag == FLT) return floating(numeric_float(value));
        return value;
    }
#ifndef NORN_ARCHIVED_MACROS
    if (word(op, "%list-many"))
        return eval_form(first(rest(rest(rest(args)))), env, context);
    if (word(op, "%parallel-empty")) return nil();
    if (word(op, "%parallel-store")) return eval_form(first(args), env, context);
    if (word(op, "%list-function") || word(op, "specialize"))
        return eval_function(first(args), env, context);
    if (word(op, "%list-view-as") || word(op, "%list-store-as") || word(op, "the"))
        return eval_form(first(rest(args)), env, context);
    if (word(op, "%list-if-same")) return eval_form(first(rest(rest(args))), env, context);
    if (word(op, "%list-call")) {
        op = first(args);
        args = rest(args);
    }
#endif
    if (word(op, "quote")) return only_operand(expanded);
    if (word(op, "declare")) return nil();
    if (word(op, "quasiquote")) return eval_form(quasiquote(only_operand(expanded), 1), env, context);
    if (word(op, "function")) return eval_function(only_operand(expanded), env, context);
    if (word(op, "lambda")) return eval_closure(args, env, context);
    if (word(op, "progn")) return eval_sequence(args, env, context);
    if (word(op, "%again")) {
        if (!context->iteration_depth)
            macro_fail(expanded, "local jump outside its function", "call the local function from its body");
        context->restart_iteration = 1;
        return nil();
    }
    if (word(op, "%iterate")) {
        Value body = only_operand(expanded);
        Value result;
        int outer_restart = context->restart_iteration;
        ++context->iteration_depth;
        do {
            context->restart_iteration = 0;
            result = eval_form(body, env, context);
        } while (context->restart_iteration);
        --context->iteration_depth;
        context->restart_iteration = outer_restart;
        return result;
    }
    if (word(op, "if")) {
        if (args.tag != PAIR || rest(args).tag != PAIR)
            macro_fail(expanded, "if expects a test and a branch", "supply both operands");
        Value test = eval_form(first(args), env, context);
        Value branches = rest(args);
        if (truth(test)) return eval_form(first(branches), env, context);
        return rest(branches).tag == PAIR ? eval_form(first(rest(branches)), env, context) : nil();
    }
    if (word(op, "let*")) {
        if (args.tag != PAIR) macro_fail(expanded, "missing bindings", "supply a let* binding list");
        Value bindings = first(args);
        if (bindings.tag != NIL && bindings.tag != PAIR)
            macro_fail(expanded, "invalid bindings", "supply a let* binding list");
        for (; bindings.tag == PAIR; bindings = rest(bindings)) {
            Value binding = first(bindings);
            Value name = binding, value = nil();
            if (binding.tag == PAIR) {
                name = first(binding);
                if (rest(binding).tag == PAIR) value = eval_form(first(rest(binding)), env, context);
            }
            env = bind_eval(env, name, value);
        }
        return eval_sequence(rest(args), env, context);
    }
    if (word(op, "setq") || word(op, "setf")) {
        Value result = nil();
        for (; args.tag == PAIR; args = rest(rest(args))) {
            if (rest(args).tag != PAIR)
                macro_fail(expanded, "missing assignment value", "supply a name and value");
            EvalDefinition *global = NULL;
            Value *target = eval_variable(first(args), env, context, 0, &global);
            result = eval_form(first(rest(args)), env, context);
            if (global) set_definition_value(global, result);
            else {
                retain_value(result);
                release_value(*target);
                *target = result;
            }
        }
        return result;
    }
    if (word(op, "borrow") || word(op, "move"))
        return eval_form(only_operand(expanded), env, context);
    if (word(op, "funcall")) {
        if (args.tag != PAIR)
            macro_fail(expanded, "funcall expects a function", "supply a function before the arguments");
        Value function = eval_form(first(args), env, context);
        return eval_apply(function, eval_args(rest(args), env, context));
    }
    Value function = eval_function(op, env, context);
    return eval_apply(function, eval_args(args, env, context));
}
static Value eval_form(Value form, EvalBinding *env, MacroContext *context) {
    if (++context->depth > 1024)
        macro_fail(form, "macro evaluation is too deep", "check for unintended recursive macro calls");
    Value result = eval_step(form, env, context);
    --context->depth;
    return result;
}

static Value macroexpand_in(Value form, MacroContext *context) {
    while (form.tag == PAIR && first(form).tag == SYM) {
#ifdef NORN_COMPILER_DRIVER
        form = resolve_module_match(resolve_module_call(form));
#endif
        EvalDefinition *macro = find_definition(context->macros, first(form).as.symbol);
        if (!macro) break;
        if (++context->expansions > 100000)
            macro_fail(form, "macro expansion limit exceeded", "check that each expansion makes progress");
        size_t location = form_line(form);
        size_t previous_line = source_line;
        if (location) source_line = location;
        MacroContext *previous_context = active_macros;
        int previous_evaluation = evaluating_macro;
        active_macros = context;
        evaluating_macro = 1;
#ifdef NORN_COMPILER_DRIVER
        MacroExpansionSite expansion = {location, form_line(macro->form), module_macro_expansion};
        if (expansion.definition >> 32) module_macro_expansion = &expansion;
#endif
        form = at_line(eval_apply(macro->value, rest(form)), location);
#ifdef NORN_COMPILER_DRIVER
        module_macro_expansion = expansion.previous;
#endif
        evaluating_macro = previous_evaluation;
        active_macros = previous_context;
        source_line = previous_line;
    }
    return form;
}
static int core_list_function(Value name) {
    static const char *const names[] = {
        "first", "second", "third", "rest", "nth", "nthcdr", "last", "reverse",
        "append", "mapcar", "mapc", "reduce", "find", "position", "member",
        "assoc", "remove", "remove-if", "remove-if-not", "remove-duplicates",
        "every", "some", "count-if", "sort"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
        if (word(name, names[i])) return 1;
    return 0;
}
#if !defined(NORN_SEED_READER) && !defined(NORN_ARCHIVED_MACROS)
static int core_numeric_function(Value name) {
    return word(name, "min") || word(name, "max") || word(name, "abs") ||
           word(name, "zerop") || word(name, "plusp") || word(name, "minusp") ||
           word(name, "1+") || word(name, "1-");
}
#endif

static Value expand_form(Value form, MacroContext *context, unsigned depth);
static inline Value expand_sequence(Value forms, MacroContext *context, unsigned depth) {
    Value result = nil();
    Value *next = &result;
    for (; forms.tag == PAIR; forms = rest(forms)) {
        *next = cons(expand_form(first(forms), context, depth), nil());
        next = &next->as.pair->rest;
    }
    return result;
}
static Value expand_function_body(Value parameters, Value body, MacroContext *context,
                                  unsigned depth) {
#ifdef NORN_COMPILER_DRIVER
    if (resolving_module_names()) {
        Value previous = context->lexical;
        for (; parameters.tag == PAIR; parameters = rest(parameters)) {
            Value name = first(parameters);
            if (name.tag == SYM && !word(name, "&rest"))
                context->lexical = cons(name, context->lexical);
        }
        Value expanded = expand_sequence(body, context, depth);
        context->lexical = previous;
        return expanded;
    }
#endif
    (void)parameters;
    return expand_sequence(body, context, depth);
}

static Value expand_form(Value form, MacroContext *context, unsigned depth) {
    if (depth > 1024)
        macro_fail(form, "expanded code is too deeply nested", "simplify the form produced by the macro");
    if (form.tag != PAIR) {
#ifdef NORN_COMPILER_DRIVER
        return resolve_module_variable(form, context->lexical);
#else
        return form;
#endif
    }
    if (!(context->expanding_library && core_list_function(first(form))))
        form = macroexpand_in(form, context);
    if (form.tag == PAIR) form = at_line(expand_numeric_call(form, context), form_line(form));
    if (form.tag != PAIR) {
#ifdef NORN_COMPILER_DRIVER
        return resolve_module_variable(form, context->lexical);
#else
        return form;
#endif
    }
    Value op = first(form), args = rest(form);
    size_t line = form_line(form);
#ifdef NORN_COMPILER_DRIVER
    if (word(op, "declare")) return resolve_module_annotations(form);
#endif
    if (word(op, "quote") || word(op, "declaim") || word(op, "declare")) return form;
#ifdef NORN_SEED_READER
    if (word(op, "%number-peer")) {
        Value result = first(args);
        for (Value names = first(rest(first(rest(args)))); names.tag == PAIR; names = rest(names))
            result = list3(symbol("%number-promote"), result, first(names));
        return at_line(result, line);
    }
#elif !defined(NORN_ARCHIVED_MACROS)
    if (!context->expanding_library && core_numeric_function(op) &&
        !find_definition(context->functions, op.as.symbol))
        return at_line(cons(symbol("%numeric-library-call"),
                       cons(op, expand_sequence(args, context, depth + 1))), line);
#endif
#ifdef NORN_COMPILER_DRIVER
    if (resolving_module_names() && args.tag == PAIR && rest(args).tag == PAIR &&
        (word(op, "%case-test") || word(op, "%case-field") || word(op, "%case-arity"))) {
        /* The case symbol is syntax, even when a variable has the same name. */
        Value subject = expand_form(first(args), context, depth + 1);
        return at_line(cons(op, cons(subject, rest(args))), line);
    }
#endif
    if (word(op, "%union-dispatch") && args.tag == PAIR) {
        /* An arm begins with a case name, not a function or macro call. */
        Value subject = expand_form(first(args), context, depth + 1);
        Value arms = nil();
        Value *tail = &arms;
        for (Value cursor = rest(args); cursor.tag == PAIR; cursor = rest(cursor)) {
            Value arm = first(cursor);
            if (arm.tag == PAIR && rest(arm).tag == PAIR) {
                arm = cons(first(arm), cons(first(rest(arm)),
                           expand_sequence(rest(rest(arm)), context, depth + 1)));
            }
            *tail = cons(arm, nil());
            tail = &tail->as.pair->rest;
        }
        return at_line(cons(op, cons(subject, arms)), line);
    }
#ifndef NORN_ARCHIVED_MACROS
    if (word(op, "%list-many")) {
        Value callback = rest(args);
        Value inputs = rest(callback);
        Value loop = first(rest(inputs));
#ifdef NORN_SEED_READER
        return expand_form(loop, context, depth + 1);
#else
        return at_line(cons(op, cons(first(args),
                       list3(expand_form(first(callback), context, depth + 1),
                             expand_sequence(first(inputs), context, depth + 1),
                             expand_form(loop, context, depth + 1)))), line);
#endif
    }
    if (word(op, "%list-call") || (!context->expanding_library && core_list_function(op) &&
                                  !find_definition(context->functions, op.as.symbol))) {
        Value name = word(op, "%list-call") ? first(args) : op;
        Value values = expand_sequence(word(op, "%list-call") ? rest(args) : args, context, depth + 1);
#ifdef NORN_SEED_READER
        return at_line(cons(name, values), line);
#else
        return at_line(cons(symbol("%list-call"), cons(name, values)), line);
#endif
    }
#ifdef NORN_SEED_READER
    if (word(op, "%parallel-empty")) return nil();
    if (word(op, "%parallel-store")) return expand_form(first(args), context, depth + 1);
    if (context->expanding_library) {
        if (word(op, "funcall") && starts(first(args), "specialize"))
            return at_line(cons(first(rest(first(args))),
                                expand_sequence(rest(args), context, depth + 1)), line);
        if (word(op, "%list-view-as") || word(op, "%list-store-as") || word(op, "the"))
            return expand_form(first(rest(args)), context, depth + 1);
        if (word(op, "%list-if-same"))
            return expand_form(first(rest(rest(args))), context, depth + 1);
    }
#endif
#endif
    if (word(op, "quasiquote"))
        return expand_form(at_line(quasiquote(only_operand(form), 1), line), context, depth + 1);
    if (word(op, "unquote") || word(op, "unquote-splicing"))
        macro_fail(form, "unquote outside quasiquote", "put the expression inside a backquoted template");
    if ((word(op, "sexp-to-function") || word(op, "the") || word(op, "checked-list") ||
         word(op, "checked-record")) && args.tag == PAIR) {
        Value type = first(args);
#ifdef NORN_COMPILER_DRIVER
        type = resolve_module_type(type);
#endif
        return at_line(cons(op, cons(type, expand_sequence(rest(args), context, depth + 1))), line);
    }
    if (word(op, "function")) {
        Value target = only_operand(form);
#ifdef NORN_COMPILER_DRIVER
        Value resolved = resolve_module_function(form, target);
        if (target.tag == SYM && target.as.symbol != resolved.as.symbol)
            return at_line(list2(op, resolved), line);
#endif
#if !defined(NORN_ARCHIVED_MACROS) && !defined(NORN_SEED_READER)
        if (!context->expanding_library && core_list_function(target) &&
            !find_definition(context->functions, target.as.symbol))
            return at_line(list2(symbol("%list-function"), target), line);
        if (!context->expanding_library && core_numeric_function(target) &&
            !find_definition(context->functions, target.as.symbol))
            return at_line(list2(symbol("%numeric-function"), target), line);
#endif
        if (!starts(target, "lambda")) return form;
        return at_line(list2(op, expand_form(target, context, depth + 1)), line);
    }
    if (word(op, "defun") && args.tag == PAIR) {
        Value params = rest(args);
        if (params.tag != PAIR) return form;
        return at_line(cons(op, cons(first(args), cons(first(params),
                         expand_function_body(first(params), rest(params), context, depth + 1)))), line);
    }
    if (word(op, "lambda") && args.tag == PAIR)
        return at_line(cons(op, cons(first(args),
                       expand_function_body(first(args), rest(args), context, depth + 1))), line);
    if ((word(op, "defvar") || word(op, "defparameter")) && args.tag == PAIR)
        return at_line(cons(op, cons(first(args), expand_sequence(rest(args), context, depth + 1))), line);
#ifdef NORN_COMPILER_DRIVER
    if (resolving_module_names() && word(op, "%handle") && args.tag == PAIR &&
        rest(args).tag == PAIR) {
        Value call = expand_form(first(args), context, depth + 1);
        Value handler = rest(args);
        Value name = first(handler);
        Value body = expand_function_body(cons(name, nil()), rest(handler), context, depth + 1);
        return at_line(cons(op, cons(call, cons(name, body))), line);
    }
#endif
    if (word(op, "let*") && args.tag == PAIR) {
        Value bindings = first(args);
        if (bindings.tag != NIL && bindings.tag != PAIR) return form;
        Value expanded = nil();
        Value *tail = &expanded;
#ifdef NORN_COMPILER_DRIVER
        Value previous = context->lexical;
#endif
        for (; bindings.tag == PAIR; bindings = rest(bindings)) {
            Value binding = first(bindings);
            if (binding.tag == PAIR)
                binding = at_line(cons(first(binding),
                               expand_sequence(rest(binding), context, depth + 1)), form_line(binding));
            *tail = cons(binding, nil());
            tail = &tail->as.pair->rest;
#ifdef NORN_COMPILER_DRIVER
            Value name = binding.tag == PAIR ? first(binding) : binding;
            if (resolving_module_names() && name.tag == SYM)
                context->lexical = cons(name, context->lexical);
#endif
        }
        Value body = expand_sequence(rest(args), context, depth + 1);
#ifdef NORN_COMPILER_DRIVER
        context->lexical = previous;
#endif
        return at_line(cons(op, cons(expanded, body)), line);
    }
    if (word(op, "setq") || word(op, "setf")) {
        Value expanded = nil();
        Value *tail = &expanded;
        for (size_t i = 0; args.tag == PAIR; args = rest(args), ++i) {
            Value item = first(args);
            int array_place = word(op, "setf") && starts(item, "aref");
            if (i % 2 || array_place) item = expand_form(item, context, depth + 1);
#ifdef NORN_COMPILER_DRIVER
            else item = resolve_module_variable(item, context->lexical);
#endif
            *tail = cons(item, nil());
            tail = &tail->as.pair->rest;
        }
        return at_line(cons(op, expanded), line);
    }
    if (op.tag == PAIR) op = expand_form(op, context, depth + 1);
    return at_line(cons(op, expand_sequence(args, context, depth + 1)), line);
}

static inline int mentions_macroexpand(Value form) {
    if (form.tag == SYM) return word(form, "macroexpand");
    if (starts(form, "quote")) return 0;
    for (; form.tag == PAIR; form = rest(form))
        if (mentions_macroexpand(first(form))) return 1;
    return 0;
}
/* Each library declaration introduces the function immediately after it.
   Select definitions after macro expansion so macro-generated calls count. */
#ifndef NORN_ARCHIVED_MACROS
static Value read_core_library(void) {
    FILE *file = fmemopen(norn_core_library, sizeof(norn_core_library) - 1, "r");
    if (!file) fail("could not open core library");
    Reader reader = {.file = file, .ch = ' ', .line = 1};
    Value functions = nil();
    for (;;) {
        Value declaration = read_form(&reader, 0);
        if (declaration.tag == END) break;
        Value definition = read_form(&reader, 0);
        if (!starts(declaration, "declaim") || !starts(definition, "defun"))
            fail("invalid bundled library definition");
        functions = cons(list3(first(rest(definition)), declaration, definition), functions);
    }
    fclose(file);
    return functions;
}

static void request_library_functions(Value form, Value library, Value *requested,
                                      MacroContext *context, int bundled) {
    if (form.tag != PAIR || starts(form, "quote") || starts(form, "declaim") ||
        starts(form, "declare")) return;
    Value op = first(form);
    Value args = rest(form);
    if (word(op, "%union-dispatch") && args.tag == PAIR) {
        request_library_functions(first(args), library, requested, context, bundled);
        for (Value arms = rest(args); arms.tag == PAIR; arms = rest(arms)) {
            Value arm = first(arms);
            if (arm.tag == PAIR && rest(arm).tag == PAIR)
                for (Value body = rest(rest(arm)); body.tag == PAIR; body = rest(body))
                    request_library_functions(first(body), library, requested, context, bundled);
        }
        return;
    }
    Value name = word(op, "function") || word(op, "specialize") || word(op, "%list-call") ||
                 word(op, "%list-function") || word(op, "%numeric-library-call") || word(op, "%numeric-function")
        ? first(args) : op;
    if (name.tag == SYM && (name.as.symbol[0] == '%' ? bundled :
                           !find_definition(context->functions, name.as.symbol))) {
        for (Value cursor = library; cursor.tag == PAIR; cursor = rest(cursor)) {
            Value entry = first(cursor);
            if (!word(first(entry), name.as.symbol)) continue;
            Value seen = *requested;
            while (seen.tag == PAIR && !word(first(first(seen)), name.as.symbol))
                seen = rest(seen);
            if (seen.tag == NIL) {
                *requested = cons(entry, *requested);
                Value definition = first(rest(rest(entry)));
                request_library_functions(definition, library, requested, context, 1);
            }
            break;
        }
    }
    if (word(op, "defun")) args = rest(rest(args));
    else if (word(op, "lambda")) args = rest(args);
    else if (op.tag == PAIR) request_library_functions(op, library, requested, context, bundled);
    for (; args.tag == PAIR; args = rest(args))
        request_library_functions(first(args), library, requested, context, bundled);
}

static Value private_library_names(Value form, Value library) {
    if (form.tag == PAIR && !starts(form, "quote"))
        return cons(private_library_names(first(form), library), private_library_names(rest(form), library));
    if (form.tag == SYM && form.as.symbol[0] == '%') {
        for (; library.tag == PAIR; library = rest(library)) {
            if (word(first(first(library)), form.as.symbol)) {
                Value parts[] = {symbol("\001L"), form};
                return prim_join_names(parts);
            }
        }
    }
    return form;
}

static EvalDefinition *eval_library_function(Value name, MacroContext *context) {
    if (!context->library_functions && core_list_function(name)) {
        Value library = read_core_library();
        for (Value entries = library; entries.tag == PAIR; entries = rest(entries)) {
            Value form = private_library_names(first(rest(rest(first(entries)))), library);
            define_eval(&context->library_functions, form);
        }
    }
    return find_definition(context->library_functions, name.as.symbol);
}

static Value include_core_library(Value program, MacroContext *context) {
    Value library = read_core_library();
    Value requested = nil();
    for (Value forms = program; forms.tag == PAIR; forms = rest(forms))
        request_library_functions(first(forms), library, &requested, context, 0);

    context->expanding_library = 1;
    for (; requested.tag == PAIR; requested = rest(requested)) {
        Value entry = first(requested);
        Value definition = first(rest(rest(entry)));
        program = cons(private_library_names(first(rest(entry)), library),
                  cons(expand_form(private_library_names(definition, library), context, 0), program));
    }
    context->expanding_library = 0;
    return program;
}
#endif

static Value expand_program_forms(Value forms, MacroContext *context, Value *installation) {
#ifdef NORN_COMPILER_DRIVER
    context->lexical = nil();
#endif
    index_eval_functions(context, forms);
    Value result = nil(), declarations = nil();
    Value *tail = &result, *declaration_tail = &declarations;
    int install = 0;
    while (forms.tag == PAIR) {
        Value form = macroexpand_in(first(forms), context);
#ifdef NORN_COMPILER_DRIVER
        check_module_expanded_form(form);
#endif
        forms = rest(forms);
        if (starts(form, "progn")) {
            forms = concatenate(rest(form), forms);
            continue;
        }
        if (starts(form, "defmacro")) register_macro(context, form);
        else {
            form = expand_form(form, context, 0);
            if (starts(form, "defun")) index_eval_functions(context, cons(form, nil()));
            install |= mentions_macroexpand(form);
            *tail = cons(form, nil());
            tail = &tail->as.pair->rest;
        }
        if (starts(form, "defmacro") || starts(form, "defun") ||
            starts(form, "defvar") || starts(form, "defparameter")) {
            *declaration_tail = cons(form, nil());
            declaration_tail = &declaration_tail->as.pair->rest;
        }
    }
    *installation = install ? list2(symbol("install-macros"), quotation(declarations)) : nil();
    return result;
}

static inline Value expand_program(Value forms) {
    MacroContext *context = macro_context(1);
    Value installation;
    Value result = expand_program_forms(forms, context, &installation);
#ifndef NORN_ARCHIVED_MACROS
    result = include_core_library(result, context);
#endif
    if (installation.tag != NIL) result = cons(installation, result);
    destroy_macro_context(context);
    return result;
}
static inline Value prim_expand_program(const Value *a) { return expand_program(a[0]); }
static inline Value prim_install_macros(const Value *a) {
    destroy_macro_context(installed_macros);
    installed_macros = macro_context(0);
    index_eval_functions(installed_macros, a[0]);
    for (Value forms = a[0]; forms.tag == PAIR; forms = rest(forms))
        if (starts(first(forms), "defmacro")) register_macro(installed_macros, first(forms));
    return nil();
}
static inline Value prim_macroexpand(const Value *a) {
    if (active_macros) return macroexpand_in(a[0], active_macros);
    if (!installed_macros) installed_macros = macro_context(0);
    installed_macros->expansions = 0;
    return macroexpand_in(a[0], installed_macros);
}
static inline Value prim_macro_error(const Value *a) {
    if (a[1].tag != SYM)
        macro_fail(a[0], "macro-error expects a symbol message", "quote a short diagnostic message");
    macro_fail(a[0], a[1].as.symbol, "check the argument at this macro use");
}
static inline Value prim_gensym(const Value *a) {
    (void)a;
    char name[40];
    if (active_macros && active_macros->compiling)
        snprintf(name, 40, "\001G%lu", ++active_macros->serial);
    else snprintf(name, 40, "\001R%lu", ++runtime_gensyms);
    return symbol(intern_symbol(name));
}

#endif
