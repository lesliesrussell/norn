#define main norn_unused_main
#include "native_runtime.c"
#undef main

#include <assert.h>

static void boundary(int64_t n, int inline_value) {
    Value *word = nr_integer(n);
    Value *other = nr_integer(n);
    assert(((uintptr_t)word & INLINE_INTEGER_TAG) == (unsigned)inline_value);
    assert(nr_live_integer_boxes() == (inline_value ? 0u : 2u));
    assert(nr_unbox_integer(word) == n);
    assert(nr_is_integer(word));
    assert(!nr_is_pair(word));
    assert(nr_equal_sexp(word, other));
    assert(nr_truth(nr_primitive_equal(word, other)));

    nr_integer_box_retain(word);
    Value *shared = nr_cons(word, nr_nil());
    Value *left = nr_cons(shared, nr_nil());
    Value *right = nr_cons(shared, nr_nil());
    nr_integer_box_release(other);
    nr_integer_box_release(word);
    assert(nr_unbox_integer(word) == n);
    nr_integer_box_release(word);

    assert(nr_truth(nr_primitive_equal(left, right)));
    Value *item = nr_primitive_car(shared);
    assert(nr_unbox_integer(item) == n);
    nr_print_sexp(item);
    nr_finish_line();
    nr_integer_box_release(item);
    nr_sexp_release(left);
    nr_sexp_release(right);
    nr_sexp_release(shared);
    assert(nr_live_integer_boxes() == 0);
}

static void release_deep_mixed_data(void) {
    Value *list = nr_nil();
    for (size_t i = 0; i < 1000000; ++i) {
        Value *next = nr_cons(list, nr_nil());
        nr_sexp_release(list);
        list = next;
    }
    nr_sexp_release(list);
    assert(live_mixed_pairs == 0 && live_typed_pairs == 0);
}

int main(int argc, char **argv) {
    if (argc == 2) {
        Value *word = nr_integer(INT64_MAX);
        nr_integer_box_release(word);
        if (strcmp(argv[1], "double-release") == 0) nr_integer_box_release(word);
        else (void)nr_unbox_integer(word);
        return 1;
    }
    boundary(-(INT64_C(1) << 62), 1);
    boundary((INT64_C(1) << 62) - 1, 1);
    boundary(-(INT64_C(1) << 62) - 1, 0);
    boundary(INT64_C(1) << 62, 0);
    boundary(INT64_MIN, 0);
    boundary(INT64_MAX, 0);
    release_deep_mixed_data();
    return 0;
}

void norn_entry(Env *env) { (void)env; }
