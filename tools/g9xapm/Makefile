ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
OBJDUMP ?= i686-w64-mingw32-objdump
NASM    ?= nasm
OUT_EXE ?= ../../build/G9XAPM.EXE
OUT_COM ?= ../../build/G9XAPM.COM

CFLAGS  := -std=c99 -Os -march=i486 -mtune=i586 -mno-sse -mno-mmx \
           -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow \
           -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables \
           -fno-unwind-tables -fno-ident -fno-tree-loop-distribute-patterns \
           -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400 \
           -DWIN32_LEAN_AND_MEAN

LDFLAGS := -nostdlib -s \
           -Wl,--subsystem,windows:4.0 \
           -Wl,--major-os-version,4,--minor-os-version,0 \
           -Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
           -Wl,--no-insert-timestamp \
           -Wl,-e,_WinMainCRTStartup

LIBS    := -lkernel32 -luser32

.PHONY: all verify clean

all: $(OUT_EXE) $(OUT_COM)

$(OUT_EXE): g9xapm.c Makefile
	mkdir -p "$(dir $(OUT_EXE))"
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(LIBS)

$(OUT_COM): g9xapm.asm Makefile
	mkdir -p "$(dir $(OUT_COM))"
	$(NASM) -f bin -Werror $< -o $@

verify: $(OUT_EXE) $(OUT_COM)
	@$(OBJDUMP) -p "$(OUT_EXE)" | grep -E '(file format|BaseOfData|Subsystem|OSystemVersion|DLL Name:)'
	@set -e; \
	hdr="$$($(OBJDUMP) -p "$(OUT_EXE)")"; \
	echo "$$hdr" | grep -q 'file format pei-i386'; \
	echo "$$hdr" | grep -Eq 'BaseOfData[[:space:]]+0*[1-9a-fA-F]'; \
	echo "$$hdr" | grep -Eq 'MajorOSystemVersion[[:space:]]+4$$'; \
	echo "$$hdr" | grep -Eq 'MinorOSystemVersion[[:space:]]+0$$'; \
	echo "$$hdr" | grep -Eq 'MajorSubsystemVersion[[:space:]]+4$$'; \
	echo "$$hdr" | grep -Eq 'MinorSubsystemVersion[[:space:]]+0$$'; \
	echo "$$hdr" | grep -q 'Windows GUI'; \
	dlls="$$(echo "$$hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dlls" = "$$(printf 'KERNEL32.dll\nUSER32.dll')" || { echo "Unexpected DLLs: $$dlls"; exit 1; }; \
	if echo "$$hdr" | grep -q 'GetSystemPowerStatus'; then \
		echo "ERROR: GetSystemPowerStatus must be resolved dynamically"; exit 1; \
	fi; \
	if $(OBJDUMP) -d "$(OUT_EXE)" | grep -Eiq '\b(cmov[a-z]+|rdtsc|cpuid|fcomi[a-z]*|fucomi[a-z]*|ud2|emms|sysenter|syscall|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
		echo "ERROR: Non-i486 instruction found in $(OUT_EXE)"; exit 1; \
	fi; \
	sz="$$(wc -c < "$(OUT_COM)" | tr -d ' ')"; \
	test "$$sz" -gt 0 -a "$$sz" -lt 65280 || { echo "Invalid COM size: $$sz"; exit 1; }; \
	echo "Verified $(OUT_EXE) (Win95 i486 PE32, no CRT) and $(OUT_COM) ($$sz bytes)"

clean:
	rm -f "$(OUT_EXE)" "$(OUT_COM)"
