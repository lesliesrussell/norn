"""Reference implementations for the sales report and shortest-path examples."""
import re
import sys

MAXIMUM = (1 << 63) - 1
MINIMUM = -(1 << 63)
TOKEN = re.compile(rb"[^\s()]+|[()]")


def tokens(stream):
    for line in stream:
        yield from TOKEN.findall(line)


def number(token):
    if token is None or not token.lstrip(b"+-").isdigit():
        raise ValueError("expected an integer")
    value = int(token)
    if not MINIMUM <= value <= MAXIMUM:
        raise ValueError("integer out of range")
    return value


def checked(value):
    if value > MAXIMUM:
        raise ValueError("integer overflow")
    return value


def sales_report(source):
    regions = number(next(source, None))
    if regions <= 0:
        raise ValueError("expected a positive region count")
    totals = [0] * checked(5 * (regions + 1))
    for token in source:
        if token != b"(":
            raise ValueError("expected an order record")
        region, units, price = (number(next(source, None)) for _ in range(3))
        if next(source, None) != b")" or not 0 <= region < regions or price < 0:
            raise ValueError("invalid order record")
        quantity = checked(abs(units))
        money = checked(quantity * price)
        units_column, money_column = (2, 4) if units < 0 else (1, 3)
        for base in (5 * region, 5 * regions):
            totals[base] = checked(totals[base] + 1)
            totals[base + units_column] = checked(totals[base + units_column] + quantity)
            totals[base + money_column] = checked(totals[base + money_column] + money)
    print("region,orders,sold_units,returned_units,sales_cents,refund_cents,net_cents")
    for region in range(regions + 1):
        base = region * 5
        row = totals[base:base + 5]
        print("total" if region == regions else region, *row, row[3] - row[4], sep=",")


def shortest_path(source):
    vertices, count, origin, destination = (number(next(source, None)) for _ in range(4))
    if vertices <= 0 or count < 0 or not (0 <= origin < vertices and 0 <= destination < vertices):
        raise ValueError("invalid graph header")
    heads = [-1] * vertices
    edges = [0] * checked(3 * count)
    for edge in range(count):
        start, end, cost = (number(next(source, None)) for _ in range(3))
        if not (0 <= start < vertices and 0 <= end < vertices) or cost < 0:
            raise ValueError("invalid edge")
        base = edge * 3
        edges[base], edges[base + 1], edges[base + 2] = end, cost, heads[start]
        heads[start] = edge
    if next(source, None) is not None:
        raise ValueError("extra input after the declared edges")

    distances = [-1] * vertices
    parents = [-1] * vertices
    positions = [-1] * vertices
    heap = [0] * vertices

    def earlier(left, right):
        a, b = heap[left], heap[right]
        da, db = distances[a], distances[b]
        return a < b if da == db else da < db

    def swap(left, right):
        a, b = heap[left], heap[right]
        heap[left], heap[right] = b, a
        positions[a], positions[b] = right, left

    def sift_up(index):
        while index:
            parent = (index - 1) // 2
            if not earlier(index, parent):
                break
            swap(index, parent)
            index = parent

    def sift_down(size):
        index = 0
        while True:
            left = 2 * index + 1
            right = left + 1
            best = index
            if left < size and earlier(left, best):
                best = left
            if right < size and earlier(right, best):
                best = right
            if best == index:
                break
            swap(index, best)
            index = best

    distances[origin] = 0
    positions[origin] = 0
    heap[0] = origin
    size = 1
    while size:
        vertex = heap[0]
        size -= 1
        if size:
            swap(0, size)
            sift_down(size)
        positions[vertex] = -2
        if vertex == destination:
            path = [vertex]
            while vertex != origin:
                vertex = parents[vertex]
                path.append(vertex)
            print("distance", distances[destination])
            print("path (" + " ".join(map(str, reversed(path))) + ")")
            return
        edge = heads[vertex]
        while edge >= 0:
            base = edge * 3
            neighbor, cost, edge = edges[base], edges[base + 1], edges[base + 2]
            index = positions[neighbor]
            if index == -2:
                continue
            candidate = checked(distances[vertex] + cost)
            old = distances[neighbor]
            if old == -1 or candidate < old:
                distances[neighbor] = candidate
                parents[neighbor] = vertex
                if index == -1:
                    index = size
                    heap[index] = neighbor
                    positions[neighbor] = index
                    size += 1
                sift_up(index)
    print("unreachable")


if __name__ == "__main__":
    programs = {"sales-report": sales_report, "shortest-path": shortest_path}
    if len(sys.argv) != 2 or sys.argv[1] not in programs:
        sys.exit("usage: workloads.py sales-report|shortest-path")
    try:
        programs[sys.argv[1]](tokens(sys.stdin.buffer))
    except (ValueError, OverflowError, MemoryError) as error:
        sys.exit(str(error))
