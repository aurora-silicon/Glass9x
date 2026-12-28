ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
OBJDUMP ?= i686-w64-mingw32-objdump
PYTHON  ?= python3
OUT     ?= ../../build/G9XUSB.EXE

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

LIBS    := -lkernel32 -luser32 -lgdi32 -ladvapi32

.PHONY: all verify e2e clean

all: $(OUT)

$(OUT): g9xusb.c Makefile
	mkdir -p "$(dir $(OUT))"
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(LIBS)

verify: $(OUT)
	@$(OBJDUMP) -p "$(OUT)" | grep -E '(file format|BaseOfData|Subsystem|OSystemVersion|DLL Name:)'
	@set -e; \
	hdr="$$($(OBJDUMP) -p "$(OUT)")"; \
	echo "$$hdr" | grep -q 'file format pei-i386'; \
	echo "$$hdr" | grep -Eq 'BaseOfData[[:space:]]+0*[1-9a-fA-F]'; \
	echo "$$hdr" | grep -Eq 'MajorOSystemVersion[[:space:]]+4$$'; \
	echo "$$hdr" | grep -Eq 'MinorOSystemVersion[[:space:]]+0$$'; \
	echo "$$hdr" | grep -Eq 'MajorSubsystemVersion[[:space:]]+4$$'; \
	echo "$$hdr" | grep -Eq 'MinorSubsystemVersion[[:space:]]+0$$'; \
	echo "$$hdr" | grep -q 'Windows GUI'; \
	dlls="$$(echo "$$hdr" | awk '/DLL Name:/{print $$3}' | sort)"; \
	test "$$dlls" = "$$(printf 'ADVAPI32.dll\nGDI32.dll\nKERNEL32.dll\nUSER32.dll')" || { echo "Unexpected DLLs: $$dlls"; exit 1; }; \
	if echo "$$hdr" | grep -Eq '\b(RegisterDeviceNotificationA|UnregisterDeviceNotification|SetupDi|HidD_|CM_|EnumDisplayDevicesA|GetDiskFreeSpaceExA|GetAncestor|MonitorFromWindow|GetMonitorInfoA|IsDebuggerPresent)\b'; then \
		echo "ERROR: Post-Win95 static import found in $(OUT)"; exit 1; \
	fi; \
	dis="$$($(OBJDUMP) -d "$(OUT)")"; \
	if echo "$$dis" | grep -Eiq '\b(cmov[a-z]+|rdtsc|cpuid|fcomi[a-z]*|fucomi[a-z]*|ud2|emms|sysenter|syscall|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
		echo "ERROR: Non-i486 instruction found in $(OUT)"; exit 1; \
	fi; \
	if echo "$$dis" | grep -Eiq '\t(in[bwl]?|ins[bwd]?|outs[bwd]?)[[:space:]]'; then \
		echo "ERROR: Unexpected port input/string I/O instruction found in $(OUT)"; exit 1; \
	fi; \
	out_cnt="$$(echo "$$dis" | grep -Eic '\tout[bwl]?[[:space:]]' || true)"; \
	test "$$out_cnt" -le 1 || { echo "ERROR: Expected <=1 gated COM1 out instruction, found $$out_cnt"; exit 1; }; \
	echo "Verified $(OUT) (Win95/98/Me i486 PE32, no CRT, read-only USB + gated COM1)"

e2e: verify
	$(PYTHON) -B verify_usb.py --binary "$(OUT)" $(if $(REPORT),--report "$(REPORT)",)

clean:
	rm -f "$(OUT)"
