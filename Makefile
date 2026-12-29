CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic
NORN_ARCH ?= $(shell uname -m)
LLVMFLAGS = -O3 -Wno-override-module

.DEFAULT_GOAL := all

nornc: build/norn-stage2
	cp $< $@

.DELETE_ON_ERROR:

build:
	mkdir -p $@

build/norn_core_macros.h: core-macros.norn | build
	python3 -c 'import pathlib, sys; print("static char norn_core_macros[] = {" + ",".join(map(str, pathlib.Path(sys.argv[1]).read_bytes())) + ",0};")' $< > $@

norn_headers = norn_runtime.h macro_runtime.h build/norn_core_macros.h

build/norn-seed: nornc.c native_runtime.c $(norn_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Ibuild $< $(LDFLAGS) -o $@

build/norn-seed-emitter.c: bootstrap.norn build/norn-seed
	./build/norn-seed $< > $@

build/norn-seed-emitter: build/norn-seed-emitter.c native_runtime.c $(norn_headers)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -I. -Ibuild $< $(LDFLAGS) -o $@

build/norn-stage1.ll: bootstrap.norn build/norn-seed-emitter
	./build/norn-seed-emitter < $< > $@

build/norn-stage1.o: build/norn-stage1.ll
	$(CC) -arch $(NORN_ARCH) $(LLVMFLAGS) -x ir -c $< -o $@

build/norn-stage2.o: bootstrap.norn build/norn-stage1
	NORN_CC="$(CC)" NORN_ARCH="$(NORN_ARCH)" ./build/norn-stage1 $< -o $@

build/norn-stage1 build/norn-stage2: %: %.o build/norn-driver.o
	$(CC) -arch $(NORN_ARCH) -Wl,-dead_strip $(LDFLAGS) $^ -o $@

build/norn-runtime.o build/norn-driver.o: native_runtime.c $(norn_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -arch $(NORN_ARCH) -std=c17 $(driver_flags) -Ibuild -c $< -o $@

build/norn-driver.o: driver_flags = -DNORN_COMPILER_DRIVER

.PHONY: all check check-word-abi check-debug bench bench-arena-rebuild profile-arena-rebuild clean
all: nornc build/norn-runtime.o

check: all check-word-abi
	CC="$(CC)" NORN_ARCH="$(NORN_ARCH)" sh tests/check.sh
	CC="$(CC)" CPPFLAGS="$(CPPFLAGS)" sh tests/check-llvm.sh

check-word-abi: all
	CC="$(CC)" NORN_ARCH="$(NORN_ARCH)" sh tests/check-word-abi.sh

check-debug:
	CC="$(CC)" sh tests/check-debug.sh

bench: all
	CC="$(CC)" python3 benchmarks/run.py --stage "$(or $(STAGE),Local run)"

bench-arena-rebuild: all
	CC="$(CC)" NORN_CC="$(CC)" NORN_ARCH="$(NORN_ARCH)" python3 benchmarks/audit/arena_rebuild.py

profile-arena-rebuild: all
	CC="$(CC)" NORN_CC="$(CC)" NORN_ARCH="$(NORN_ARCH)" python3 -B benchmarks/audit/profile_arena.py

clean:
	rm -f nornc build/norn_core_macros.h build/norn-seed build/norn-seed-emitter build/norn-seed-emitter.c \
		build/norn-stage1.ll build/norn-stage1.o build/norn-stage1 \
		build/norn-stage2.o build/norn-stage2 build/norn-driver.o build/norn-runtime.o
