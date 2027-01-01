---
name: norn
description: Develop and debug Norn programs, modules, and packages. Use for .norn source, nornc builds, norn.project and norn.lock files, norn add workflows, or work on the Norn compiler and its guarded tests.
---

# Norn workflow

## Select the toolchain

- On macOS, the Homebrew formula `lesliesrussell/norn/norn` installs both
  `norn` and `nornc`. Install the Xcode Command Line Tools first. The trust
  step applies on Homebrew versions that require third-party formula trust.

  ```sh
  brew tap lesliesrussell/norn
  brew trust --formula lesliesrussell/norn/norn
  brew install lesliesrussell/norn/norn
  command -v norn nornc
  norn add --help
  ```

- From the Norn source checkout, use `just build`, then invoke `./nornc` and `./tools/norn`. To install both for use from other projects, run `just install "$HOME/.local"` and add `$HOME/.local/bin` to `PATH`. The package command needs Python 3 and Git.
- Keep the compiler and its matching runtime object together. The driver locates `build/norn-runtime.o` relative to the resolved compiler executable. `NORN_RUNTIME` overrides it. Check the executable path when different builds report the same version.

## Start and run a project

For a standalone file, compile it directly. For a module project, use this layout.

```text
app/
  norn.project
  src/main.norn
  src/modules/
  tests/
  build/       # generated outputs
  norn.lock    # with external dependencies
  packages/    # vendored external dependencies
```

A minimal manifest is `(project app)`. The compiler discovers it by walking up from the **entry file's directory**. A module build needs the file path so the compiler can locate the project. The package command finds the project by walking up from the **working directory**.

For a local module, put the following in `src/modules/report.norn`.

```lisp
(export increment)
(declaim (ftype (function (fixnum) fixnum) increment))
(defun increment (n) (+ n 1))
```

In `src/main.norn`, call the exported function.

```lisp
(import (local report) :as report)
(prin1 (report:increment 41))
(terpri)
```

```sh
mkdir -p build
nornc src/main.norn -o build/app
./build/app
```

Expect `42`. Use `nornc src/main.norn -o build/app.o` for a Mach-O object, or `nornc src/main.norn > build/app.ll` to inspect LLVM IR. An executable can consume data via ordinary shell redirection. `NORN_CC` selects the Clang driver and `NORN_ARCH` selects the target architecture.

## Write and debug Norn code

- Use `declaim` with `ftype` for concrete function signatures. For a parameter or lexical binding use `declare` with `type`. Guard mixed `sexp` inputs before using them as typed values. Keep types and ownership explicit at function boundaries.
- Use `let*` for sequential bindings, `funcall` for a callable value, and `#'name` for a named function. Argument evaluation is left to right. Lists and strings are immutable. Arrays are owned resources. Check the language coverage before assuming a Common Lisp form or keyword is available.
- Quoted homogeneous lists can become typed lists. Accessing a missing typed element raises an error. Check for absence first. String lengths, slices, and indices count UTF-8 bytes. Integer division uses `truncate`. IEEE floating-point division requires a float operand.
- Use `try` to propagate a typed failure and `handle` to match the failure cases of a function declared with `:fails`. Check the declaration and call site when a value is inferred as mixed data or a failure union does not match.
- For raw line input, call `(read-line (mut stream) max-bytes)`. Match
  `(some (var text))` or `(none)` after handling the typed `data-error`.
  Use a nonnegative limit appropriate to the data. The reader drops LF,
  preserves CR and other bytes, and drains oversized lines before reporting
  the failure so the caller can continue with the next record.
- Start diagnostics at the reported file and line. Inspect the imported module's `export` form for visibility errors and check the alias at the call site. Imported macro evaluation errors can include both the use and definition locations. Reduce failures to a short fixture and verify the expected output or error.

For language syntax and differences from Common Lisp, see [LISP-COVERAGE.md](../../LISP-COVERAGE.md). Use [DESIGN.md](../../DESIGN.md) for type, ownership, representation, and runtime rules. The [data-processing examples](../../examples/README.md) demonstrate commands, sample inputs, and typed readers.

