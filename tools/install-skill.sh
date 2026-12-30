#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
source="$root/skills/norn"
destination="${CODEX_HOME:-$HOME/.codex}/skills/norn"

if [ -L "$destination" ] && [ "$(readlink "$destination")" = "$source" ]; then
    printf 'Norn skill already installed at %s\n' "$destination"
    exit 0
fi
if [ -e "$destination" ] || [ -L "$destination" ]; then
    printf 'install-skill: refusing to replace %s\n' "$destination" >&2
    exit 1
fi

mkdir -p "$(dirname -- "$destination")"
ln -s "$source" "$destination"
printf 'Installed Norn skill at %s\n' "$destination"
