ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
OBJDUMP ?= i686-w64-mingw32-objdump

BUILDDIR ?= ../build
GL_DIR   := ../gl
GL_SRC   := $(GL_DIR)/g9xgl.c
GL_HDR   := $(GL_DIR)/g9xgl.h
GL_DEF   := $(GL_DIR)/g9xgl.def
GPU_HDR  := ../g9xgpu.h
GPU_DLL  := $(BUILDDIR)/G9XGPU.DLL
GPU_LIB  := $(BUILDDIR)/libg9xgpu.a

DLL_OUT  := $(BUILDDIR)/OPENGL32.DLL
EXE_OUT  := $(BUILDDIR)/GLTEST.EXE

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

DLL_LDFLAGS := -shared $(COMMON_LDFLAGS) \
               -Wl,--image-base,0x69400000 \
               -Wl,--kill-at \
               -Wl,-e,_DllMainCRTStartup@12

EXE_LDFLAGS := $(COMMON_LDFLAGS) \
               -Wl,-e,_WinMainCRTStartup@0

DLL_LIBS := $(GPU_LIB) -lgdi32 -luser32 -lkernel32
EXE_LIBS := -lopengl32 -lgdi32 -luser32 -lkernel32

EXTRA_WGL_EXPORTS := \
  wglCopyContext@12 \
  wglCreateLayerContext@8 \
  wglDescribeLayerPlane@20 \
  wglGetDefaultProcAddress@4 \
  wglGetLayerPaletteEntries@20 \
  wglRealizeLayerPalette@12 \
  wglSetLayerPaletteEntries@20 \
  wglShareLists@8 \
  wglSwapLayerBuffers@8 \
  wglSwapMultipleBuffers@8 \
  wglUseFontBitmapsA@16 \
  wglUseFontBitmapsW@16 \
  wglUseFontOutlinesA@32 \
  wglUseFontOutlinesW@32

.PHONY: all verify clean

all: $(DLL_OUT) $(EXE_OUT)

