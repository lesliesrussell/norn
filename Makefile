CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Wpedantic

.DEFAULT_GOAL := all

nornc: build/norn-stage2
	cp $< $@

.DELETE_ON_ERROR:

build:
	mkdir -p $@

build/norn_core_macros.h: core-macros.norn | build
	python3 -c 'import pathlib, sys; print("static char norn_core_macros[] = {" + ",".join(map(str, pathlib.Path(sys.argv[1]).read_bytes())) + ",0};")' $< > $@

norn_headers = norn_runtime.h macro_runtime.h build/norn_core_macros.h

build/norn-seed: nornc.c $(norn_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -Ibuild $< $(LDFLAGS) -o $@

build/norn-seed-emitter.c: bootstrap.norn build/norn-seed
	./build/norn-seed $< > $@

build/norn-seed-emitter: build/norn-seed-emitter.c $(norn_headers)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c17 -I. -Ibuild $< $(LDFLAGS) -o $@

build/norn-stage1.s: bootstrap.norn build/norn-seed-emitter
	./build/norn-seed-emitter < $< > $@

build/norn-stage1.o: build/norn-stage1.s
	$(CC) -arch x86_64 -c $< -o $@

build/norn-stage2.o: bootstrap.norn build/norn-stage1
	NORN_CC="$(CC)" ./build/norn-stage1 $< -o $@

build/norn-stage1 build/norn-stage2: %: %.o build/norn-driver.o
	$(CC) -arch x86_64 $(LDFLAGS) $^ -o $@

build/norn-runtime.o build/norn-driver.o: native_runtime.c $(norn_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -arch x86_64 -std=c17 $(driver_flags) -Ibuild -c $< -o $@

build/norn-driver.o: driver_flags = -DNORN_COMPILER_DRIVER

.PHONY: all check check-word-abi bench clean
all: nornc build/norn-runtime.o

check: all check-word-abi
	CC="$(CC)" sh tests/check.sh

check-word-abi: all
	CC="$(CC)" sh tests/check-word-abi.sh

bench: all
	CC="$(CC)" python3 benchmarks/run.py --stage "$(or $(STAGE),Local run)"

clean:
	rm -f nornc build/norn_core_macros.h build/norn-seed build/norn-seed-emitter build/norn-seed-emitter.c \
		build/norn-stage1.s build/norn-stage1.o build/norn-stage1 \
		build/norn-stage2.o build/norn-stage2 build/norn-driver.o build/norn-runtime.o
