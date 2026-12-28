ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
DLLTOOL ?= i686-w64-mingw32-dlltool
OBJDUMP ?= i686-w64-mingw32-objdump
NM      ?= i686-w64-mingw32-nm

BUILDDIR := ../build
GPU_LIB  := $(BUILDDIR)/libg9xgpu.a
DLL_OUT  := $(BUILDDIR)/DDRAW.DLL
IMP_OUT  := $(BUILDDIR)/libddraw.a
EXE_OUT  := $(BUILDDIR)/DDTEST.EXE

CFLAGS   := -std=gnu99 -Os -march=i486 -mtune=i486 -mno-sse -mno-mmx \
            -Wall -Wextra -Werror -Wconversion -Wshadow \
            -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables \
            -fno-unwind-tables -fno-ident -fno-tree-loop-distribute-patterns \
            -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400 \
            -DWIN32_LEAN_AND_MEAN

COMMON_LD := -nostdlib -s \
             -Wl,--subsystem,windows:4.0 \
             -Wl,--major-os-version,4,--minor-os-version,0 \
             -Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
             -Wl,--no-insert-timestamp

DLL_LD   := -shared $(COMMON_LD) \
            -Wl,--image-base,0x69400000 \
            -Wl,--kill-at \
            -Wl,-e,_DllMain@12

EXE_LD   := $(COMMON_LD) \
            -Wl,-e,_WinMainCRTStartup@0

.PHONY: all verify clean

all: $(DLL_OUT) $(IMP_OUT) $(EXE_OUT)

$(DLL_OUT): ../rgb565.h surface_legacy.inc ddraw.c ddraw.def ../g9xgpu.h ../d3d/g9xd3d.h $(GPU_LIB) Makefile $(wildcard ./*.h)
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) ddraw.c ddraw.def -o $@ $(DLL_LD) $(GPU_LIB) -lgdi32 -luser32 -lkernel32

$(IMP_OUT): ddraw.def Makefile
	mkdir -p "$(BUILDDIR)"
	$(DLLTOOL) -k -d ddraw.def -D DDRAW.DLL -l $@

$(EXE_OUT): ddtest.c $(IMP_OUT) Makefile
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) ddtest.c -o $@ $(EXE_LD) $(IMP_OUT) -lgdi32 -luser32 -lkernel32

verify: all
	@set -e; \
	for bin in "$(DLL_OUT)" "$(EXE_OUT)"; do \
		echo "=== Inspecting $$bin ==="; \
		hdr="$$($(OBJDUMP) -p "$$bin")"; \
		echo "$$hdr" | grep -E '(file format|BaseOfData|Subsystem|OSystemVersion|DLL Name:)'; \
		echo "$$hdr" | grep -q 'file format pei-i386'; \
		echo "$$hdr" | grep -Eq 'BaseOfData[[:space:]]+0*[1-9a-fA-F]'; \
		echo "$$hdr" | grep -Eq 'MajorOSystemVersion[[:space:]]+4$$'; \
		echo "$$hdr" | grep -Eq 'MinorOSystemVersion[[:space:]]+0$$'; \
		echo "$$hdr" | grep -Eq 'MajorSubsystemVersion[[:space:]]+4$$'; \
		echo "$$hdr" | grep -Eq 'MinorSubsystemVersion[[:space:]]+0$$'; \
		echo "$$hdr" | grep -q 'Windows GUI'; \
		if echo "$$hdr" | grep -Eiq '(msvcrt|crtdll|ucrtbase|vcruntime|libgcc)'; then \
			echo "ERROR: CRT/runtime import found in $$bin"; exit 1; \
		fi; \
		if echo "$$hdr" | grep -Eq '\b(EnumDisplayDevicesA|GetDiskFreeSpaceExA|GetMonitorInfoA|IsDebuggerPresent)\b'; then \
			echo "ERROR: Post-Win95 import found in $$bin"; exit 1; \
		fi; \
		if $(OBJDUMP) -d "$$bin" | grep -Eiq '\b(cmov[a-z]+|fcmov[a-z]+|fcomi[a-z]*|fucomi[a-z]*|rdtsc|cpuid|cmpxchg8b|ud2|emms|sysenter|syscall|nopl|nopw|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
			echo "ERROR: Non-i486 instruction found in $$bin"; exit 1; \
		fi; \
	done; \
	dll_hdr="$$($(OBJDUMP) -p "$(DLL_OUT)")"; \
	dll_imports="$$(echo "$$dll_hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dll_imports" = "$$(printf 'G9XGPU.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || \
		{ echo "Unexpected DDRAW.DLL imports: $$dll_imports"; exit 1; }; \
	for sym in g9_begin g9_blit g9_end g9_present g9_read; do \
		echo "$$dll_hdr" | grep -Eq "[[:space:]]$$sym$$" || \
			{ echo "ERROR: Missing G9XGPU.DLL import $$sym in $(DLL_OUT)"; exit 1; }; \
	done; \
	for exp in DirectDrawCreate DirectDrawCreateEx DirectDrawCreateClipper DirectDrawEnumerateA DirectDrawEnumerateW DirectDrawEnumerateExA DirectDrawEnumerateExW; do \
		echo "$$dll_hdr" | grep -Eq "[[:space:]]$$exp$$" || \
			{ echo "ERROR: Missing export $$exp in $(DLL_OUT)"; exit 1; }; \
	done; \
	if echo "$$dll_hdr" | awk '/\[Ordinal\/Name Pointer\] Table/,/^$$/' | grep -q '@'; then \
		echo "ERROR: Decorated @N export found in $(DLL_OUT)"; exit 1; \
	fi; \
	if $(OBJDUMP) -d "$(DLL_OUT)" | awk -F'\t' 'NF>=3 {split($$3, a, " "); print a[1]}' | grep -Eq '^(in|out|inb|outb|inl|outl)$$'; then \
		echo "ERROR: Unexpected port I/O instruction found in $(DLL_OUT)"; exit 1; \
	fi; \
	$(OBJDUMP) -h "$(DLL_OUT)" | grep -q '\.reloc' || { echo "ERROR: Missing .reloc section in $(DLL_OUT)"; exit 1; }; \
	exe_hdr="$$($(OBJDUMP) -p "$(EXE_OUT)")"; \
	exe_imports="$$(echo "$$exe_hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$exe_imports" = "$$(printf 'DDRAW.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || \
		{ echo "Unexpected DDTEST.EXE imports: $$exe_imports"; exit 1; }; \
	$(NM) "$(IMP_OUT)" | grep -q '_DirectDrawCreateEx@16'; \
	$(NM) "$(IMP_OUT)" | grep -q '_DirectDrawCreateClipper@12'; \
	$(NM) "$(IMP_OUT)" | grep -q '_DirectDrawEnumerateA@8'; \
	echo "Verified $(DLL_OUT), $(IMP_OUT), and $(EXE_OUT) (Win95/98SE/Me i486 PE32, no CRT)"

clean:
	rm -f "$(DLL_OUT)" "$(IMP_OUT)" "$(EXE_OUT)"
