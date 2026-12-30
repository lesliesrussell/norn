# Norn modules, libraries, and packages

This proposal describes a feature under design. The released compiler still
accepts a single source file.

## Project layout

```text
my-project/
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

An import must refer to an exported name. A module's definitions are private
by default. Explicit re-exports can preserve an interface when its
implementation moves. A collision between imports reports both origins.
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
order, and the single-file workflow. Run the regular and sanitizer suites
serially before merging `feature/modules`.

## Questions to settle in the design

- The spelling of local imports and the export and re-export forms.
- How projects identify their root and declare available dependencies.
- The exact representation of public short module paths in the package
  interface.

A binary library ABI, registry protocol, and automatic dependency fetching
are outside the first compiler implementation. The first milestone should
work with dependencies already present under `packages/`.
