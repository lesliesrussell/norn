#!/bin/sh
set -eu

prefix=$1
destdir=$2

case "$prefix" in
    /*) ;;
    *) echo 'install: prefix must be an absolute path' >&2; exit 1 ;;
esac
case "$destdir" in
    ''|/*) ;;
    *) echo 'install: staging root must be an absolute path' >&2; exit 1 ;;
esac

bin="$destdir$prefix/bin"
libexec="$destdir$prefix/libexec/norn"

for command in norn nornc; do
    link="$bin/$command"
    target="../libexec/norn/$command"
    if [ -L "$link" ]; then
        if [ "$(readlink "$link")" = "$target" ]; then
            continue
        fi
    elif [ ! -e "$link" ]; then
        continue
    fi
    echo "install: refusing to replace $link" >&2
    exit 1
done

install -d "$bin" "$libexec/build"
install -m 755 nornc tools/norn "$libexec/"
install -m 644 tools/package_digest.py norn_version.h "$libexec/"
install -m 644 build/norn-runtime.o "$libexec/build/"
for command in norn nornc; do
    if [ ! -L "$bin/$command" ]; then
        ln -s "../libexec/norn/$command" "$bin/$command"
    fi
done
