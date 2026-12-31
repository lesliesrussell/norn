#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Build the seed and both native generations with debug counts in a clean tree.
tar -C "$root" -cf - justfile tools nornc.c bootstrap.norn native_runtime.c norn_runtime.h norn_version.h \
    macro_runtime.h worker_runtime.h core-macros.norn core-library.norn tests examples benchmarks | tar -C "$tmp" -xf -

export NORN_SANITIZER_CC="${CC:-cc}"
export NORN_SANITIZER_WRAPPER="$tmp/sanitizer-cc"
cat > "$NORN_SANITIZER_WRAPPER" <<'WRAPPER'
#!/bin/sh
previous=
for argument do
    # The generated LLVM IR does not carry sanitizer attributes. Keep its
    # object generation deterministic while instrumenting C code and links.
    if [ "$previous" = -x ] && [ "$argument" = ir ]; then
        exec "$NORN_SANITIZER_CC" "$@"
    fi
    previous=$argument
done
exec "$NORN_SANITIZER_CC" -fsanitize=address,undefined "$@"
WRAPPER
chmod +x "$NORN_SANITIZER_WRAPPER"
just --working-directory "$tmp" --justfile "$tmp/justfile" \
    CC="$NORN_SANITIZER_WRAPPER" CPPFLAGS=-DNORN_RC_DEBUG \
    CFLAGS='-O1 -g -Wall -Wextra -Wpedantic' _check
