#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static _Noreturn void invalid(const char *message) {
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static int pending = EOF;

static int input_byte(void) {
    static unsigned char buffer[65536];
    static size_t offset, size;
    if (pending != EOF) {
        int ch = pending;
        pending = EOF;
        return ch;
    }
    if (offset == size) {
        size = fread(buffer, 1, sizeof(buffer), stdin);
        offset = 0;
        if (!size) {
            if (ferror(stdin)) invalid("input read failed");
            return EOF;
        }
    }
    return buffer[offset++];
}

static int token(char text[32]) {
    int ch;
    do {
        ch = input_byte();
    } while (ch != EOF && isspace(ch));
    if (ch == EOF) {
        if (ferror(stdin)) invalid("input read failed");
        return 0;
    }
    size_t length = 0;
    if (ch == '(' || ch == ')') {
        text[length++] = (char)ch;
    } else {
        while (ch != EOF && !isspace(ch) && ch != '(' && ch != ')') {
            if (length == 31) invalid("integer token too long");
            text[length++] = (char)ch;
            ch = input_byte();
        }
        if (ch == '(' || ch == ')') pending = ch;
    }
    text[length] = '\0';
    return 1;
}

static int64_t number(void) {
    char text[32], *end;
    if (!token(text)) invalid("expected another integer");
    errno = 0;
    intmax_t value = strtoimax(text, &end, 10);
    if (end == text || *end || errno == ERANGE || value < INT64_MIN || value > INT64_MAX)
        invalid("expected a signed 64-bit integer");
    return (int64_t)value;
}

/* Both workloads add and multiply nonnegative values. */
static int64_t add(int64_t left, int64_t right) {
    int64_t result;
    if (__builtin_add_overflow(left, right, &result)) invalid("integer overflow");
    return result;
}

static int64_t multiply(int64_t left, int64_t right) {
    int64_t result;
    if (__builtin_mul_overflow(left, right, &result)) invalid("integer overflow");
    return result;
}

static int64_t *words(int64_t count) {
    if ((uintmax_t)count > SIZE_MAX / sizeof(int64_t)) invalid("allocation size overflow");
    int64_t *result = calloc(count ? (size_t)count : 1, sizeof(*result));
    if (!result) invalid("out of memory");
    return result;
}

static void sales_report(void) {
    int64_t regions = number();
    if (regions <= 0) invalid("expected a positive region count");
    int64_t *totals = words(multiply(5, add(regions, 1)));
    char text[32];
    while (token(text)) {
        if (strcmp(text, "(")) invalid("expected an order record");
        int64_t region = number();
        int64_t units = number();
        int64_t price = number();
        if (!token(text) || strcmp(text, ")") || region < 0 || region >= regions || price < 0)
            invalid("invalid order record");
        int units_column = 1, money_column = 3;
        if (units < 0) {
            if (units == INT64_MIN) invalid("integer overflow");
            units = -units;
            units_column = 2;
            money_column = 4;
        }
        int64_t money = multiply(units, price);
        int64_t bases[] = {5 * region, 5 * regions};
        for (size_t i = 0; i < 2; ++i) {
            int64_t *row = totals + bases[i];
            row[0] = add(row[0], 1);
            row[units_column] = add(row[units_column], units);
            row[money_column] = add(row[money_column], money);
        }
    }
    puts("region,orders,sold_units,returned_units,sales_cents,refund_cents,net_cents");
    for (int64_t region = 0; region <= regions; ++region) {
        if (region == regions) fputs("total", stdout);
        else printf("%" PRId64, region);
        int64_t *row = totals + 5 * region;
        for (int col = 0; col < 5; ++col) printf(",%" PRId64, row[col]);
        printf(",%" PRId64 "\n", row[3] - row[4]);
    }
    free(totals);
}

typedef struct {
    int64_t *vertices;
    int64_t *positions;
    int64_t *distances;
} Heap;

static int earlier(const Heap *heap, int64_t left, int64_t right) {
    int64_t a = heap->vertices[left], b = heap->vertices[right];
    int64_t da = heap->distances[a], db = heap->distances[b];
    return da == db ? a < b : da < db;
}

