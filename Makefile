# Lithos — Linux Build Wrapper Makefile
# Forwards cleanly into the CMake build for lithos/

BUILD_DIR   ?= build/release
DEBUG_DIR   ?= build/debug
ASAN_DIR    ?= build/asan
FETCH_DIR   ?= build/fetch-sdl3
WIN_DIR     ?= build/win-mingw
PREFIX      ?= /usr/local
GENERATOR   ?= $(shell command -v ninja >/dev/null 2>&1 && echo Ninja || echo "Unix Makefiles")
JOBS        ?= $(shell nproc 2>/dev/null || echo 4)

.PHONY: all release debug asan fetch-sdl3 win-mingw run run-debug run-fetch install clean help

all: release

release:
	cmake -S . -B "$(BUILD_DIR)" -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Release
	cmake --build "$(BUILD_DIR)" -j"$(JOBS)"

debug:
	cmake -S . -B "$(DEBUG_DIR)" -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Debug
	cmake --build "$(DEBUG_DIR)" -j"$(JOBS)"

asan:
	cmake -S . -B "$(ASAN_DIR)" -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Debug -DLITHOS_ENABLE_ASAN=ON
	cmake --build "$(ASAN_DIR)" -j"$(JOBS)"

fetch-sdl3:
	cmake -S . -B "$(FETCH_DIR)" -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Release -DLITHOS_FETCH_SDL3=ON
	cmake --build "$(FETCH_DIR)" -j"$(JOBS)"

win-mingw:
	cmake -S . -B "$(WIN_DIR)" -G "$(GENERATOR)" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DLITHOS_FETCH_SDL3=ON
	cmake --build "$(WIN_DIR)" -j"$(JOBS)"

run: release
	"$(BUILD_DIR)/lithos/lithos"

run-debug: debug
	"$(DEBUG_DIR)/lithos/lithos"

run-fetch: fetch-sdl3
	"$(FETCH_DIR)/lithos/lithos"

install: release
	cmake --install "$(BUILD_DIR)" --prefix "$(PREFIX)"

clean:
	rm -rf build

help:
	@echo "Lithos Makefile targets:"
	@echo "  make / make release   Build optimized Release binary (system SDL3)"
	@echo "  make debug            Build Debug binary with symbols"
	@echo "  make asan             Build Debug binary with ASan + UBSan"
	@echo "  make fetch-sdl3       Build Release and auto-fetch SDL3 from GitHub"
	@echo "  make win-mingw        Cross-compile Windows x64 lithos.exe via MinGW-w64"
	@echo "  make run              Build (if needed) and launch Lithos"
	@echo "  make run-debug        Build and launch Debug build"
	@echo "  make run-fetch        Build (fetching SDL3) and launch Lithos"
	@echo "  make install          Install binary and SPIR-V shaders (PREFIX=/usr/local)"
	@echo "  make clean            Remove build directory"
