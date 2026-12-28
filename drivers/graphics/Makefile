CC32 ?= i686-w64-mingw32-gcc
DLLTOOL ?= i686-w64-mingw32-dlltool
FLAGS = -Os -march=i486 -ffreestanding -fno-ident -fno-stack-protector -Wall -Wextra -Werror -s -nostdlib \
        -Wl,--major-os-version,4,--minor-os-version,0,--subsystem,windows:4.0,--no-insert-timestamp
LIBS = -ladvapi32 -lgdi32 -luser32 -lkernel32
.PHONY: all gl d3d ddraw compat
all: build/QUALITY.EXE build/GLGAME.EXE build/DXGAME.EXE build/G9XGFX.EXE build/G9PIPE.EXE build/DXTEST.EXE gl d3d ddraw compat

gl d3d ddraw compat: build/libg9xgpu.a
	$(MAKE) -C $@ CC="$(CC32)" verify

# Keep serial diagnostics separate from the packaged client transport.
# MinGW hashes the output path. Preserve the lab transport's preferred
# image base when building it in the diagnostic subdirectory.
build/game-lab/G9XGPU.DLL: TRACE_FLAGS = -DG9_TRACE_SWAPS -Wl,--image-base,0x6f240000
build/game-lab/G9XGPU.DLL build/G9XGPU.DLL: g9xgpu.c g9xgpu.h g9xgpu.def protocol.h ../../tools/j516c/identity.c ../../tools/j516c/identity.h Makefile
	mkdir -p $(@D)
	$(CC32) $(TRACE_FLAGS) $(FLAGS) -shared -Wl,--entry,_DllMainCRTStartup@12,--out-implib,$(@D)/libg9xgpu.a \
	  -o $@ g9xgpu.c g9xgpu.def ../../tools/j516c/identity.c $(LIBS)

# The linker produces both artifacts. Recover a deleted import library on
# hosts using GNU make 3.81, which predates grouped target rules.
build/libg9xgpu.a: build/G9XGPU.DLL
	@test -s "$@" || $(DLLTOOL) -d g9xgpu.def -l "$@"

build/G9XGFX.EXE: ../../tools/win9x/lab/gfx.c g9xgpu.h build/libg9xgpu.a Makefile
	$(CC32) $(FLAGS) -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< build/libg9xgpu.a $(LIBS)

build/G9PIPE.EXE: ../../tools/win9x/lab/pipeline.c g9xgpu.h build/libg9xgpu.a Makefile
	$(CC32) $(FLAGS) -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< build/libg9xgpu.a $(LIBS)

build/DXTEST.EXE: ../../tools/win9x/lab/dxclient.c Makefile
	mkdir -p build
	$(CC32) $(FLAGS) -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< -lddraw -ldxguid $(LIBS)

build/GLGAME.EXE: ../../tools/win9x/lab/glgame.c Makefile
	mkdir -p build
	$(CC32) $(FLAGS) -fno-builtin -fno-tree-loop-distribute-patterns -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< -lopengl32 $(LIBS)

build/DXGAME.EXE: ../../tools/win9x/lab/dxgame.c Makefile
	mkdir -p build
	$(CC32) $(FLAGS) -fno-builtin -fno-tree-loop-distribute-patterns -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< -lddraw -ldxguid $(LIBS)

.PHONY: extended
extended: all build/G9EXT.EXE
	$(MAKE) -C ddraw CC="$(CC32)" e2e-fullscreen

build/G9EXT.EXE: ../../tools/win9x/lab/extended.c Makefile
	mkdir -p build
	$(CC32) $(FLAGS) -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< -lkernel32

build/QUALITY.EXE: ../../tools/win9x/lab/quality.c Makefile
	mkdir -p build
	$(CC32) $(FLAGS) -fno-builtin -fno-tree-loop-distribute-patterns -Wl,--entry,_WinMainCRTStartup@0 \
	  -o $@ $< -lopengl32 -lddraw -ldxguid $(LIBS)

.PHONY: game-lab
GAME_CLIENTS = build/game-lab/GLQDEMO.EXE build/game-lab/Q2DEMO.EXE build/game-lab/UTENTRY.EXE
game-lab: $(GAME_CLIENTS) build/game-lab/G9XGPU.DLL

build/game-lab/Q2DEMO.EXE: PROFILE = -DG9_Q2TEST
build/game-lab/UTENTRY.EXE: PROFILE = -DG9_UTENTRY
$(GAME_CLIENTS): ../../tools/win9x/lab/timedemo.c Makefile
	mkdir -p $(@D)
	$(CC32) -std=gnu99 $(filter-out -fno-ident,$(FLAGS)) -fno-builtin -fno-tree-loop-distribute-patterns $(PROFILE) \
	  -Wl,--entry,_WinMainCRTStartup@0 -o $@ $< -lgdi32 -luser32 -lkernel32
