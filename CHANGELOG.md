# Changelog

## Unreleased

- Local and vendored modules support qualified and selective imports, explicit exports and re-exports, and dependency-ordered initialization.
- Locked projects verify exact package revisions and vendored contents for offline builds.
- `norn add` vendors exact Git dependencies from a configured registry or an explicit source. The source installer installs `norn` and `nornc` together.
- Running `norn` without arguments prints help. Both commands support `--version` and `-v` and report the same toolchain version.
- The Homebrew tap installs both commands through one formula, `lesliesrussell/norn/norn`.
- The repository includes a Norn workflow skill for Codex. Install it from a checkout with `just install-skill`.
- Bounded raw stream reads with `read-line`, including distinct typed results for EOF, an empty record, and an oversized line.
- Native process transport supports the separately installed [Norn Workers package](https://github.com/lesliesrussell/norn-workers).
- The worker transport can observe native child exit without discarding a buffered reply, cancel a child, and apply a caller-specified receive deadline.
- Worker pools can send bounded text frames and distinguish successful replies, application errors, and malformed requests through the external Workers package.

- The NornPy package can use Apple Accelerate for dense float64 matrix products through a checked array borrow. The runtime loads Accelerate on demand, and NornPy retains its scalar fallback.
- NornPy can use the checked Accelerate bridge for row-wise float64 softmax.
- Homogeneous fixnum and float reductions with the built-in addition or multiplication callback can call a specialized arithmetic loop. Left-to-right evaluation and checked integer overflow are preserved.
- LLVM can eliminate additional bounds checks once it sees that a fatal shape check never returns. The emitter also uses typed records for queued function entries and cleanup roots.

## 0.3.0

### Added

- IEEE 754 binary64 floats work in typed and mixed code, including arrays, lists, records, unions, closures, and generics. Arithmetic and comparisons promote integers when used with floats. Float math, integer rounding, shortest round-trip printing, and typed float parsing and streaming reads are available.
- Variadic arithmetic and comparisons, numeric predicates and helpers, and the `incf`, `decf`, `push`, `pop`, `case`, `flet`, and `prog1` forms.
- Generic proper-list operations for access, mapping, reduction, search, filtering, concatenation, and stable non-destructive sorting. The compiler infers callback signatures and specializes the list functions in use.
- Constant-time string length, byte indexing, substrings, joining, and signed 64-bit integer conversion with typed parse errors.

### Breaking changes

- `/` on two integers is a compile error. Use `(truncate a b)` for an integer quotient or `(/ (float a) b)` for IEEE floating-point division. Update old references to integer division as well.
- Numeric-looking tokens are checked in source, macro input, and data readers. Previously symbolic spellings such as `1.5`, `-0.5`, and `1e5` now denote floats. `+inf.0`, `-inf.0`, and `+nan.0` are reserved float spellings. Unsupported forms such as `1/2`, `.5`, and `.5.` are reader errors. Use vertical bars, as in `|1.5|` or `|1/2|`, to keep the symbol spelling. Names such as `1+`, `1-`, and `...` remain symbols.
- Quoted proper lists use the type expected at their use site. A homogeneous quote such as `'(1 2)` defaults to a typed list, which can change type inference and select typed operations. Use an explicit mixed-data context such as `(the list '(1 2))` when needed. Macro quotes remain mixed syntax. Accessing a missing element of a typed list with `car`, `first`, `second`, `third`, or `nth` raises an error where mixed-list access returns `nil`. Check for an empty list or an out-of-range index first.
- Strings carry a byte length and can contain embedded zero bytes, which are preserved by string operations and file I/O. File paths that contain a zero byte return an I/O error. Lengths and indices count UTF-8 bytes. Rebuild previously compiled objects for the updated runtime representation.

### Fixed

- Restored the historical two-argument mixed-list `append` call and repaired the arena rebuild and array benchmark runners.
- Reduced seed primitive resolution overhead and shortened the typed integer reader's common path.
- The test guard keeps the single-job lock and memory limits while timing each executable separately from the enclosing suite.

## 0.2.0

### Added

- Typed streaming data readers for integers, strings, and list boundaries. Input errors report the file, line, and reason.
- Sales-report and shortest-path examples that process input directly with the typed reader.
- Just build and test recipes, executable output from the compiler driver, and `nornc --version`.

### Fixed

- **Memory safety in v0.1.0.** Raw C string pointers could be mistaken for tagged, reference-counted Norn strings. Retaining or releasing such a pointer can crash the program or corrupt memory. Norn now aligns static text, copies external text into managed strings, and validates string references in debug builds.
- Checked-list conversion preserves shared typed tails beneath mixed list cells. It reports the position of an invalid nested element and releases partially converted lists.
- The C bootstrap uses stack bindings when a scope cannot create a closure. Scopes that may create a closure keep their bindings alive beyond the C frame.
- Buffered input can make progress before EOF, and compact list construction and atom scanning reduce reader allocation.

## 0.1.0

First release.
