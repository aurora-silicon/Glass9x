NASM ?= nasm

build/G9XPCI.COM: tools/g9xpci/g9xpci.asm
	mkdir -p build
	$(NASM) -f bin -Werror $< -o $@
