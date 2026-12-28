ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
DLLTOOL ?= i686-w64-mingw32-dlltool
OBJDUMP ?= i686-w64-mingw32-objdump
NM      ?= i686-w64-mingw32-nm

BUILDDIR := ../build
GPU_LIB  := $(BUILDDIR)/libg9xgpu.a
DLL_OUT  := $(BUILDDIR)/G9XD3D.DLL
IMP_OUT  := $(BUILDDIR)/libg9xd3d.a
EXE_OUT  := $(BUILDDIR)/DXDEMO.EXE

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
            -Wl,--image-base,0x69300000 \
            -Wl,--kill-at \
            -Wl,-e,_DllMain@12

EXE_LD   := $(COMMON_LD) \
            -Wl,-e,_WinMainCRTStartup@0

.PHONY: all verify clean

all: $(DLL_OUT) $(IMP_OUT) $(EXE_OUT)

$(DLL_OUT): ../rgb565.h ../sampling.h ../protocol.h ../lighting_math.h g9xd3d.c g9xd3d.h g9xd3d.def ../g9xgpu.h $(GPU_LIB) Makefile $(wildcard ./*.h)
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) g9xd3d.c g9xd3d.def -o $@ $(DLL_LD) $(GPU_LIB) -lkernel32

$(IMP_OUT): g9xd3d.def Makefile
	mkdir -p "$(BUILDDIR)"
	$(DLLTOOL) -k -d g9xd3d.def -l $@

$(EXE_OUT): dxdemo.c g9xd3d.h $(IMP_OUT) Makefile
	mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) dxdemo.c -o $@ $(EXE_LD) $(IMP_OUT) -lgdi32 -luser32 -lkernel32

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
		if $(OBJDUMP) -d "$$bin" | grep -Eiq '\b(cmov[a-z]+|rdtsc|cpuid|fcomi[a-z]*|fucomi[a-z]*|ud2|emms|sysenter|syscall|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
			echo "ERROR: Non-i486 instruction found in $$bin"; exit 1; \
		fi; \
	done; \
	dll_hdr="$$($(OBJDUMP) -p "$(DLL_OUT)")"; \
	dll_imports="$$(echo "$$dll_hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dll_imports" = "$$(printf 'G9XGPU.DLL\nKERNEL32.dll')" || { echo "Unexpected G9XD3D.DLL imports: $$dll_imports"; exit 1; }; \
	echo "$$dll_hdr" | grep -q '\[   0\] G9D3DCreateDevice7' || echo "$$dll_hdr" | grep -Eq 'G9D3DCreateDevice7$$'; \
	echo "$$dll_hdr" | grep -Eq 'G9D3DPresent$$'; \
	echo "$$dll_hdr" | grep -Eq 'G9D3DReadPixel$$'; \
	if echo "$$dll_hdr" | grep -Eq 'G9D3D(CreateDevice7|Present|ReadPixel)@'; then \
		echo "ERROR: Decorated stdcall export name in $(DLL_OUT)"; exit 1; \
	fi; \
	$(OBJDUMP) -h "$(DLL_OUT)" | grep -q '\.reloc' || { echo "ERROR: Missing .reloc section in $(DLL_OUT)"; exit 1; }; \
	exe_hdr="$$($(OBJDUMP) -p "$(EXE_OUT)")"; \
	exe_imports="$$(echo "$$exe_hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$exe_imports" = "$$(printf 'G9XD3D.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || { echo "Unexpected DXDEMO.EXE imports: $$exe_imports"; exit 1; }; \
	$(NM) "$(IMP_OUT)" | grep -q '_G9D3DCreateDevice7@12'; \
	$(NM) "$(IMP_OUT)" | grep -q '_G9D3DPresent@16'; \
	$(NM) "$(IMP_OUT)" | grep -q '_G9D3DReadPixel@16'; \
	echo "Verified G9XD3D.DLL, libg9xd3d.a, and DXDEMO.EXE (Win95/98SE/Me i486 PE32, no CRT)"

clean:
	rm -f "$(DLL_OUT)" "$(IMP_OUT)" "$(EXE_OUT)"
