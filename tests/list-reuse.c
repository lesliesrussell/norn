#define main norn_unused_main
#include "native_runtime.c"
#undef main

#include <assert.h>

int main(void) {
    struct WordPair *cell = nr_word_cons(1, NULL, WORD_INT);
    uintptr_t address = (uintptr_t)cell;
    nr_word_list_release(cell);
    cell = nr_word_cons(2, NULL, WORD_INT);
    assert((uintptr_t)cell == address);
    struct WordPair *shared = nr_word_cons(3, cell, WORD_INT);
    nr_word_list_retain(shared);
    struct WordPair *tail = nr_take_word_cdr(shared);
    assert(tail == cell && nr_word_car(tail) == 2);
    assert(nr_word_car(shared) == 3);
    nr_word_list_release(tail);
    nr_word_list_release(shared);

    Value *mixed = nr_cons(nr_integer(1), nr_nil());
    address = (uintptr_t)mixed;
    nr_sexp_release(mixed);
    mixed = nr_cons(nr_integer(2), nr_nil());
    assert((uintptr_t)mixed == address);
    nr_sexp_release(mixed);
    return 0;
}

void norn_entry(Env *env) { (void)env; }
