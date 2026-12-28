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

# ANSI Win32 applications, including the PCI inventory shared by all Win9x guests.
CC32 ?= i686-w64-mingw32-gcc
WIN9X_CFLAGS = -Os -march=i486 -fno-ident -ffreestanding -fno-stack-protector \
               -Wall -Wextra -Werror -nostdlib -s \
               -Wl,--major-os-version,4,--minor-os-version,0,--no-insert-timestamp

.PHONY: win9x
win9x: baseline build/G9XBUS.EXE build/G9START.EXE
	$(MAKE) -C drivers/display verify
	$(MAKE) -C drivers/storage verify
	$(MAKE) -C drivers/smc verify
	$(MAKE) -C drivers/trackpad verify
	$(MAKE) -C tools/g9xapm verify
	sh drivers/wifi/build.sh

build/G9XBUS.EXE: tools/win9x/g9xbus.c Makefile
	mkdir -p build
	$(CC32) $(WIN9X_CFLAGS) -Wl,--entry,_entry,--subsystem,console:4.0 -o $@ $< -ladvapi32 -lkernel32

build/G9START.EXE: tools/win9x/start.c tools/j516c/identity.c tools/j516c/identity.h Makefile
	mkdir -p build
	$(CC32) $(WIN9X_CFLAGS) -Wl,--entry,_WinMainCRTStartup@0,--subsystem,windows:4.0 \
	  -o $@ tools/win9x/start.c tools/j516c/identity.c -ladvapi32 -lkernel32 -luser32

.PHONY: win9x-lab
win9x-lab: win9x build/G9XLAB.DRV build/G9XTEST.DRV build/LAB.EXE build/VERIFY.EXE

build/G9XLAB.DRV: tools/win9x/lab/launch.asm
	mkdir -p build
	$(NASM) -f bin -Werror $< -o $@

build/G9XTEST.DRV: tools/win9x/lab/launch.asm
	mkdir -p build
	$(NASM) -DINTERACTIVE -f bin -Werror $< -o $@

build/LAB.EXE: tools/win9x/lab/check.c tools/j516c/identity.c tools/j516c/identity.h Makefile
	mkdir -p build
	$(CC32) $(WIN9X_CFLAGS) -Wl,--entry,_WinMainCRTStartup@0,--subsystem,windows:4.0 \
	  -o $@ tools/win9x/lab/check.c tools/j516c/identity.c -ladvapi32 -lkernel32 -luser32

build/VERIFY.EXE: tools/win9x/lab/verify.c Makefile
	mkdir -p build
	$(CC32) $(WIN9X_CFLAGS) -Wl,--entry,_WinMainCRTStartup@0,--subsystem,windows:4.0 \
	  -o $@ $< -lkernel32 -luser32

.PHONY: win9x-package
win9x-package: win9x
	python3 -B tools/win9x/package.py
