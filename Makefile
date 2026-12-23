LLVM_CONFIG ?= llvm-config
CXX ?= c++
CC ?= cc

LLVM_INC := $(shell $(LLVM_CONFIG) --includedir)
# Las bibliotecas estáticas de LLVM, o la compartida si no están (Termux, por ejemplo,
# trae solo libLLVM.so).
LLVM_COMPS := core irreader asmparser passes target native orcjit
LLVM_LIBS ?= $(shell $(LLVM_CONFIG) --libs $(LLVM_COMPS) 2>/dev/null || $(LLVM_CONFIG) --link-shared --libs $(LLVM_COMPS))
# Las bibliotecas del sistema que pide LLVM (zlib, zstd...). Los binarios que se
# publican las cambian por sus versiones estáticas (ver release/).
LLVM_SYSLIBS ?= $(shell $(LLVM_CONFIG) --system-libs 2>/dev/null)
LLVM_LD  := $(shell $(LLVM_CONFIG) --ldflags) $(LLVM_LIBS) $(LLVM_SYSLIBS)

CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wextra -Wno-unused-parameter
# La versión que muestra dunac --version (los binarios publicados la ponen del tag).
DUNA_VERSION ?= dev
# Los encabezados de LLVM van con -isystem (así -Wall no avisa de nada en ellos), salvo
# que estén en una carpeta que el compilador ya busca por su cuenta: /usr/include (Arch,
# Fedora), $PREFIX/include (Termux), /ucrt64/include (MSYS2). Repetirla con -isystem
# cambia el orden de búsqueda y rompe los #include_next de <cstdlib>.
CXX_INC := $(shell $(CXX) -xc++ -E -v - </dev/null 2>&1 | sed -n '/^\#include <\.\.\.>/,/^End/s/^ \([^ ]*\).*/\1/p')
ifeq ($(OS),Windows_NT)
else ifeq ($(filter $(realpath $(LLVM_INC)),$(realpath $(CXX_INC))),)
CXXFLAGS += -isystem $(LLVM_INC)
endif
CFLAGS ?= -O2

# Windows (MSYS2 UCRT64): el compilador es build/dunac.exe y el runtime no lleva -fPIC.
ifeq ($(OS),Windows_NT)
EXE := .exe
RTFLAGS :=
WINLIBS := -lws2_32 -lwinmm   # dunac lleva el runtime (para jit): Winsock y timeBeginPeriod
else
EXE :=
RTFLAGS := -fPIC
endif

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/obj/%.o)

all: build/dunac$(EXE) build/duna_rt.o

# Para dunac dist --glibc: una glibc vieja, el runtime compilado para ella y su SDL3. Se
# prepara una vez con make glibc; desde ahí, el runtime se recompila con los demás.
GLIBC_S := build/glibc/sysroot
ifneq ($(wildcard $(GLIBC_S)/listo),)
all: build/glibc/duna_rt.o
endif

glibc: build/glibc/duna_rt.o

$(GLIBC_S)/listo:
	./release/glibc.sh build/glibc

