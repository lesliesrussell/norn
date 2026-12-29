package main

import (
	"bufio"
	"fmt"
	"io"
	"math"
	"os"
	"strconv"
)

func invalid(message string) {
	fmt.Fprintln(os.Stderr, message)
	os.Exit(1)
}

func separator(b byte) bool {
	return b == ' ' || (b >= '\t' && b <= '\r')
}

func split(data []byte, eof bool) (int, []byte, error) {
	start := 0
	for start < len(data) && separator(data[start]) {
		start++
	}
	if start == len(data) {
		return start, nil, nil
	}
	if data[start] == '(' || data[start] == ')' {
		return start + 1, data[start : start+1], nil
	}
	for i := start; i < len(data); i++ {
		if separator(data[i]) || data[i] == '(' || data[i] == ')' {
			return i, data[start:i], nil
		}
	}
	if eof {
		return len(data), data[start:], nil
	}
	return start, nil, nil
}

func token(scanner *bufio.Scanner) string {
	if scanner.Scan() {
		return scanner.Text()
	}
	if scanner.Err() != nil {
		invalid(scanner.Err().Error())
	}
	return ""
}

func number(scanner *bufio.Scanner) int64 {
	value, err := strconv.ParseInt(token(scanner), 10, 64)
	if err != nil {
		invalid("expected a signed 64-bit integer")
	}
	return value
}

// Both workloads add and multiply nonnegative values.
func add(left, right int64) int64 {
	if left > math.MaxInt64-right {
		invalid("integer overflow")
	}
	return left + right
}

func multiply(left, right int64) int64 {
	if right != 0 && left > math.MaxInt64/right {
		invalid("integer overflow")
	}
	return left * right
}

func salesReport(scanner *bufio.Scanner, output io.Writer) {
	regions := number(scanner)
	if regions <= 0 {
		invalid("expected a positive region count")
	}
	totals := make([]int64, multiply(5, add(regions, 1)))
	for start := token(scanner); start != ""; start = token(scanner) {
		if start != "(" {
			invalid("expected an order record")
		}
		region, units, price := number(scanner), number(scanner), number(scanner)
		if token(scanner) != ")" || region < 0 || region >= regions || price < 0 {
			invalid("invalid order record")
		}
		unitsColumn, moneyColumn := int64(1), int64(3)
		if units < 0 {
			if units == math.MinInt64 {
				invalid("integer overflow")
			}
			units = -units
			unitsColumn, moneyColumn = 2, 4
		}
		money := multiply(units, price)
		for _, base := range [2]int64{5 * region, 5 * regions} {
			totals[base] = add(totals[base], 1)
			totals[base+unitsColumn] = add(totals[base+unitsColumn], units)
			totals[base+moneyColumn] = add(totals[base+moneyColumn], money)
		}
	}
	fmt.Fprintln(output, "region,orders,sold_units,returned_units,sales_cents,refund_cents,net_cents")
	for region := int64(0); region <= regions; region++ {
		if region == regions {
			fmt.Fprint(output, "total")
		} else {
			fmt.Fprint(output, region)
		}
		base := region * 5
		for _, value := range totals[base : base+5] {
			fmt.Fprintf(output, ",%d", value)
		}
		fmt.Fprintf(output, ",%d\n", totals[base+3]-totals[base+4])
	}
}

type vertexHeap struct {
	vertices, positions, distances []int64
}

func (h vertexHeap) earlier(left, right int64) bool {
	a, b := h.vertices[left], h.vertices[right]
	da, db := h.distances[a], h.distances[b]
	if da == db {
		return a < b
	}
	return da < db
}

func (h vertexHeap) swap(left, right int64) {
	a, b := h.vertices[left], h.vertices[right]
	h.vertices[left], h.vertices[right] = b, a
	h.positions[a], h.positions[b] = right, left
}

func (h vertexHeap) up(index int64) {
	for index > 0 {
		parent := (index - 1) / 2
		if !h.earlier(index, parent) {
			break
		}
		h.swap(index, parent)
		index = parent
	}
}

func (h vertexHeap) down(size int64) {
	for index := int64(0); ; {
		left := 2*index + 1
		right, best := left+1, index
		if left < size && h.earlier(left, best) {
			best = left
		}
		if right < size && h.earlier(right, best) {
			best = right
		}
		if best == index {
			return
		}
		h.swap(index, best)
		index = best
	}
}

func vertex(value, count int64) bool { return value >= 0 && value < count }

func shortestPath(scanner *bufio.Scanner, output io.Writer) {
	vertices, count := number(scanner), number(scanner)
	origin, destination := number(scanner), number(scanner)
	if vertices <= 0 || count < 0 || !vertex(origin, vertices) || !vertex(destination, vertices) {
		invalid("invalid graph header")
	}
	heads := make([]int64, vertices)
	for i := range heads {
		heads[i] = -1
	}
	edges := make([]int64, multiply(count, 3))
	for i := int64(0); i < count; i++ {
		from, to, cost := number(scanner), number(scanner), number(scanner)
		if !vertex(from, vertices) || !vertex(to, vertices) || cost < 0 {
			invalid("invalid edge")
		}
		base := i * 3
		edges[base], edges[base+1], edges[base+2] = to, cost, heads[from]
		heads[from] = i
	}
	if token(scanner) != "" {
		invalid("extra input after the declared edges")
	}
	h := vertexHeap{make([]int64, vertices), make([]int64, vertices), make([]int64, vertices)}
	parents := make([]int64, vertices)
	for i := range parents {
		h.positions[i], h.distances[i], parents[i] = -1, -1, -1
	}
	h.vertices[0], h.positions[origin], h.distances[origin] = origin, 0, 0
	size := int64(1)
	for size > 0 {
		from := h.vertices[0]
		size--
		if size > 0 {
			h.swap(0, size)
			h.down(size)
		}
		h.positions[from] = -2
		if from == destination {
			fmt.Fprintln(output, "distance", h.distances[destination])
			path := []int64{destination}
			for at := destination; at != origin; {
				at = parents[at]
				path = append(path, at)
			}
			fmt.Fprint(output, "path (")
			for i := len(path) - 1; i >= 0; i-- {
				if i < len(path)-1 {
					fmt.Fprint(output, " ")
				}
				fmt.Fprint(output, path[i])
			}
			fmt.Fprintln(output, ")")
			return
		}
		for edge := heads[from]; edge >= 0; edge = edges[3*edge+2] {
			to, cost := edges[3*edge], edges[3*edge+1]
			index := h.positions[to]
			if index == -2 {
				continue
			}
			candidate := add(h.distances[from], cost)
			if old := h.distances[to]; old != -1 && candidate >= old {
				continue
			}
			h.distances[to], parents[to] = candidate, from
			if index == -1 {
				index = size
				h.vertices[index], h.positions[to] = to, index
				size++
			}
			h.up(index)
		}
	}
	fmt.Fprintln(output, "unreachable")
}

func main() {
	if len(os.Args) != 2 {
		invalid("usage: workloads-go sales-report|shortest-path")
	}
	scanner := bufio.NewScanner(os.Stdin)
	scanner.Split(split)
	output := bufio.NewWriter(os.Stdout)
	switch os.Args[1] {
	case "sales-report":
		salesReport(scanner, output)
	case "shortest-path":
		shortestPath(scanner, output)
	default:
		invalid("unknown workload")
	}
	if err := output.Flush(); err != nil {
		invalid(err.Error())
	}
}
