set shell := ["sh", "-eufc"]

export CC := env("CC", "cc")
export CPPFLAGS := env("CPPFLAGS", "")
export CFLAGS := env("CFLAGS", "-O2 -Wall -Wextra -Wpedantic")
export LDFLAGS := env("LDFLAGS", "")
export NORN_ARCH := env("NORN_ARCH", `uname -m`)
export NORN_CC := CC
export NORN_BUILD_RULES := justfile()

llvmflags := "-O3 -Wno-override-module"
link_flags := "-Wl,-dead_strip"
stage := env("STAGE", "Local run")
rebuild := "sh " + quote(justfile_directory() + "/tools/rebuild.sh")
headers := "norn_runtime.h norn_version.h macro_runtime.h worker_runtime.h build/norn_core_macros.h"
guard := "python3 " + quote(justfile_directory() + "/tools/run-guarded.py")
recipe := "just --justfile " + quote(justfile()) + " --working-directory " + quote(justfile_directory())

[private]
default:
    @just --justfile {{quote(justfile())}} --working-directory "$PWD" --list

# Build the compiler and runtime.
build:
    {{guard}} {{recipe}} _build

# Install both commands under an optional prefix and staging root.
install prefix="/usr/local" destdir="": build
    sh tools/install.sh {{quote(prefix)}} {{quote(destdir)}}

# Link the repository's Norn skill into Codex.
install-skill:
    sh tools/install-skill.sh

alias all := build
alias nornc := build

[private]
_build: _compiler _runtime

build-stage2:
    {{guard}} {{recipe}} _stage2

[private]
_config:
    @mkdir -p build
    @printf '%s\n' "$CC" "$CPPFLAGS" "$CFLAGS" "$LDFLAGS" "$NORN_ARCH" {{quote(llvmflags)}} {{quote(link_flags)}} > build/config.next
    @if cmp -s build/config.next build/config; then rm build/config.next; else mv build/config.next build/config; fi

[private]
_macros: _config
    @{{rebuild}} build/norn_core_macros.h core-macros.norn core-library.norn -- python3 -c 'from pathlib import Path; import sys; Path(sys.argv[1]).write_text("".join("static char " + name + "[] = {" + ",".join(map(str, Path(path).read_bytes())) + ",0};\n" for name, path in (("norn_core_macros", "core-macros.norn"), ("norn_core_library", "core-library.norn"))))'

[private]
_seed: _macros
    @{{rebuild}} build/norn-seed build/config nornc.c native_runtime.c {{headers}} -- "$CC" $CPPFLAGS $CFLAGS -std=c17 -Ibuild nornc.c $LDFLAGS -o

[private]
_seed_source: _seed
    @{{rebuild}} build/norn-seed-emitter.c bootstrap.norn build/norn-seed -- sh -ec './build/norn-seed bootstrap.norn > "$1"' sh

[private]
_seed_emitter: _seed_source
    @{{rebuild}} build/norn-seed-emitter build/config build/norn-seed-emitter.c native_runtime.c {{headers}} -- "$CC" $CPPFLAGS $CFLAGS -std=c17 -I. -Ibuild build/norn-seed-emitter.c $LDFLAGS -o

# The sanitized bootstrap interpreter needs the larger stack Make supplied.
[private]
_ir: _seed_emitter
    @{{rebuild}} build/norn-stage1.ll bootstrap.norn build/norn-seed-emitter -- sh -ec 'ulimit -s "$(ulimit -Hs)"; exec ./build/norn-seed-emitter < bootstrap.norn > "$1"' sh

[private]
_stage1_object: _ir
    @{{rebuild}} build/norn-stage1.o build/config build/norn-stage1.ll -- "$CC" -arch "$NORN_ARCH" {{llvmflags}} -x ir -c build/norn-stage1.ll -o

[private]
_driver: _macros
    @{{rebuild}} build/norn-driver.o build/config native_runtime.c {{headers}} -- "$CC" $CPPFLAGS $CFLAGS -arch "$NORN_ARCH" -std=c17 -DNORN_COMPILER_DRIVER -Ibuild -c native_runtime.c -o

[private]
_runtime: _macros
    @{{rebuild}} build/norn-runtime.o build/config native_runtime.c {{headers}} -- "$CC" $CPPFLAGS $CFLAGS -arch "$NORN_ARCH" -std=c17 -Ibuild -c native_runtime.c -o

[private]
_stage1: _stage1_object _driver
    @{{rebuild}} build/norn-stage1 build/config build/norn-stage1.o build/norn-driver.o -- "$CC" -arch "$NORN_ARCH" {{link_flags}} $LDFLAGS build/norn-stage1.o build/norn-driver.o -o

[private]
_stage2_object: _stage1
    @{{rebuild}} build/norn-stage2.o bootstrap.norn build/norn-stage1 -- ./build/norn-stage1 bootstrap.norn -o

[private]
_stage2: _stage2_object _driver
    @{{rebuild}} build/norn-stage2 build/config build/norn-stage2.o build/norn-driver.o -- "$CC" -arch "$NORN_ARCH" {{link_flags}} $LDFLAGS build/norn-stage2.o build/norn-driver.o -o

[private]
_compiler: _stage2
    @{{rebuild}} nornc build/norn-stage2 -- cp -p build/norn-stage2

check:
    {{guard}} --job-seconds 300 {{recipe}} _check

[private]
_check: _check-word-abi
    sh tests/check.sh
    sh tests/check-llvm.sh

check-word-abi:
    {{guard}} {{recipe}} _check-word-abi

[private]
_check-word-abi: _build
    sh tests/check-word-abi.sh

check-debug:
    {{guard}} --job-seconds 840 sh tests/check-debug.sh

bench: build
    python3 benchmarks/run.py --stage {{quote(stage)}}

bench-arena-rebuild: build
    {{guard}} python3 benchmarks/audit/arena_rebuild.py

bench-arrays: build
    {{guard}} python3 benchmarks/arrays/run.py

profile-arena-rebuild: build
    python3 -B benchmarks/audit/profile_arena.py

clean:
    rm -f nornc build/config build/config.next build/norn_core_macros.h build/norn-seed build/norn-seed-emitter build/norn-seed-emitter.c \
        build/norn-stage1.ll build/norn-stage1.o build/norn-stage1 \
        build/norn-stage2.o build/norn-stage2 build/norn-driver.o build/norn-runtime.o
