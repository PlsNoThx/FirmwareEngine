# Build: make FONT=/path/to/font8x8_basic.h  (public domain, github.com/dhepper/font8x8)
CA65 ?= ca65
LD65 ?= ld65
FONT ?= tools/font8x8_basic.h

build/chord-box.nes: src/chords.s src/apps.s src/nes.cfg build/gen.inc build/chr.bin build/dpcm.inc build/dpcm.bin
	$(CA65) -I build -o build/chords.o src/chords.s --bin-include-dir build
	$(LD65) -C src/nes.cfg -o $@ build/chords.o

build/gen.inc build/chr.bin: tools/gen.py $(FONT)
	mkdir -p build
	python3 tools/gen.py $(FONT) build

build/dpcm.inc build/dpcm.bin: tools/drums.py
	mkdir -p build
	python3 tools/drums.py build

clean:
	rm -rf build
