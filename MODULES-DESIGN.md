# Norn modules, libraries, and packages

Use the [Homebrew install](README.md#install-with-homebrew) or build from
source for the workflow below. A project can import and call
functions from local modules using a qualifier
or `:only`. Modules can declare function types with `declaim` and `ftype`.
Each imported module initializes once before its importers. Local functions
and macros can be explicitly exported. A literal function or macro reference
introduced by expansion resolves in its source module. A caller expression
passed through expansion keeps its original scope. Errors during evaluation
of an imported macro show the call and definition locations. Forms retain
their source locations through later type checking. Records, unions, union
cases, and callable names can be re-exported without changing their identities.
This includes parameterized aggregates. A case used in a `match` or
`handle` pattern resolves through the same visibility rules as other imports.
Exporting a union does not export its cases. Constructors, readers, predicates,
and copy operations each need their own export. Module globals declared
with `defvar` or `defparameter` are private by default. Exported globals can
be read and assigned through qualified or selective imports and re-exports.
Aliases share the defining binding. Local lexical variables shadow
unqualified imports. External imports build from a verified on-disk lock,
including short public names, grouped imports, and transitive dependencies.
The checkout's `tools/norn add` command can use a local registry or an
explicit Git source to vendor an exact release and generate its lockfile.

NornPy is an example of a separate package with a public Norn API and a
narrow internal runtime dependency. Projects import `nornpy:tensor`
after vendoring it. Its Accelerate-enabled checkout requires a compiler
and runtime with the native matrix primitive. See the
[bridge design](DESIGN.md#native-float64-matrix-multiplication).

## Project layout

```text
my-project/
  norn.project
  norn.lock
  src/
    main.norn
    modules/
      report.norn
  tests/
  packages/
    standard/
      libraries/
        formats/
          src/
            modules/
              json.norn
              json-lint.norn
    thornton/
      libraries/
        json/
          src/
            modules/
              json.norn
  build/
```

A module is a source file with a namespace and an explicit public interface.
A library groups modules. A package distributes libraries under one dependency
name. A consumer puts a dependency, including a vendored dependency, under
`packages/`. The consuming project's source stays under `src/`, and local
modules stay under `src/modules/`. Generated files belong under `build/`.
This layout applies to Norn projects that use modules.

An external module path names a package, library, and module, in that order.
`(standard formats json)` maps to
`packages/standard/libraries/formats/src/modules/json.norn`, relative to the
project root. Neither the current directory nor a global module search path
can change that mapping. The loader rejects duplicate module paths and reports
the expected file when a path cannot be resolved.

A package may explicitly publish a shorter path such as `standard:json`.
That mapping is part of its public interface. The loader never searches a
package's libraries for a module with the right short name.

## Project root, manifest, and lockfile

`norn.project` is the manifest. It contains declarative Lisp data:

```lisp
(project my-project
  (dependencies standard thornton))
```

For a file input, `nornc` looks for the nearest `norn.project` starting at
the entry file's directory and walking upward. The directory containing
that file is the project root. External imports resolve under its
`packages/` directory, and a package must be declared before the project
can import it. A vendored directory alone does not declare a dependency.
The manifest declares direct dependencies, their sources, and acceptable
versions. A package may also declare its public short module paths in its
manifest. A dependency's manifest declares what that dependency needs.
The root project's `norn.lock` records the complete graph used by the build,
including transitive dependencies. Each resolved package has an exact source
identity and a content digest. Both files are committed. Package tooling
updates the lockfile through an explicit operation.

`nornc` checks the manifest and lockfile against the dependency tree under
`packages/`. It reports a missing package, a stale lockfile, or content
that differs from the locked digest. Compilation never fetches packages,
selects versions, evaluates manifest code, or rewrites the lockfile.
The first implementation can use checked-in dependencies and a lockfile
without a registry. Standalone files without module declarations still
compile without a project file.

### Example with a locked dependency

An application declares a version and source in `norn.project`:

```lisp
(project report
  (dependencies
    (standard :version "0.4.0"
              :source (git "https://example.org/standard.git"))))
```

The dependency publishes a short module path in
`packages/standard/norn.project`:

```lisp
(package standard
  (version "0.4.0")
  (public-modules
    (json (formats json))))
```

The build resolves `(import standard:json :as json)` through that mapping
to `packages/standard/libraries/formats/src/modules/json.norn`. The public
name remains stable if the provider changes the mapped path.

The application's `norn.lock` records the exact revision and the digest
of the vendored contents:

```lisp
(lock
  (format 1)
  (packages
    (standard
      :version "0.4.0"
      :source (git "https://example.org/standard.git"
                   :commit "<full commit ID>")
      :digest (sha256 "<vendored content digest>")
      :dependencies ())))
```

Resolve one version per dependency name in a project. If two constraints
cannot both be satisfied, report both dependency chains. Each resolved name
maps to one directory under `packages/`.

### Vendored content digest

Format 1 verifies a SHA-256 digest of the vendored package tree. Traverse
directories depth-first with each directory's entries sorted by filename
bytes. For each regular file, feed its relative path, a zero byte, its
decimal byte length, a zero byte, and its contents into the digest.
Directory entries themselves contribute no bytes. This includes the package
manifest and all regular files under the vendored package root. Symbolic
links and special files are rejected.

The first implementation checks exact version strings, matching Git source
URLs, and full lowercase 40-digit revision IDs. The revision identifies
upstream provenance. The digest checks what is actually vendored. When an
external module is requested, the compiler verifies the full locked graph
from the root manifest before expanding any imported code. A vendored library
can name sibling libraries in its own package and can import packages
listed as dependencies in its package manifest.

### Adding a dependency

Run `norn` from the project or one of its subdirectories. The
[checkout installer](README.md#install-from-a-checkout) installs it alongside
`nornc`. You can also invoke `tools/norn` directly from the checkout.
This command adds the package that publishes `standard:json`.

```sh
norn add standard:json \
  --source https://example.org/standard.git --version 0.4.0
```

The command fetches the Git tag `v0.4.0`, verifies that the manifest names
the expected release and publishes `json`, and resolves its exact-version
dependencies. The source can also be a local Git repository. Any local
source specified by a package manifest must be an absolute path.
Existing pins are verified against the vendored trees and kept even if an
upstream tag has moved. A conflicting requirement reports the chains that
brought it in.

The command stages downloads, manifest edits, and the updated lockfile
inside the project. Resolution failures leave the project intact, and a
publication error rolls back the changes already applied. Existing
manifest comments and source code are preserved. After success the command
prints `(import standard:json :as json)`. The root manifest, lockfile, and
vendored files can then be committed for an offline build.

### Registry lookup

Configure a registry file in the root manifest.

```lisp
(project report
  (registry "norn.registry"))
```

A registry maps package names to Git sources and recommended exact releases.

```lisp
(registry
  (format 1)
  (packages
    (standard :version "0.4.0"
              :source (git "https://example.org/standard.git"))))
```

Then run `norn add standard:json` from the project. The registry path is relative to
`norn.project`. Relative Git source paths in registry entries are relative
to the registry file.

An existing pin takes precedence over the registry's recommendation. A
locked package can be used or promoted to a direct dependency even when
the registry is unavailable. The compiler uses the resulting manifest,
lockfile, and vendored tree for builds. The registry is used by `norn add`
when selecting a new package. To select a source and release explicitly,
supply both `--source` and `--version`. Version ranges, remote registry
fetching, and dependency upgrades remain separate features.

## Imports and exports

The grouped form names a library and lists the modules to import from it.

```lisp
(import (standard formats)
  (json :as std-json)
  (json-lint :only (lint)))

(import (thornton json)
  (json :as json))
```

`std-json:parse` and `json:parse` refer to different definitions. `lint`
is available unqualified. A bare module clause such as `(json-encode)`
introduces its own name as a qualifier. An alias only changes lookup within
the importing module. The single-module shorthand
`(import (thornton json json) :as json)` uses the same resolution rules.
Names in `:only` are syntax and need no quotes.

```lisp
(import (local report) :as report)
```

`local` is a reserved qualifier. In the project it resolves to
`src/modules/report.norn`. Inside a vendored library it resolves to that
library's own `src/modules/report.norn`. A library's local lookup does not
fall back to the application's source.

A module's definitions are private by default. Its `export` form declares
the public names:

```lisp
(import (local csv) :as csv)

(export render report
        (csv:encode :as encode-csv))
```

Bare names in `export` name definitions in this module. A qualified entry
can re-export a name that its defining module already exposes. It uses
`:as` to give that definition a public name in the re-exporting module.
A re-export preserves the defining identity, including for nominal types.
There are no wildcard exports. An imported name must be public. A collision between imports reports both origins.
Import order does not break ties. A package's available dependencies do not
automatically enter a module's scope.

## First compiler implementation

- Load the reachable module graph from the entry file before ordinary macro
  expansion. Read each module once, retain its file and line information,
  and diagnose a cycle with the complete import chain.
- Resolve top-level function, variable, type, and macro references in their
  module scopes. Pass resolved identities into the existing type checker and
  code generator. Keep lexical scope and quoted data semantics.
- Make exported macros available during expansion. References introduced by a
  macro to its library helpers must resolve in that library. Imported
  nominal types must keep their defining identities across imports.
- Initialize each dependency once before its importers. Preserve source order
  within each module. The proposed tie-breaker for independent dependencies
  is their first appearance in the import declarations.
- Compile the resolved program as a whole using the existing LLVM pipeline.
  Preserve the existing single-file driver behavior for inputs without
  module declarations.

The first acceptance program imports both JSON modules in the example and
uses an exported macro, nominal type, and function. Test that importing a
private helper fails and that a public macro can still emit a call to its
own private helper. Cover aliases, selective and qualified access,
collisions, file and line diagnostics, repeated imports, initialization
order, re-exported type identity, and the single-file workflow. Verify
that a vendored library resolves its own local modules, that undeclared
dependencies fail even if present on disk, and that changing the working
directory does not change the project root. Cover a valid locked dependency
graph, stale manifests, missing packages, and content digest mismatches.
Run the regular and sanitizer suites serially before merging changes to
the compiler or package tools.

## Questions to settle in the design

- The version range grammar and remote registry discovery.
- The declaration and lockfile behavior for explicit local overrides.

A binary library ABI, registry protocol, and automatic dependency fetching
are outside the first compiler implementation. The first milestone should
work with locked dependencies already present under `packages/`.
