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

    struct WordPair *first_free = nr_word_cons(4, NULL, WORD_INT);
    struct WordPair *second_free = nr_word_cons(5, NULL, WORD_INT);
    uintptr_t first_address = (uintptr_t)first_free;
    uintptr_t second_address = (uintptr_t)second_free;
    nr_word_list_release(first_free);
    nr_word_list_release(second_free);
    first_free = nr_word_cons(6, NULL, WORD_INT);
    second_free = nr_word_cons(7, NULL, WORD_INT);
    assert((uintptr_t)first_free == second_address);
    assert((uintptr_t)second_free == first_address);
    nr_word_list_release(first_free);
    nr_word_list_release(second_free);

    Value *mixed = nr_cons(nr_integer(1), nr_nil());
    address = (uintptr_t)mixed;
    nr_sexp_release(mixed);
    mixed = nr_cons(nr_integer(2), nr_nil());
    assert((uintptr_t)mixed == address);
    nr_sexp_release(mixed);
    return 0;
}

void norn_entry(Env *env) { (void)env; }