build/glibc/rt_%.o: runtime/%.c runtime/*.h runtime/*.inc $(GLIBC_S)/listo
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -nostdinc -isystem $(shell $(CC) -print-file-name=include) \
	  -isystem $(GLIBC_S)/usr/include/x86_64-linux-gnu -isystem $(GLIBC_S)/usr/include -c $< -o $@

# __dso_handle lo define crtbeginS.o, del compilador: aquí no se enlaza.
build/glibc/rt_dso.o: $(GLIBC_S)/listo
	echo 'extern void *__dso_handle __attribute__((visibility("hidden"))); void *__dso_handle = &__dso_handle;' | \
	  $(CC) $(CFLAGS) -fPIC -xc -c - -o $@

build/glibc/duna_rt.o: build/glibc/rt_duna_rt.o build/glibc/rt_ventana.o build/glibc/rt_sandstorm.o build/glibc/rt_dso.o
	$(CC) -r -nostdlib $^ -o $@

# dunac jit lleva el runtime adentro (compilado con DUNA_JIT, y su main como
# duna_rt_main) y una tabla con la dirección de cada símbolo duna_* del runtime, para
# que el código compilado en memoria los encuentre.
NM ?= nm
RTJIT_OBJ := build/obj/rtjit_duna_rt.o build/obj/rtjit_ventana.o build/obj/rtjit_sandstorm.o

build/dunac$(EXE): $(OBJ) $(RTJIT_OBJ) build/obj/rtjit_simbolos.o
	$(CXX) $(LDFLAGS) $(OBJ) $(RTJIT_OBJ) build/obj/rtjit_simbolos.o -o $@ $(LLVM_LD) -pthread -lm $(if $(EXE),$(WINLIBS),-ldl)

build/obj/rtjit_%.o: runtime/%.c runtime/*.h runtime/*.inc | build/obj
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra -DDUNA_JIT -Dmain=duna_rt_main -c $< -o $@

build/obj/rtjit_simbolos.c: $(RTJIT_OBJ)
	$(NM) -g --defined-only $(RTJIT_OBJ) | awk '$$3 ~ /^duna_/ && $$3 != "duna_rt_main" { print $$3 }' | sort -u | \
	  awk 'BEGIN { print "// Generado por el Makefile: los símbolos del runtime para dunac jit." } \
	       { n[NR] = $$1; print "extern char " $$1 "[];" } \
	       END { print "const struct { const char *nombre; void *dir; } duna_rt_simbolos[] = {"; \
	             for (i = 1; i <= NR; i++) print "    {\"" n[i] "\", (void *)" n[i] "},"; print "    {0, 0}};" }' > $@

build/obj/rtjit_simbolos.o: build/obj/rtjit_simbolos.c
	$(CC) $(CFLAGS) -c $< -o $@

build/obj/%.o: src/%.cpp src/*.h src/*.inc | build/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Solo main.cpp usa la versión; se recompila si cambia (build/version).
build/obj/main.o: build/version
build/obj/main.o: CXXFLAGS += -DDUNA_VERSION='"$(DUNA_VERSION)"'
build/version: FORCE | build
	@echo '$(DUNA_VERSION)' | cmp -s - $@ || echo '$(DUNA_VERSION)' > $@
FORCE:

# El runtime son tres archivos (el núcleo, la ventana y la GPU) unidos en un solo objeto.
RT_OBJ := build/obj/rt_nucleo.o build/obj/rt_ventana.o build/obj/rt_sandstorm.o

build/duna_rt.o: $(RT_OBJ)
	$(CC) -r -nostdlib $(RT_OBJ) -o $@

build/obj/rt_nucleo.o: runtime/duna_rt.c runtime/*.h runtime/*.inc | build/obj
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra $(RTFLAGS) -c $< -o $@

build/obj/rt_ventana.o: runtime/ventana.c runtime/ventana.h | build/obj
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra $(RTFLAGS) -c $< -o $@

build/obj/rt_sandstorm.o: runtime/sandstorm.c runtime/sandstorm.h runtime/ventana.h | build/obj
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra $(RTFLAGS) -c $< -o $@

build build/obj:
	mkdir -p $@

test: all
	./tests/run.sh

# Busca carreras de datos con ThreadSanitizer y Helgrind en un entorno glibc
# (prepararlo una vez con tests/glibc/preparar.sh)
threads: all
	./tests/threads.sh

# El nombre de antes.
hilos: threads

# Busca errores de memoria y comportamiento indefinido con AddressSanitizer y
# UndefinedBehaviorSanitizer (también en el entorno glibc).
sanitize: all
	./tests/sanitize.sh

# Fuzzing de dunac por mutaciones (5 minutos; FUZZ_SEGUNDOS=n para otro tiempo).
FUZZ_SEGUNDOS ?= 300
fuzz: all
	python3 -I tests/fuzz.py $(FUZZ_SEGUNDOS)

# Dialecto MLIR duna y su herramienta duna-opt (necesita MLIR y mlir-tblgen).
MLIR_TBLGEN ?= $(shell $(LLVM_CONFIG) --bindir)/mlir-tblgen
MLIR_INC := mlir/DunaDialect.h.inc mlir/DunaDialect.cpp.inc mlir/DunaTypes.h.inc mlir/DunaTypes.cpp.inc mlir/DunaOps.h.inc mlir/DunaOps.cpp.inc

mlir/Duna%.inc: mlir/DunaOps.td
	cd mlir && $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-dialect-decls DunaOps.td -o DunaDialect.h.inc && \
	  $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-dialect-defs DunaOps.td -o DunaDialect.cpp.inc && \
	  $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-typedef-decls DunaOps.td -o DunaTypes.h.inc && \
	  $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-typedef-defs DunaOps.td -o DunaTypes.cpp.inc && \
	  $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-op-decls DunaOps.td -o DunaOps.h.inc && \
	  $(MLIR_TBLGEN) -I$(LLVM_INC) -gen-op-defs DunaOps.td -o DunaOps.cpp.inc

mlir/duna-opt: mlir/duna-opt.cpp $(MLIR_INC)
	$(CXX) -std=c++17 -O1 -fno-rtti -isystem $(LLVM_INC) -Imlir $< -o $@ $(shell $(LLVM_CONFIG) --ldflags) -lMLIR -lLLVM-$(shell $(LLVM_CONFIG) --version | cut -d. -f1)

mlir: all mlir/duna-opt
	./tests/mlir.sh

# Instalación: PREFIX/bin/dunac y PREFIX/lib/duna/ (runtime y biblioteca estándar).
#   make install                      en /usr/local (con sudo)
#   make install PREFIX=~/.local      solo para el usuario
PREFIX ?= /usr/local
DESTDIR ?=

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib/duna/std
	install -m 755 build/dunac$(EXE) $(DESTDIR)$(PREFIX)/bin/dunac$(EXE)
	install -m 644 build/duna_rt.o $(DESTDIR)$(PREFIX)/lib/duna/duna_rt.o
	install -m 644 lib/*.duna $(DESTDIR)$(PREFIX)/lib/duna/std/
	install -d $(DESTDIR)$(PREFIX)/lib/duna/std/tools
	install -m 644 lib/tools/*.duna $(DESTDIR)$(PREFIX)/lib/duna/std/tools/
	install -d $(DESTDIR)$(PREFIX)/lib/duna/packages/engine  # lo que usan dunac gltf y dunac qoa
	install -m 644 packages/engine/*.duna packages/engine/duna.toml $(DESTDIR)$(PREFIX)/lib/duna/packages/engine/
	if [ -f build/glibc/duna_rt.o ]; then \
	  install -d $(DESTDIR)$(PREFIX)/lib/duna/glibc && \
	  cp -R build/glibc/duna_rt.o build/glibc/libSDL3.so.0 build/glibc/sysroot $(DESTDIR)$(PREFIX)/lib/duna/glibc/; fi
	install -m 644 LICENSES/Apache-2.0.txt $(DESTDIR)$(PREFIX)/lib/duna/LICENSE-Apache-2.0.txt

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/dunac$(EXE)
	rm -rf $(DESTDIR)$(PREFIX)/lib/duna

clean:
	rm -rf build mlir/duna-opt mlir/*.inc

# Port a Windows: genera .exe con MinGW-w64 y los prueba con wine (ver tests/windows.sh).
windows: all
	./tests/windows.sh

.PHONY: all glibc test threads hilos sanitize fuzz windows mlir install uninstall clean FORCE
