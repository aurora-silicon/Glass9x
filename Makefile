NASM ?= nasm

.PHONY: all
all: build/G9XPCI.COM build/G9XPAL.DRV

build/G9XPCI.COM: tools/g9xpci/g9xpci.asm
	mkdir -p build
	$(NASM) -f bin -Werror $< -o $@

build/G9XPAL.DRV: drivers/palette/g9xpal.asm
	mkdir -p build
	$(NASM) -f bin -Werror $< -o $@

.PHONY: baseline
baseline: all build/G9XIDE.COM
	$(MAKE) -C drivers/input verify

build/G9XIDE.COM: tools/g9xide/g9xide.asm
	mkdir -p build
	$(NASM) -f bin -Werror $< -o $@
