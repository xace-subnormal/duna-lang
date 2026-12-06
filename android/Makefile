# dunac para Android (aarch64), con el runtime para dunac jit adentro. Se usa desde la
# raíz del repositorio: make -f android/Makefile. Necesita LLVM para Android
# (android/llvm.sh) y el entorno de ~/android-toolchain (ver android/README.md).
ANDROID_TOOLCHAIN ?= $(HOME)/android-toolchain
LLVM_ANDROID ?= $(ANDROID_TOOLCHAIN)/llvm-android
NM ?= llvm-nm
CXX := android/bin/aarch64-clang++
CC := android/bin/aarch64-clang
O := build/android/obj

# Páginas de 16 KB: lo piden Android 15 y Google Play.
PAGINAS := -Wl,-z,max-page-size=16384
CXXFLAGS := -O2 -std=c++17 -fPIC -Wall -Wextra -Wno-unused-parameter -isystem $(LLVM_ANDROID)/include
CFLAGS := -O2 -fPIC -std=c11 -Wall -Wextra -DDUNA_JIT -Dmain=duna_rt_main

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:src/%.cpp=$(O)/%.o)
RT := $(O)/rtjit_duna_rt.o $(O)/rtjit_ventana.o $(O)/rtjit_sandstorm.o
LLVM_LIBS = -Wl,--start-group $(wildcard $(LLVM_ANDROID)/lib/libLLVM*.a) -Wl,--end-group

all: build/android/dunac build/android/libmain.so

# El ejecutor (APK): dunac como biblioteca, con SDL_main en android/ejecutor/main.cpp.
# Usa la libc++ compartida, la misma que libSDL3.so.
OBJ_LIB := $(filter-out $(O)/main.o,$(OBJ)) $(O)/main_lib.o $(O)/ejecutor.o

build/android/libmain.so: $(OBJ_LIB) $(RT) $(O)/rtjit_simbolos.o android/ejecutor/exporta.map
	$(CXX) -shared -Wl,-z,defs -Wl,--version-script=android/ejecutor/exporta.map -Wl,--gc-sections \
	    -Wl,--exclude-libs,ALL -Wl,--icf=all -Wl,-O2 $(filter %.o,$^) -o $@ $(LLVM_LIBS) -ldl -lm -llog $(PAGINAS)

$(O)/main_lib.o: src/main.cpp src/*.h src/*.inc | $(O)
	$(CXX) $(CXXFLAGS) -Dmain=dunac_main -c $< -o $@

$(O)/ejecutor.o: android/ejecutor/main.cpp | $(O)
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/android/dunac: $(OBJ) $(RT) $(O)/rtjit_simbolos.o
	$(CXX) $^ -o $@ $(LLVM_LIBS) -static-libstdc++ -ldl -lm -llog $(PAGINAS)

$(O)/%.o: src/%.cpp src/*.h src/*.inc | $(O)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(O)/rtjit_%.o: runtime/%.c runtime/*.h runtime/*.inc | $(O)
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/rtjit_simbolos.c: $(RT)
	$(NM) -g --defined-only $(RT) | awk '$$3 ~ /^duna_/ && $$3 != "duna_rt_main" { print $$3 }' | sort -u | \
	  awk 'BEGIN { print "// Generado por android/Makefile: los símbolos del runtime para dunac jit." } \
	       { n[NR] = $$1; print "extern char " $$1 "[];" } \
	       END { print "const struct { const char *nombre; void *dir; } duna_rt_simbolos[] = {"; \
	             for (i = 1; i <= NR; i++) print "    {\"" n[i] "\", (void *)" n[i] "},"; print "    {0, 0}};" }' > $@

$(O)/rtjit_simbolos.o: $(O)/rtjit_simbolos.c
	$(CC) -O2 -fPIC -c $< -o $@

$(O):
	mkdir -p $@

.PHONY: all
