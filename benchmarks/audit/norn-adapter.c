#define main norn_unused_main
#include "native_runtime.c"
#undef main

extern Value *audit_function0(void);
#if defined(AUDIT_list)
extern Value *audit_function1(void);
#endif

void prepare(void) { norn_entry(NULL); }
#if defined(AUDIT_list)
void *build(int64_t n) {
    Value count = integer(n), empty = nil();
    return nr_apply(audit_function0(), 2, (Value *[]){&count, &empty});
}
int64_t sum(void *head) {
    Value zero = integer(0);
    return number(*nr_apply(audit_function1(), 2, (Value *[]){head, &zero}));
}
void cleanup(void) { release_arena(); }
#else
int64_t compute(int64_t n) {
    Value count = integer(n);
#if defined(AUDIT_arithmetic)
    Value seed = integer(17);
    Value *result = nr_apply(audit_function0(), 2, (Value *[]){&count, &seed});
#else
    Value *result = nr_apply(audit_function0(), 1, (Value *[]){&count});
#endif
    return number(*result);
}
#endif
