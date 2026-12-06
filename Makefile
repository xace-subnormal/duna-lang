LLVM_CONFIG ?= llvm-config
CXX ?= c++
CC ?= cc

LLVM_INC := $(shell $(LLVM_CONFIG) --includedir)
# Las bibliotecas estáticas de LLVM, o la compartida si no están (Termux, por ejemplo,
# trae solo libLLVM.so).
LLVM_COMPS := core irreader asmparser passes target native
LLVM_LIBS := $(shell $(LLVM_CONFIG) --libs $(LLVM_COMPS) 2>/dev/null || $(LLVM_CONFIG) --link-shared --libs $(LLVM_COMPS))
LLVM_LD  := $(shell $(LLVM_CONFIG) --ldflags) $(LLVM_LIBS) $(shell $(LLVM_CONFIG) --system-libs 2>/dev/null)

CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wextra -Wno-unused-parameter -isystem $(LLVM_INC)
CFLAGS ?= -O2

# Windows (MSYS2 UCRT64): el compilador es build/dunac.exe y el runtime no lleva -fPIC.
ifeq ($(OS),Windows_NT)
EXE := .exe
RTFLAGS :=
else
EXE :=
RTFLAGS := -fPIC
endif

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/obj/%.o)

all: build/dunac$(EXE) build/duna_rt.o

build/dunac$(EXE): $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LLVM_LD) -pthread

build/obj/%.o: src/%.cpp src/*.h src/*.inc | build/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

# El runtime son tres archivos (el núcleo, la ventana y la GPU) unidos en un solo objeto.
RT_OBJ := build/obj/rt_nucleo.o build/obj/rt_ventana.o build/obj/rt_sandstorm.o

build/duna_rt.o: $(RT_OBJ)
	$(CC) -r -nostdlib $(RT_OBJ) -o $@

build/obj/rt_nucleo.o: runtime/duna_rt.c runtime/ventana.h runtime/sandstorm.h | build/obj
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
hilos: all
	./tests/hilos.sh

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

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/dunac$(EXE)
	rm -rf $(DESTDIR)$(PREFIX)/lib/duna

clean:
	rm -rf build mlir/duna-opt mlir/*.inc

# Port a Windows: genera .exe con MinGW-w64 y los prueba con wine (ver tests/windows.sh).
windows: all
	./tests/windows.sh

.PHONY: all test hilos windows mlir install uninstall clean
