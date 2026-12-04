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

clean:
	rm -rf build

.PHONY: all test hilos clean
