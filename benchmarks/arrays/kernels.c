#include <stdint.h>
#include <stdlib.h>

#ifdef FLOAT_ELEMENTS
typedef double Element;
#else
typedef int64_t Element;
#endif

typedef struct {
    int64_t length;
    Element *items;
} Array;

static inline int64_t add(int64_t a, int64_t b) {
#ifdef CHECKED
    int64_t result;
    if (__builtin_add_overflow(a, b, &result)) abort();
    return result;
#else
    return a + b;
#endif
}

static inline int64_t sub(int64_t a, int64_t b) {
#ifdef CHECKED
    int64_t result;
    if (__builtin_sub_overflow(a, b, &result)) abort();
    return result;
#else
    return a - b;
#endif
}

static inline int64_t mul(int64_t a, int64_t b) {
#ifdef CHECKED
    int64_t result;
    if (__builtin_mul_overflow(a, b, &result)) abort();
    return result;
#else
    return a * b;
#endif
}

static inline Element *element(Array array, int64_t index) {
#ifdef CHECKED
    if ((uint64_t)index >= (uint64_t)array.length) abort();
#endif
    return &array.items[index];
}

static Array make_array(int64_t length, Element initial) {
    if (length < 0 || (uint64_t)length > SIZE_MAX / sizeof(Element)) abort();
    Element *items = malloc((size_t)length * sizeof(*items));
    if (length && !items) abort();
    for (int64_t i = 0; i < length; i = add(i, 1)) items[i] = initial;
    return (Array){length, items};
}

#if defined(ARRAY_SUM) || defined(ARRAY_SORT)
static Array descending(int64_t n) {
    Array values = make_array(n, 0);
    for (int64_t i = 0; i < n; i = add(i, 1)) *element(values, i) = sub(n, i);
    return values;
}
#endif

#if defined(ARRAY_SUM) || defined(ARRAY_MATRIX)
static Element sum_array(Array values) {
    Element total = 0;
    for (int64_t i = 0; i < values.length; i = add(i, 1)) {
#ifdef FLOAT_ELEMENTS
        total += *element(values, i);
#else
        total = add(total, *element(values, i));
#endif
    }
    return total;
}
#endif

void prepare(void) {}

int64_t compute(int64_t n) {
#if defined(ARRAY_SUM)
    Array values = descending(n);
    int64_t total = sum_array(values);
    free(values.items);
    return total;
#elif defined(ARRAY_SORT)
    Array values = descending(n);
    for (int64_t i = 1; i < values.length; i = add(i, 1)) {
        int64_t item = *element(values, i);
        int64_t j = i;
        while (j > 0 && item < *element(values, sub(j, 1))) {
            *element(values, j) = *element(values, sub(j, 1));
            j = sub(j, 1);
        }
        *element(values, j) = item;
    }
    int64_t total = 0;
    for (int64_t i = 0; i < values.length; i = add(i, 1))
        total = add(total, mul(add(i, 1), *element(values, i)));
    free(values.items);
    return total;
#else
    int64_t size = mul(n, n);
    Array left = make_array(size, 1);
    Array right = make_array(size, 2);
    Array result = make_array(size, 0);
    for (int64_t row = 0; row < n; row = add(row, 1)) {
        for (int64_t column = 0; column < n; column = add(column, 1)) {
            Element sum = 0;
            for (int64_t k = 0; k < n; k = add(k, 1)) {
                Element x = *element(left, add(mul(row, n), k));
                Element y = *element(right, add(mul(k, n), column));
#ifdef FLOAT_ELEMENTS
                sum += x * y;
#else
                sum = add(sum, mul(x, y));
#endif
            }
            *element(result, add(mul(row, n), column)) = sum;
        }
    }
    int64_t total = sum_array(result);
    free(result.items);
    free(right.items);
    free(left.items);
    return total;
#endif
}
