# Changelog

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