$(DLL_OUT): ../sampling.h ../protocol.h ../lighting_math.h $(GL_SRC) $(GL_HDR) $(GL_DEF) $(GPU_HDR) $(GPU_LIB) compat_wgl.c Makefile $(wildcard ../gl/*.h)
	@test -s "$(GPU_LIB)" || { echo "ERROR: Missing $(GPU_LIB); build drivers/graphics first."; exit 1; }
	@mkdir -p "$(BUILDDIR)"
	@set -e; \
	tmp="$$(mktemp -d)"; \
	trap 'rm -rf "$$tmp"' EXIT; \
	awk -v extra="$(EXTRA_WGL_EXPORTS)" ' \
	  BEGIN { \
	    print "LIBRARY OPENGL32.DLL"; \
	    print "EXPORTS"; \
	    n_extra = split(extra, ex, /[ \t]+/); \
	  } \
	  { \
	    line = $$0; sub(/\r$$/, "", line); \
	    if (line ~ /^[ \t]*$$/ || line ~ /^[ \t]*;/ || line ~ /^[ \t]*(LIBRARY|EXPORTS)([ \t]|$$)/) next; \
	    gsub(/^[ \t]+|[ \t]+$$/, "", line); \
	    sym = line; sub(/@[0-9]+$$/, "", sym); \
	    if (sym ~ /^g9gl/) next; \
	    seen[sym] = 1; \
	    print "  " line; \
	  } \
	  END { \
	    for (i = 1; i <= n_extra; i++) { \
	      if (ex[i] == "") continue; \
	      sym = ex[i]; sub(/@[0-9]+$$/, "", sym); \
	      if (!(sym in seen)) { \
	        print "  " ex[i]; \
	        print "#define COMPAT_NEED_" sym " 1" > hdr; \
	      } \
	    } \
	  } \
	' hdr="$$tmp/compat_wgl_defs.h" "$(GL_DEF)" > "$$tmp/opengl32.def"; \
	touch "$$tmp/compat_wgl_defs.h"; \
	$(CC) $(CFLAGS) -I"$$tmp" -I"$(GL_DIR)" -I.. \
	  "$(GL_SRC)" compat_wgl.c "$$tmp/opengl32.def" \
	  -o "$@" $(DLL_LDFLAGS) $(DLL_LIBS)

$(EXE_OUT): gltest.c Makefile
	@mkdir -p "$(BUILDDIR)"
	$(CC) $(CFLAGS) gltest.c -o "$@" $(EXE_LDFLAGS) $(EXE_LIBS)

verify: all
	@set -e; \
	for bin in "$(DLL_OUT)" "$(EXE_OUT)"; do \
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
		if echo "$$hdr" | grep -Eiq '(msvcrt|crtdll|ucrt|vcruntime|libgcc)'; then \
			echo "ERROR: Forbidden CRT/libgcc import found in $$bin"; exit 1; \
		fi; \
		if echo "$$hdr" | grep -Eq '\b(EnumDisplayDevicesA|GetDiskFreeSpaceExA|GetMonitorInfoA|IsDebuggerPresent|GdiSwapBuffers|GdiSetPixelFormat|GdiDescribePixelFormat)\b'; then \
			echo "ERROR: Post-Win95 or NT-only import found in $$bin"; exit 1; \
		fi; \
		if $(OBJDUMP) -d "$$bin" | grep -Eiq '\b(cmov[a-z]+|fcmov[a-z]+|fcomi[a-z]*|fucomi[a-z]*|rdtsc|cpuid|cmpxchg8b|ud2|emms|sysenter|syscall|nopl|nopw|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
			echo "ERROR: Non-i486 instruction found in $$bin"; exit 1; \
		fi; \
	done; \
	dll_hdr="$$($(OBJDUMP) -p "$(DLL_OUT)")"; \
	dll_imports="$$(echo "$$dll_hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dll_imports" = "$$(printf 'G9XGPU.DLL\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || \
		{ echo "ERROR: Unexpected OPENGL32.DLL imports: $$dll_imports"; exit 1; }; \
	$(OBJDUMP) -h "$(DLL_OUT)" | grep -q '\.reloc' || \
		{ echo "ERROR: Missing .reloc section in $(DLL_OUT)"; exit 1; }; \
	echo "$$dll_hdr" | grep -Eq '^Name[[:space:]]+[0-9a-fA-F]+[[:space:]]+OPENGL32\.DLL$$' || \
		{ echo "ERROR: PE Export Directory Name is not OPENGL32.DLL"; exit 1; }; \
	dll_exports="$$(echo "$$dll_hdr" | awk '/\[Ordinal\/Name Pointer\] Table/,/^$$/' | awk '/\+base\[/{print $$NF}')"; \
	test -n "$$dll_exports" || { echo "ERROR: Empty export table in $(DLL_OUT)"; exit 1; }; \
	if echo "$$dll_exports" | grep -q '@'; then \
		echo "ERROR: Decorated @N export found in $(DLL_OUT)"; exit 1; \
	fi; \
	if echo "$$dll_exports" | grep -Eq '^g9gl'; then \
		echo "ERROR: Private g9gl* export leaked into $(DLL_OUT)"; exit 1; \
	fi; \
	if echo "$$dll_hdr" | awk '/DLL Name: [Gg][Dd][Ii]32\.[Dd][Ll][Ll]/{f=1;next}/DLL Name:|The Export Tables/{f=0}f && NF>=4 && $$2=="<none>"{print $$4}' | \
	   grep -Eq '^(ChoosePixelFormat|DescribePixelFormat|GetPixelFormat|SetPixelFormat|SwapBuffers)$$'; then \
		echo "ERROR: Circular GDI32 pixel-format/swap import found in $(DLL_OUT)"; exit 1; \
	fi; \
	for req in wglChoosePixelFormat wglDescribePixelFormat wglGetPixelFormat \
	           wglSetPixelFormat wglSwapBuffers wglSwapLayerBuffers \
	           wglCreateContext wglDeleteContext wglMakeCurrent \
	           wglGetCurrentContext wglGetCurrentDC wglGetProcAddress; do \
		echo "$$dll_exports" | grep -qx "$$req" || \
			{ echo "ERROR: Missing required WGL export $$req in $(DLL_OUT)"; exit 1; }; \
	done; \
	if $(OBJDUMP) -d "$(DLL_OUT)" | awk -F'\t' 'NF>=3 {split($$3, a, " "); print a[1]}' | grep -Eq '^(in|out|inb|outb|inl|outl)$$'; then \
		echo "ERROR: Unexpected port I/O instruction found in $(DLL_OUT)"; exit 1; \
	fi; \
	if test -s "$(GPU_DLL)"; then \
		gpu_exports="$$($(OBJDUMP) -p "$(GPU_DLL)" | awk '/\[Ordinal\/Name Pointer\] Table/,/^$$/' | awk '/\+base\[/{print $$NF}')"; \
		dll_gpu_syms="$$(echo "$$dll_hdr" | awk '/DLL Name: G9XGPU\.DLL/{f=1;next}/DLL Name:|The Export Tables/{f=0}f && NF>=4 && $$2=="<none>"{print $$4}')"; \
		for sym in $$dll_gpu_syms; do \
			echo "$$gpu_exports" | grep -qx "$$sym" || \
				{ echo "ERROR: OPENGL32.DLL imports $$sym missing from $(GPU_DLL)"; exit 1; }; \
		done; \
	fi; \
	exe_hdr="$$($(OBJDUMP) -p "$(EXE_OUT)")"; \
	exe_imports="$$(echo "$$exe_hdr" | awk '/DLL Name:/{print tolower($$3)}' | sort)"; \
	test "$$exe_imports" = "$$(printf 'gdi32.dll\nkernel32.dll\nopengl32.dll\nuser32.dll')" || \
		{ echo "ERROR: Unexpected GLTEST.EXE imports: $$exe_imports"; exit 1; }; \
	if echo "$$exe_hdr" | grep -Eiq '\b(g9_|g9gl|wglChoosePixelFormat|wglSetPixelFormat|wglSwapBuffers)\b'; then \
		echo "ERROR: GLTEST.EXE must use standard GDI32/OPENGL32 API only (no private G9 or direct wgl* PF/Swap calls)"; exit 1; \
	fi; \
	for gdi_req in ChoosePixelFormat DescribePixelFormat GetPixelFormat SetPixelFormat SwapBuffers; do \
		echo "$$exe_hdr" | awk '/DLL Name: [Gg][Dd][Ii]32\.[Dd][Ll][Ll]/{f=1;next}/DLL Name:|The Export Tables|PE File Base/{f=0}f && NF>=4 && $$2=="<none>"{print $$4}' | grep -qx "$$gdi_req" || \
			{ echo "ERROR: GLTEST.EXE missing standard GDI32 import $$gdi_req"; exit 1; }; \
	done; \
	exe_gl_syms="$$(echo "$$exe_hdr" | awk '/DLL Name: [Oo][Pp][Ee][Nn][Gg][Ll]32\.[Dd][Ll][Ll]/{f=1;next}/DLL Name:|The Export Tables|PE File Base/{f=0}f && NF>=4 && $$2=="<none>"{print $$4}')"; \
	test -n "$$exe_gl_syms" || { echo "ERROR: GLTEST.EXE has no OPENGL32.DLL imports"; exit 1; }; \
	for sym in $$exe_gl_syms; do \
		echo "$$dll_exports" | grep -qx "$$sym" || \
			{ echo "ERROR: GLTEST.EXE imports OPENGL32.dll:$$sym not exported by $(DLL_OUT)"; exit 1; }; \
	done; \
	echo "Verified $(DLL_OUT) and $(EXE_OUT) (Win95/98/Me i486 PE32, no CRT, standard GDI32/OPENGL32 ABI)"

clean:
	rm -f "$(DLL_OUT)" "$(EXE_OUT)"
