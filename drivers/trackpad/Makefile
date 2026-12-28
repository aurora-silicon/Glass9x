ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
OBJDUMP ?= i686-w64-mingw32-objdump
OUT     ?= ../../build/G9XSCRL.EXE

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

LIBS    := -lkernel32 -luser32 -lgdi32 -lshell32

# Strict Win95 OSR2 (4.00.1111) / Win98 / WinMe imported-symbol allowlist.
WIN95_ALLOWED_IMPORTS := \
	CloseHandle CreateFileA CreateMutexA ExitProcess GetCommandLineA \
	GetFileAttributesA GetLastError GetModuleFileNameA GetModuleHandleA \
	GetPrivateProfileStringA GetTickCount GetVersionExA GetWindowsDirectoryA \
	IsBadReadPtr WriteFile WritePrivateProfileStringA \
	AdjustWindowRectEx AppendMenuA ClientToScreen CreateIcon CreatePopupMenu \
	CreateWindowExA DefWindowProcA DestroyIcon DestroyMenu DestroyWindow \
	DispatchMessageA EnableWindow FindWindowA GetClassNameA GetClientRect \
	GetCursorPos GetDlgItem GetMessageA GetParent GetScrollInfo \
	GetSystemMetrics GetWindow GetWindowLongA GetWindowRect \
	IsDialogMessageA IsIconic IsWindowEnabled IsWindowVisible KillTimer \
	LoadCursorA MessageBoxA PeekMessageA PostMessageA PostQuitMessage \
	RegisterClassA RegisterHotKey RegisterWindowMessageA SendMessageA \
	SendMessageTimeoutA SetFocus SetForegroundWindow SetTimer SetWindowTextA \
	ShowWindow SystemParametersInfoA TrackPopupMenu TranslateMessage \
	UnregisterHotKey UpdateWindow WindowFromPoint \
	GetStockObject Shell_NotifyIconA

.PHONY: all verify clean

all: $(OUT)

$(OUT): g9xscrl.c Makefile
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
	test "$$dlls" = "$$(printf 'GDI32.dll\nKERNEL32.dll\nSHELL32.dll\nUSER32.dll')" || { echo "Unexpected DLLs: $$dlls"; exit 1; }; \
	imps="$$(echo "$$hdr" | awk '/^[[:space:]]+[0-9a-fA-F]+[[:space:]]+<none>[[:space:]]+[0-9a-fA-F]+[[:space:]]+[A-Za-z_][A-Za-z0-9_]*$$/{print $$4}')"; \
	test -n "$$imps" || { echo "ERROR: Failed to parse PE imports"; exit 1; }; \
	if echo "$$hdr" | awk '/The Import Tables/,/PE File Base Relocations/ { if (NF >= 3 && $$3 == "<none>" && $$2 != "<none>") exit 0 } END { exit 1 }'; then \
		echo "ERROR: Unexpected ordinal-only import found in $(OUT)"; exit 1; \
	fi; \
	allowed=" $(WIN95_ALLOWED_IMPORTS) "; \
	for sym in $$imps; do \
		case "$$allowed" in \
			*" $$sym "*) ;; \
			*) echo "ERROR: Unapproved/post-Win95 import found: $$sym"; exit 1 ;; \
		esac; \
	done; \
	if $(OBJDUMP) -d "$(OUT)" | grep -Eiq '\b(cmov[a-z]+|rdtsc|cpuid|fcomi[a-z]*|fucomi[a-z]*|ud2|emms|sysenter|syscall|movd|movq|pxor|xmm[0-7]|mm[0-7])\b'; then \
		echo "ERROR: Non-i486 instruction found in $(OUT)"; exit 1; \
	fi; \
	echo "Verified $(OUT) (Win95 OSR2 / 98 / Me i486 PE32, no CRT, strict Win95 imports)"

clean:
	rm -f "$(OUT)"
