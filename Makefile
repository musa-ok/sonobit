# amodem - akustik modem
#   make            -> build/amodem (PortAudio ile)
#   make NOAUDIO=1  -> ses desteği olmadan (yalnızca WAV ve benzetim)
#   make test       -> birim + uçtan uca testler
#   make results    -> results/*.csv ölçümleri

CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -Wno-gnu-zero-variadic-macro-arguments
LDLIBS  := -lm

CORE := src/config.c src/crc.c src/fec.c src/frame.c src/modem.c src/wav.c \
        src/channel.c src/arq.c src/bench.c
HDRS := $(wildcard src/*.h)

ifeq ($(NOAUDIO),1)
  AUDIO_CFLAGS := -DAM_NO_AUDIO
  AUDIO_LIBS   :=
else
  AUDIO_CFLAGS := $(shell pkg-config --cflags portaudio-2.0 2>/dev/null || echo -I$$(brew --prefix portaudio)/include)
  AUDIO_LIBS   := $(shell pkg-config --libs portaudio-2.0 2>/dev/null || echo -L$$(brew --prefix portaudio)/lib -lportaudio)
endif

all: build/amodem

build:
	mkdir -p build

build/amodem: $(CORE) src/audio.c src/main.c $(HDRS) | build
	$(CC) $(CFLAGS) $(AUDIO_CFLAGS) -o $@ $(CORE) src/audio.c src/main.c $(AUDIO_LIBS) $(LDLIBS)

build/test_amodem: $(CORE) tests/test_amodem.c $(HDRS) | build
	$(CC) $(CFLAGS) -o $@ $(CORE) tests/test_amodem.c $(LDLIBS)

test: build/test_amodem
	./build/test_amodem

results: build/amodem
	mkdir -p results
	./build/amodem bench ber -o results/ber.csv
	./build/amodem bench fer -o results/fer.csv --trials 200
	./build/amodem bench arq -o results/arq.csv --trials 6
	./build/amodem bench echo -o results/echo.csv --trials 150
	./build/amodem bench echo -f 1600 -o results/echo_f1600.csv --trials 150

oneri:
	cp results/*.csv docs/sablon/data/
	cd docs/sablon && tectonic 240309005_OK.tex
	cp docs/sablon/240309005_OK.pdf .

clean:
	rm -rf build

.PHONY: all test results oneri clean
