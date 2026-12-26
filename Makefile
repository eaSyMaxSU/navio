CC       ?= cc
CFLAGS    = -Wall -Wextra -Wpedantic -Werror -std=gnu11 -O3 -flto
CFLAGS   += -D_GNU_SOURCE
CFLAGS   += -MMD -MP
LDFLAGS   = -pthread
DOCKER    ?= docker
STRIP     ?= strip

SRC_DIR    = src
BUILD_DIR  = build_macos_arm64
TEST_DIR   = tests
BUILD_TSAN = build_tsan
FUZZ_DIR   = fuzz
BUILD_FUZZ = build_fuzz
BUILD_LINUX_X86_64 = build_linux_x86_64
BLOOD_DIR = build/blood-0.0.23-$(shell uname -s)-$(shell uname -m)
BLOOD = $(BLOOD_DIR)/blood
BLOOD_SRCS = $(wildcard *.blood) package.lock
LINUX_BIN = $(BUILD_LINUX_X86_64)/navio
MAC_BIN = build/navio_macos_arm64

SRCS      = $(wildcard $(SRC_DIR)/*.c)
OBJS      = $(SRCS:$(SRC_DIR)/%.c=$(BUILD_DIR)/%.o)
DEPS      = $(OBJS:.o=.d)
TARGET    = navio
VALGRIND_IMAGE = navio-valgrind
LINUX_IMAGE = navio-linux-x86_64

# Test sources
TEST_SRCS = $(wildcard $(TEST_DIR)/test_*.c)
TEST_BINS = $(TEST_SRCS:$(TEST_DIR)/%.c=$(BUILD_DIR)/%)

# Fuzz sources (built only on demand; uses clang/libFuzzer)
FUZZ_SRCS = $(wildcard $(FUZZ_DIR)/*.c)
FUZZ_BINS = $(FUZZ_SRCS:$(FUZZ_DIR)/fuzz_%.c=$(BUILD_FUZZ)/fuzz_%)

.PHONY: all clean test test-valgrind test-tsan test-all release \
        check-docker linux-x86_64 linux-c macos-arm64 compat-rocky9 test-linux-compat \
        test-blood test-blood-tsan bench-blood \
        compile_commands.json fuzz

all: $(BUILD_DIR)/$(TARGET)

$(BUILD_DIR)/$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# --- Testing ---

test: $(BUILD_DIR)/$(TARGET) $(TEST_BINS)
	@for t in $(TEST_BINS); do echo "=== Running $$t ==="; $$t || exit 1; done
	@echo "=== Running $(TEST_DIR)/test_cli.sh ==="
	@sh $(TEST_DIR)/test_cli.sh "$(BUILD_DIR)/$(TARGET)"
	@echo "=== Running $(TEST_DIR)/test_shell.sh ==="
	@sh $(TEST_DIR)/test_shell.sh

# Each test binary links with all src objects except main.o
$(BUILD_DIR)/test_%: $(TEST_DIR)/test_%.c $(filter-out $(BUILD_DIR)/main.o, $(OBJS)) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $< $(filter-out $(BUILD_DIR)/main.o, $(OBJS)) $(LDFLAGS)

# Docker Desktop on macOS, or Docker Engine on Linux.
check-docker:
	@command -v $(DOCKER) >/dev/null 2>&1 || { \
		echo "navio: $(DOCKER) not found. Install Docker or set DOCKER=/path/to/docker."; \
		exit 127; \
	}
	@$(DOCKER) info >/dev/null 2>&1 || { \
		echo "navio: Docker is not ready. Start Docker Desktop on macOS or the Docker daemon on Linux."; \
		exit 127; \
	}

# Valgrind leak check in a native-architecture Linux Docker container.
test-valgrind: check-docker
	$(DOCKER) build --file Dockerfile.valgrind \
		--tag $(VALGRIND_IMAGE) .
	@echo "Valgrind: all checks passed"

# ThreadSanitizer build of unit tests.
test-tsan:
	mkdir -p $(BUILD_TSAN)
	$(MAKE) BUILD_DIR=$(BUILD_TSAN) \
		CFLAGS="-Wall -Wextra -Wpedantic -std=gnu11 -g -O1 -D_GNU_SOURCE -fsanitize=thread -fno-omit-frame-pointer" \
		LDFLAGS="-pthread -fsanitize=thread" \
		test

# Run everything: unit tests + valgrind
test-all: test test-valgrind
	@echo "All tests passed"

# --- Fuzzing (clang + libFuzzer) ---
# Run with:  make fuzz && ./build_fuzz/fuzz_fuzzy -max_total_time=60
fuzz: $(FUZZ_BINS)

$(BUILD_FUZZ):
	mkdir -p $(BUILD_FUZZ)

$(BUILD_FUZZ)/fuzz_%: $(FUZZ_DIR)/fuzz_%.c $(SRC_DIR)/fuzzy.c | $(BUILD_FUZZ)
	clang -g -O1 -std=gnu11 -D_GNU_SOURCE -fsanitize=fuzzer,address,undefined \
		-I$(SRC_DIR) -o $@ $^

# --- compile_commands.json ---
# Generate a minimal compile DB for clangd / IDEs. No external deps.
compile_commands.json:
	@{ \
		printf '['; \
		first=1; \
		for src in $(SRCS); do \
			if [ $$first -eq 1 ]; then first=0; else printf ','; fi; \
			printf '\n  {"directory":"%s","file":"%s","arguments":["%s","-c","%s"]}' \
				"$(CURDIR)" "$$src" "$(CC)" "$$src"; \
		done; \
		printf '\n]\n'; \
	} > $@
	@echo "Wrote $@"

# --- Platform targets ---

linux-c: check-docker
	mkdir -p build/linux-c
	$(DOCKER) build --platform linux/amd64 --file Dockerfile \
		--tag $(LINUX_IMAGE) .
	@set -eu; \
		container_id="$$( $(DOCKER) create --platform linux/amd64 \
			$(LINUX_IMAGE) /navio --help )"; \
		trap '$(DOCKER) rm -f "$$container_id" >/dev/null 2>&1 || true' EXIT INT TERM; \
		$(DOCKER) cp "$$container_id:/navio" build/linux-c/navio; \
		$(DOCKER) rm "$$container_id" >/dev/null; \
		trap - EXIT INT TERM

$(BLOOD): scripts/blood-toolchain.sh
	sh $< $(BLOOD_DIR)

linux-x86_64: $(LINUX_BIN)

$(BUILD_LINUX_X86_64)/navio: $(BLOOD_SRCS) $(BLOOD)
	mkdir -p $(@D)
	BLOOD_CPU=generic $(BLOOD) build --release --target x86_64-unknown-linux-musl -o $@
	$(STRIP) $@

macos-arm64: build/navio_macos_arm64

build/navio_macos_arm64: $(BLOOD_SRCS) $(BLOOD)
	test "$$(uname -s)-$$(uname -m)" = Darwin-arm64
	$(BLOOD) build --release -o $@
	$(STRIP) $@
	codesign -fs - $@

test-blood: $(BLOOD)
	$(BLOOD) check
	$(BLOOD) test
	$(BLOOD) test --fuzz 1000 -k subsequence
	$(BLOOD) build --release -o build/navio
	sh tests/test_cli.sh build/navio
	sh tests/test_shell.sh
	python3 tests/pty_navio.py build/navio
	PATH="$(CURDIR)/$(BLOOD_DIR):$$PATH" sh tests/fuzzy_diff.sh

test-blood-tsan: $(BLOOD)
	$(BLOOD) build --tsan -o build/navio-tsan
	python3 tests/pty_navio.py build/navio-tsan

bench-blood: all linux-x86_64
	python3 tests/pty_navio.py --bench $(BUILD_DIR)/$(TARGET)
	python3 tests/pty_navio.py --bench $(LINUX_BIN)

compat-rocky9 test-linux-compat: $(LINUX_BIN)
	bash tests/rocky.sh $<

# Package existing stripped files only. Never rebuild a tested artifact here.
release:
	file $(MAC_BIN) | grep -E 'Mach-O .*arm64'
	file $(LINUX_BIN) | grep -E 'ELF .*x86-64.*statically linked'
	mkdir -p release
	install -m 755 $(MAC_BIN) release/navio_macos_arm64
	install -m 755 $(LINUX_BIN) release/navio_linux_x86_64
	cd release && shasum -a 256 navio_macos_arm64 navio_linux_x86_64 > SHA256SUMS
	@echo "Release binaries:"
	@ls -la release/

# --- Housekeeping ---

-include $(DEPS)

clean:
	rm -rf $(BUILD_DIR) $(BUILD_TSAN) $(BUILD_FUZZ) $(BUILD_LINUX_X86_64) \
	       build build_arm build_x86_64 release compile_commands.json
