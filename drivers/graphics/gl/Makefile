ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
DLLTOOL ?= i686-w64-mingw32-dlltool
OBJDUMP ?= i686-w64-mingw32-objdump
NM      ?= i686-w64-mingw32-nm

BUILDDIR := ../build
GPU_HDR  := ../g9xgpu.h
GPU_LIB  := $(BUILDDIR)/libg9xgpu.a

DLL_OUT  := $(BUILDDIR)/G9XGL.DLL
IMP_OUT  := $(BUILDDIR)/libg9xgl.a
DEMO_OUT := $(BUILDDIR)/GLDEMO.EXE

CFLAGS   := -std=c99 -Os -march=i486 -mtune=i486 -mno-sse -mno-mmx \
            -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow \
            -ffreestanding -fno-builtin -fno-stack-protector \
            -fno-asynchronous-unwind-tables -fno-unwind-tables \
            -fno-ident -fno-tree-loop-distribute-patterns \
            -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400 \
            -DWIN32_LEAN_AND_MEAN

COMMON_LDFLAGS := -nostdlib -s \
                  -Wl,--subsystem,windows:4.0 \
                  -Wl,--major-os-version,4,--minor-os-version,0 \
                  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
                  -Wl,--no-insert-timestamp

DLL_LIBS  := $(GPU_LIB) -lgdi32 -luser32 -lkernel32
DEMO_LIBS := $(IMP_OUT) $(GPU_LIB) -lgdi32 -luser32 -lkernel32

.PHONY: all verify clean

all: $(DLL_OUT) $(IMP_OUT) $(DEMO_OUT)

$(DLL_OUT): ../sampling.h ../protocol.h ../lighting_math.h g9xgl.c g9xgl.h g9xgl.def $(GPU_HDR) $(GPU_LIB) Makefile $(wildcard ./*.h)
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) -shared g9xgl.c g9xgl.def -o $@ \
	  $(COMMON_LDFLAGS) -Wl,--kill-at -Wl,-e,_DllMainCRTStartup@12 $(DLL_LIBS)

$(IMP_OUT): g9xgl.def Makefile
	mkdir -p "$(BUILDDIR)"
	$(DLLTOOL) --kill-at -d g9xgl.def -D G9XGL.DLL -l $@

$(DEMO_OUT): gldemo.c g9xgl.h $(GPU_HDR) $(IMP_OUT) $(GPU_LIB) Makefile
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) gldemo.c -o $@ \
	  $(COMMON_LDFLAGS) -Wl,-e,_WinMainCRTStartup@0 $(DEMO_LIBS)

verify: all
	@set -e; \
	for bin in "$(DLL_OUT)" "$(DEMO_OUT)"; do \
		echo "=== Checking $$bin ==="; \
		hdr="$$($(OBJDUMP) -p "$$bin")"; \
		echo "$$hdr" | grep -E '(file format|BaseOfData|Subsystem|OSystemVersion|DLL Name:)'; \
		echo "$$hdr" | grep -q 'file format pei-i386'; \
		echo "$$hdr" | grep -Eq 'BaseOfData[[:space:]]+0*[1-9a-fA-F]'; \
		echo "$$hdr" | grep -Eq 'MajorOSystemVersion[[:space:]]+4$$'; \
		echo "$$hdr" | grep -Eq 'MinorOSystemVersion[[:space:]]+0$$'; \
		echo "$$hdr" | grep -Eq 'MajorSubsystemVersion[[:space:]]+4$$'; \
		echo "$$hdr" | grep -Eq 'MinorSubsystemVersion[[:space:]]+0$$'; \
		echo "$$hdr" | grep -q 'Windows GUI'; \
		if echo "$$hdr" | grep -Eiq 'msvcrt|ucrt|libgcc|opengl32'; then \
			echo "ERROR: Forbidden CRT/system-GL import found in $$bin"; exit 1; \
		fi; \
		if echo "$$hdr" | grep -Eq '\b(EnumDisplayDevicesA|GetDiskFreeSpaceExA|GetMonitorInfoA|IsDebuggerPresent)\b'; then \
			echo "ERROR: Post-Win95 import found in $$bin"; exit 1; \
		fi; \
		if $(OBJDUMP) -d "$$bin" | grep -Eiq '\b(cmov[a-z]+|fcmov[a-z]+|fcomi[a-z]*|fucomi[a-z]*|rdtsc|cpuid|cmpxchg8b|ud2|emms|sysenter|syscall|nopl|nopw|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
			echo "ERROR: Non-i486 instruction found in $$bin"; exit 1; \
		fi; \
	done; \
	dll_imports="$$($(OBJDUMP) -p "$(DLL_OUT)" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dll_imports" = "$$(printf 'G9XGPU.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || \
		{ echo "Unexpected G9XGL.DLL imports: $$dll_imports"; exit 1; }; \
	demo_imports="$$($(OBJDUMP) -p "$(DEMO_OUT)" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$demo_imports" = "$$(printf 'G9XGL.DLL\nG9XGPU.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || \
		{ echo "Unexpected GLDEMO.EXE imports: $$demo_imports"; exit 1; }; \
	if $(OBJDUMP) -p "$(DLL_OUT)" | awk '/\[Ordinal\/Name Pointer\] Table/,/^$$/' | grep -q '@'; then \
		echo "ERROR: Decorated @N export found in $(DLL_OUT)"; exit 1; \
	fi; \
	if $(OBJDUMP) -d "$(DLL_OUT)" | awk -F'\t' 'NF>=3 {split($$3, a, " "); print a[1]}' | grep -Eq '^(in|out|inb|outb|inl|outl)$$'; then \
		echo "ERROR: Unexpected port I/O instruction found in $(DLL_OUT)"; exit 1; \
	fi; \
	$(NM) "$(IMP_OUT)" | grep -q '__imp__glBegin@4'; \
	$(NM) "$(IMP_OUT)" | grep -q '__imp__wglCreateContext@4'; \
	echo "Verified $(DLL_OUT), $(IMP_OUT), and $(DEMO_OUT) (Win95/98/Me i486 PE32, no CRT)"

clean:
	rm -f "$(DLL_OUT)" "$(IMP_OUT)" "$(DEMO_OUT)"
