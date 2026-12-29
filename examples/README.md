# Data-processing examples

After `just build`, compile each program with `nornc` and pipe in data.
The original programs use the general Lisp reader. Each example also has
a `direct.norn` version using the typed reader introduced in 0.0.2-alpha.

## Sales report

```sh
./nornc examples/sales-report/main.norn -o /tmp/norn-sales-report
/tmp/norn-sales-report < examples/sales-report/sample.norn-data
```

The first Lisp form is the number of regions. Each subsequent form is
`(region signed-units unit-price-cents)`, with zero-based region IDs.
Negative quantities record returns. Prices and all monetary totals
are integer cents. The program emits CSV with one row per region and an
overall total, and keeps only the running totals in memory.

For example, generate 300,000 orders across 128 regions:

```sh
awk 'BEGIN {
  print 128
  for (i = 0; i < 300000; i++)
    printf "(%d %d %d)\n", i % 128, i % 34 - 9, i % 100000
}' | /tmp/norn-sales-report
```

## Shortest path

```sh
./nornc examples/shortest-path/main.norn -o /tmp/norn-shortest-path
/tmp/norn-shortest-path < examples/shortest-path/sample.norn-data
```

The input header gives the vertex count, edge count, source, and
destination as four integers in that order. Each edge is a triple of integers containing
its source, destination, and nonnegative cost. Vertices are zero-based
and edges are directed. The program prints the shortest distance and
the corresponding path, or `unreachable`. The sample prints:

```text
distance 11
path (0 2 5)
```

The implementation uses Dijkstra's algorithm with an indexed binary
min-heap and compact adjacency arrays. It uses O(V + E) memory and
O((V + E) log V) time for graphs with at least two vertices.

For a larger run, generate a 50,000-vertex graph with 149,993 edges:

```sh
awk 'BEGIN {
  n = 50000
  print n, 3 * (n - 2) - 1, 0, n - 1
  for (i = 1; i < n - 1; i++) {
    print 0, i, 1
    print i, n - 1, n - i
    if (i + 1 < n - 1) print i, i + 1, 3
  }
}' | /tmp/norn-shortest-path
```

## Compare Norn, Go, Python, and C

With Go, Python 3, and Clang installed, run the benchmark from the checkout:

```sh
python3 examples/reference/benchmark.py
```

This builds both Norn variants and the Go and C executables and runs the same generated
input through each executable and the Python implementation. Every
run must match the expected output byte for byte. The default workloads
are 300,000 orders and a 50,000-vertex graph with 149,993 edges. Adjust
them with `--orders`, `--vertices`, and `--samples`.

The runner reports the median of seven interleaved runs and the peak
RSS for each language. Its timer includes process startup, input
parsing, computation, and output, with compilation and input generation
outside the timed interval. C is built with `-O3`, Go uses its normal
optimized build, and Python runs directly. All four implementations use
checked 64-bit arithmetic for totals and path costs. The reference
implementations accept decimal integers and parentheses for these
workloads.

Use the same sample file for an individual run in another language:

```sh
go build -o /tmp/norn-workloads-go examples/reference/workloads.go
cc -std=c17 -O3 examples/reference/workloads.c -o /tmp/norn-workloads-c

/tmp/norn-workloads-go sales-report < examples/sales-report/sample.norn-data
python3 examples/reference/workloads.py sales-report < examples/sales-report/sample.norn-data
/tmp/norn-workloads-c sales-report < examples/sales-report/sample.norn-data
```

For the graph example, use `shortest-path` and
`examples/shortest-path/sample.norn-data` in those commands.

The [reader benchmark results](reference/READER-RESULTS.md) separate input
loading from computation and output.
