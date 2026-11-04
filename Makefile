# Lua++ — convenience wrapper around CMake.
# `make` alone does a full Release build into ./build, mirroring most
# people's muscle memory; everything else proxies to CMake/CTest.

BUILD_DIR  ?= build
BUILD_TYPE ?= Release
JOBS       ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

.PHONY: all build configure test examples bench clean distclean \
        debug install run repl luajit luajit-rebuild help

all: build

## Make luajit/src/libluajit.a (the library CMake and the tests link) one that
## works on THIS machine: use luajit/lib/<platform>/libluajit.a if there is one,
## otherwise build it from the vendored LuaJIT source (first run on a platform),
## and refuse early, with the reason, if it still can't be linked here.
## See luajit/ensure-lib.sh and luajit/lib/README.md.
luajit:
	@sh luajit/ensure-lib.sh "$(CC)"

## Rebuild the LuaJIT library for THIS machine from the vendored source
luajit-rebuild:
	@sh luajit/build-lib.sh --force --cc "$(CC)"
	@sh luajit/ensure-lib.sh "$(CC)"

## Configure CMake build directory
configure: luajit
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=$(BUILD_TYPE)

## Build the project (configures automatically if needed)
build: configure
	cmake --build $(BUILD_DIR) -j$(JOBS)
	@echo ""
	@echo "==> Binaries: $(BUILD_DIR)/lua++  $(BUILD_DIR)/lppdb"

## Debug build with ASan/UBSan
debug:
	$(MAKE) BUILD_TYPE=Debug BUILD_DIR=build-debug build

## Run the full test suite
test: build
	cd $(BUILD_DIR) && ctest --output-on-failure -j$(JOBS)

## Run every program in examples/ on the built binaries and check its output
examples: build
	tests/integration/run_examples.sh $(BUILD_DIR)/lua++ $(BUILD_DIR)/lppdb

## Run benchmarks
bench:
	cmake -S . -B $(BUILD_DIR) -DCMAKE_BUILD_TYPE=Release -DLUAPP_BUILD_BENCHMARKS=ON
	cmake --build $(BUILD_DIR) -j$(JOBS) --target benchmarks
	$(BUILD_DIR)/benchmarks/luapp_bench

## Install to system (default /usr/local)
install: build
	cmake --install $(BUILD_DIR)

## Run a one-off script: make run FILE=examples/hello_world.lpp
run: build
	$(BUILD_DIR)/lua++ $(FILE)

## Start the REPL
repl: build
	$(BUILD_DIR)/lua++

clean:
	cmake --build $(BUILD_DIR) --target clean 2>/dev/null || true

distclean:
	rm -rf $(BUILD_DIR) build-debug

help:
	@echo "Lua++ build targets:"
	@echo "  make            — Release build (default)"
	@echo "  make debug      — Debug build with sanitizers"
	@echo "  make test       — Build and run full test suite"
	@echo "  make examples   — Run every program in examples/ and check its output"
	@echo "  make bench      — Build and run benchmarks"
	@echo "  make run FILE=x.lpp — Run a .lpp script"
	@echo "  make repl       — Start the interactive REPL"
	@echo "  make install    — Install lua++ and lppdb system-wide"
	@echo "  make luajit-rebuild — Rebuild the LuaJIT library for this machine"
	@echo "  make distclean  — Remove all build directories"