static void heap_swap(Heap *heap, int64_t left, int64_t right) {
    int64_t a = heap->vertices[left], b = heap->vertices[right];
    heap->vertices[left] = b;
    heap->vertices[right] = a;
    heap->positions[a] = right;
    heap->positions[b] = left;
}

static void sift_up(Heap *heap, int64_t index) {
    while (index > 0) {
        int64_t parent = (index - 1) / 2;
        if (!earlier(heap, index, parent)) break;
        heap_swap(heap, index, parent);
        index = parent;
    }
}

static void sift_down(Heap *heap, int64_t size) {
    for (int64_t index = 0;;) {
        int64_t left = 2 * index + 1, right = left + 1, best = index;
        if (left < size && earlier(heap, left, best)) best = left;
        if (right < size && earlier(heap, right, best)) best = right;
        if (best == index) return;
        heap_swap(heap, index, best);
        index = best;
    }
}

static int vertex(int64_t value, int64_t count) {
    return value >= 0 && value < count;
}

static void print_route(int64_t *path, const int64_t *parents,
                        int64_t origin, int64_t destination, int64_t distance) {
    int64_t count = 0;
    for (int64_t at = destination; at != origin; at = parents[at]) path[count++] = at;
    printf("distance %" PRId64 "\npath (%" PRId64, distance, origin);
    while (count) printf(" %" PRId64, path[--count]);
    puts(")");
}

static void shortest_path(void) {
    int64_t vertices = number();
    int64_t count = number();
    int64_t origin = number();
    int64_t destination = number();
    if (vertices <= 0 || count < 0 || !vertex(origin, vertices) || !vertex(destination, vertices))
        invalid("invalid graph header");
    int64_t *heads = words(vertices), *edges = words(multiply(3, count));
    for (int64_t i = 0; i < vertices; ++i) heads[i] = -1;
    for (int64_t i = 0; i < count; ++i) {
        int64_t from = number();
        int64_t to = number();
        int64_t cost = number();
        if (!vertex(from, vertices) || !vertex(to, vertices) || cost < 0) invalid("invalid edge");
        int64_t base = 3 * i;
        edges[base] = to;
        edges[base+1] = cost;
        edges[base+2] = heads[from];
        heads[from] = i;
    }
    char text[32];
    if (token(text)) invalid("extra input after the declared edges");

    Heap heap = {words(vertices), words(vertices), words(vertices)};
    int64_t *parents = words(vertices);
    for (int64_t i = 0; i < vertices; ++i) {
        heap.positions[i] = -1;
        heap.distances[i] = -1;
        parents[i] = -1;
    }
    heap.vertices[0] = origin;
    heap.positions[origin] = 0;
    heap.distances[origin] = 0;
    int64_t size = 1;
    int found = 0;
    while (size) {
        int64_t from = heap.vertices[0];
        --size;
        if (size) {
            heap_swap(&heap, 0, size);
            sift_down(&heap, size);
        }
        heap.positions[from] = -2;
        if (from == destination) {
            found = 1;
            break;
        }
        for (int64_t edge = heads[from]; edge >= 0; edge = edges[3*edge+2]) {
            int64_t to = edges[3*edge], cost = edges[3*edge+1];
            int64_t index = heap.positions[to];
            if (index == -2) continue;
            int64_t candidate = add(heap.distances[from], cost);
            if (heap.distances[to] != -1 && candidate >= heap.distances[to]) continue;
            heap.distances[to] = candidate;
            parents[to] = from;
            if (index == -1) {
                index = size++;
                heap.vertices[index] = to;
                heap.positions[to] = index;
            }
            sift_up(&heap, index);
        }
    }

    if (found) print_route(heap.vertices, parents, origin, destination, heap.distances[destination]);
    else puts("unreachable");
    free(parents);
    free(heap.distances);
    free(heap.positions);
    free(heap.vertices);
    free(edges);
    free(heads);
}

int main(int argc, char **argv) {
    if (argc != 2) invalid("usage: workloads-c sales-report|shortest-path");
    if (!strcmp(argv[1], "sales-report")) sales_report();
    else if (!strcmp(argv[1], "shortest-path")) shortest_path();
    else invalid("unknown workload");
    if (fflush(stdout) == EOF) invalid("output write failed");
    return 0;
}
