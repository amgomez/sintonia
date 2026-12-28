# Sintonía para Linux. `make` compila ./sintonia, que se lanza desde aquí mismo (sin instalar nada).
# src/dsp es la biblioteca común de procesado de señal; src/mbe es el sintetizador MBE (ISC);
# src/rnnoise es el supresor de ruido neuronal RNNoise (BSD-3-Clause); src, los modos, el motor y la web.
CXX ?= g++
CC ?= gcc
CXXFLAGS ?= -O3 -march=native -fno-math-errno -fopenmp-simd -std=gnu++23 -Wall -Wextra -Wno-unused-parameter -g
CFLAGS_C ?= -O3 -march=native -w -g
CPPFLAGS += -Isrc -Isrc/dsp -Isrc/mbe -Isrc/rnnoise $(shell pkg-config --cflags libhackrf fftw3f)
LDLIBS += $(shell pkg-config --libs libhackrf fftw3f) -lpthread

FUENTES := $(wildcard src/*.cpp src/dsp/*.cpp)
FUENTES_MBE := $(wildcard src/mbe/*.c)
FUENTES_RNN := $(wildcard src/rnnoise/*.c)
OBJETOS := $(FUENTES:src/%.cpp=obj/%.o) $(FUENTES_MBE:src/%.c=obj/%.o) $(FUENTES_RNN:src/%.c=obj/%.o)
CABECERAS := $(wildcard src/*.h src/dsp/*.h)
WEB := $(wildcard web/*)

sintonia: $(OBJETOS)
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDLIBS)

obj/mbe/%.o: src/mbe/%.c src/mbe/mbelib.h src/mbe/config.h
	@mkdir -p $(dir $@)
	$(CC) -Isrc/mbe $(CFLAGS_C) -c -o $@ $<

obj/rnnoise/%.o: src/rnnoise/%.c src/rnnoise/rnnoise.h
	@mkdir -p $(dir $@)
	$(CC) -Isrc/rnnoise $(CFLAGS_C) -c -o $@ $<

obj/%.o: src/%.cpp $(CABECERAS)
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c -o $@ $<

obj/web.o: $(WEB)

clean:
	rm -rf obj sintonia

.PHONY: clean
