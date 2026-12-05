LLVM_CONFIG ?= llvm-config
CXX ?= c++
CC ?= cc

LLVM_INC := $(shell $(LLVM_CONFIG) --includedir)
LLVM_LD  := $(shell $(LLVM_CONFIG) --ldflags) $(shell $(LLVM_CONFIG) --libs core irreader asmparser passes target native) $(shell $(LLVM_CONFIG) --system-libs)

CXXFLAGS ?= -O2 -g
CXXFLAGS += -std=c++17 -Wall -Wextra -Wno-unused-parameter -isystem $(LLVM_INC)
CFLAGS ?= -O2

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=build/obj/%.o)

all: build/dunac build/duna_rt.o

build/dunac: $(OBJ)
	$(CXX) $(OBJ) -o $@ $(LLVM_LD)

build/obj/%.o: src/%.cpp src/*.h | build/obj
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/duna_rt.o: runtime/duna_rt.c | build
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -c $< -o $@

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

clean:
	rm -rf build mlir/duna-opt mlir/*.inc

.PHONY: all test hilos mlir clean
