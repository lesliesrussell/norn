#!/bin/sh
# Run a build step only when an input changed. Pass the temporary output
# pathname as the last argument, with the same basename as the final output.
set -eu

output=$1
shift
stale=0
if [ ! -f "$output" ] || [ "$0" -nt "$output" ] || [ "$NORN_BUILD_RULES" -nt "$output" ]; then
    stale=1
fi
while [ "$1" != -- ]; do
    if [ ! -e "$1" ] || [ "$1" -nt "$output" ]; then
        stale=1
    fi
    shift
done
shift
[ "$stale" -eq 1 ] || exit 0

printf 'Building %s\n' "$output" >&2

temporary=$(mktemp -d "$output.tmp.XXXXXX")
trap 'rm -rf "$temporary"' EXIT
result="$temporary/${output##*/}"
"$@" "$result"
mv -f "$result" "$output"