## Compose modules and packages

- A local module lives in its owner's `src/modules/`. In a vendored library, `(local helper)` resolves inside that library. An external path `(standard formats json)` resolves to `packages/standard/libraries/formats/src/modules/json.norn`.
- Use `(import (local report) :as report)` for qualified calls, or `(import (local report) :only (increment))` to bind selected names directly. Group external modules as `(import (standard formats) (json :as json) (json-lint :only (lint)))`. Explicit public shortcuts support `(import standard:json :as json)`. Aliases are local to the importer. Import collisions are compile errors.
- Export names explicitly. Constructors, case tags, readers, and predicates each need an export if public. Re-export with `(export (report:increment :as advance))`. Re-exports retain nominal type and global binding identity. A macro's literal references can resolve in its defining module, while passed expressions retain caller scope.
- For a package, put `norn.project` and `libraries/<library>/src/modules/<module>.norn` at the package root. Publish stable short names in the manifest, for example `(package standard (version "0.4.0") (public-modules (json (formats json))))`. The exact-version Git workflow expects the corresponding `v0.4.0` tag.

- Use the external NornPy package for dense float64 matrix operations.
  Import `nornpy:tensor` and keep output arrays exclusively borrowed
  for `matmul-into`. The accelerated checkout needs a matching compiler
  and runtime. `NORN_DISABLE_ACCELERATE=1` exercises the scalar fallback.

For a numeric list fold, use `(reduce #'+ items :initial-value 0)`
or the multiplication equivalent. With a homogeneous fixnum or float
list and a matching accumulator, Norn can specialize the built-in
callback. The fold preserves input order and integer overflow checks.

## Add dependencies and verify offline builds

Use either a configured local registry or an explicit Git source. For a registry, declare `(registry "norn.registry")` inside the project's manifest. The registry path is relative to the manifest. Relative Git source paths in the index are relative to the registry file.

```lisp
(registry
  (format 1)
  (packages
    (standard :version "0.4.0" :source (git "https://example.org/standard.git"))))
```

Replace the illustrative Git URL and version with a real package release.

```sh
norn add standard:json
# Or use an explicit Git source with its exact release version.
norn add standard:json --source /path/to/standard --version 0.4.0
```

Use the printed import in the relevant source file. Review and commit the updated `norn.project`, `norn.lock`, and `packages/` together. Existing pins take precedence over registry recommendations. The compiler checks the declared graph and vendored bytes offline. It never downloads dependencies or updates a lock. If verification fails, identify the stale manifest, lock, or changed file and restore the intended matching set. Version ranges, remote registries, and upgrades are outside the current workflow.

For a reproducibility check, start from a fresh checkout of the committed consumer, make the configured registry and upstream repositories unavailable in the test environment, compile the entry file, and compare the executable's output with the expected result. See [MODULES-DESIGN.md](../../MODULES-DESIGN.md) for the complete manifest, lock, registry, imports, and exports syntax.

## Work on Norn itself

- Read [AGENTS.md](../../AGENTS.md) before running builds or changing the compiler. Use the repository's guard and keep one Norn build or suite active across all checkouts. When the guard stops a job, report the reason and largest process before starting another job.
- Run a focused regression exercising the normal compiler or package command. For a change that needs the full checks, run `just check` and then `just check-debug` sequentially. Report peak job RSS. The debug suite bootstraps in a clean tree and exercises the C runtime under sanitizers.
- Follow the existing bootstrap and runtime implementation for language changes. Keep compiler support and developer tooling scoped to the request. For package workflow tests start with [tests/package-add.py](../../tests/package-add.py) and the module and lock fixtures in [tests/check.sh](../../tests/check.sh).
- For a release, follow the approval and clean-checkout rules in `AGENTS.md`. Confirm the version and changelog agree, test the exact commit, and wait for explicit tagging approval. Update the Homebrew formula from the approved tag. Pin development snapshots to an exact tested commit and give them distinct package versions.
