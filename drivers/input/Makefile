ifeq ($(origin CC),default)
CC      := i686-w64-mingw32-gcc
endif
OBJDUMP ?= i686-w64-mingw32-objdump
OUT     ?= ../../build/G9XINPT.EXE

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

LIBS    := -lkernel32 -luser32 -lgdi32

.PHONY: all verify clean

all: $(OUT)

$(OUT): g9xinpt.c Makefile
	mkdir -p "$(dir $(OUT))"
	$(CC) $(CFLAGS) $< -o $@ $(LDFLAGS) $(LIBS)

verify: $(OUT)
	@$(OBJDUMP) -p $(OUT) | grep -E '(file format|Subsystem|OSVersion|DLL Name:)'

clean:
	rm -f "$(OUT)"
