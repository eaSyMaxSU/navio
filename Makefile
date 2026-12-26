STRIP ?= strip

BUILD_LINUX_X86_64 = build_linux_x86_64
BLOOD_DIR = build/blood-0.0.23-$(shell uname -s)-$(shell uname -m)
BLOOD = $(BLOOD_DIR)/blood
BLOOD_SRCS = $(wildcard *.blood) package.lock
LINUX_BIN = $(BUILD_LINUX_X86_64)/navio

.PHONY: all clean linux-x86_64 test test-blood test-blood-tsan bench-blood         compat-rocky9 test-linux-compat release

all: linux-x86_64

$(BLOOD): scripts/blood-toolchain.sh
	sh $< $(BLOOD_DIR)

linux-x86_64: $(LINUX_BIN)

$(BUILD_LINUX_X86_64)/navio: $(BLOOD_SRCS) $(BLOOD)
	mkdir -p $(@D)
	BLOOD_CPU=x86-64-v2 $(BLOOD) build --release --opt 3 --lto full --target x86_64-unknown-linux-musl -o $@
	$(STRIP) $@

test: test-blood

test-blood: $(BLOOD)
	$(BLOOD) check
	$(BLOOD) test
	$(BLOOD) test --fuzz 1000 -k subsequence
	BLOOD_CPU=x86-64-v2 $(BLOOD) build --release --opt 3 --lto full -o build/navio
	sh tests/test_cli.sh build/navio
	sh tests/test_shell.sh
	python3 tests/pty_navio.py build/navio

test-blood-tsan: $(BLOOD)
	$(BLOOD) build --tsan -o build/navio-tsan
	python3 tests/pty_navio.py build/navio-tsan

bench-blood: linux-x86_64
	python3 tests/pty_navio.py --bench $(LINUX_BIN)

compat-rocky9 test-linux-compat: $(LINUX_BIN)
	bash tests/rocky.sh $<

# Package existing stripped binary only. Never rebuild a tested artifact here.
release:
	file $(LINUX_BIN) | grep -E 'ELF .*x86-64.*statically linked'
	mkdir -p release
	install -m 755 $(LINUX_BIN) release/navio_linux_x86_64
	cd release && sha256sum navio_linux_x86_64 > SHA256SUMS
	@echo "Release binary:"
	@ls -la release/

clean:
	rm -rf $(BUILD_LINUX_X86_64) build release
