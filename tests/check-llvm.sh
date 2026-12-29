#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
export NORN_CC="${CC:-cc}"

for arch in arm64 x86_64; do
    export NORN_ARCH="$arch"
    "$NORN_CC" -arch "$arch" -O3 -std=c17 ${CPPFLAGS:-} -Ibuild -c native_runtime.c -o "$tmp/runtime.o"
    for fixture in tail-calls callback-abi typed-closure rest-parameters sexp-widening owned-arrays aggregates effects borrowed-stress; do
        ./nornc "tests/$fixture.norn" -o "$tmp/program.o"
        file "$tmp/program.o" | grep -F "Mach-O 64-bit object $arch" >/dev/null
        "$NORN_CC" -arch "$arch" "$tmp/program.o" "$tmp/runtime.o" -o "$tmp/program"
        if [ "$fixture" = owned-arrays ]; then
            printf '%s\n' '"dynamic"' | (ulimit -s 256; "$tmp/program") > "$tmp/actual"
        elif [ "$fixture" = effects ]; then
            printf 'standard I/O\n' | (ulimit -s 256; ulimit -n 32; "$tmp/program" "$tmp/effects.txt") > "$tmp/actual"
        else
            (ulimit -s 256; "$tmp/program") > "$tmp/actual"
        fi
        case "$fixture" in
            tail-calls) printf '%s\n' '(100000000 t 42 (50000) 42 (10 48))' ;;
            callback-abi) printf '%s\n' '(42 0 42)' ;;
            typed-closure) printf '%s\n' '(42 42)' ;;
            rest-parameters) printf '%s\n' 86 42 ;;
            aggregates) cat tests/aggregates.expected ;;
            effects) cat tests/effects.expected ;;
            borrowed-stress) cat tests/borrowed-stress.expected ;;
            owned-arrays) printf '%s\n' 10 9 '"dynamic"' -9223372036854775808 9 5 100000 ;;
            sexp-widening) printf '%s\n' '42' '(1 2)' '(1 a nil)' '9' '(1 t a "s" nil)' '(3 4)' '(5 b)' '(c)' '(7 8)' ;;
        esac > "$tmp/expected"
        cmp "$tmp/expected" "$tmp/actual"
    done
    ./nornc bootstrap.norn -o "$tmp/compiler.o"
    "$NORN_CC" -arch "$arch" -O3 -std=c17 ${CPPFLAGS:-} -Ibuild -DNORN_COMPILER_DRIVER \
        -c native_runtime.c -o "$tmp/driver.o"
    "$NORN_CC" -arch "$arch" "$tmp/compiler.o" "$tmp/driver.o" -o "$tmp/compiler"
    "$tmp/compiler" bootstrap.norn -o "$tmp/rebuilt.o"
    cmp "$tmp/compiler.o" "$tmp/rebuilt.o"
done

./nornc tests/callback-abi.norn > "$tmp/callback.ll"
grep -F 'musttail call tailcc' "$tmp/callback.ll" >/dev/null
grep -F 'call { i64, i1 } @llvm.ssub.with.overflow.i64' "$tmp/callback.ll" >/dev/null

printf '%s\n' 'LLVM typed and indirect-tail-call checks passed on arm64 and x86_64.'
