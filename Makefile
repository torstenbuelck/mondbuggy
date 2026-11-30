# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Torsten Bülck und Claude
# Makefile – Mondbuggy für den NKC (68000/68008 unter JADOS)
#
#   make                 CPU=2 (68000, Tang Nano)  -> build/cpu2/buggy.68k
#   make CPU=1           68008 (Emulator)          -> build/cpu1/buggy.68k
#   make CPU=2 REC=1     68000 mit originaler GDP  -> build/cpu2r/buggy.68k
#   make emu             CPU=1 bauen, BUGGY.68K und IOETEST.68K ins Emulator-Image
#   make ioetest         Diagnoseprogramm für die IOE-Ports (build/cpuN/ioetest.68k)
#   make formen          Probebild der geplanten Gegner (build/cpuN/formen.68k)
#   make seiten          Seitentest für echte GDPs (build/cpuN/seiten.68k)
#   make transfer-formen CPU=2 bauen und FORMEN.68K zum NKC
#   make transfer        CPU=2 bauen und per dl.py zum NKC (rs232d muss dort laufen)
#   make music           music/theme.txt -> music/theme.vgm (eigene Komposition)
#   make MUSIC=x.vgm     andere AY-VGM als Spielmusik einbauen
#   make clean
#
# Pfade lassen sich überschreiben, z. B.  make TOOLCHAIN=/opt/m68k-gcc

CPU       ?= 2
TOOLCHAIN ?= $(HOME)/Developer/toolchains/m68k-gcc
NKC_COMMON = $(TOOLCHAIN)/nkc_common/
PREFIX    ?= $(TOOLCHAIN)/bin/m68k-linux-

# Laufwerk 2: im Emulator (Projektdiskette; Laufwerk 1: ist die JADOS-Systemdiskette)
EMU_IMG   ?= $(HOME)/Developer/toolchains/68k-NKCEmu-extra/jados/buggy_b.img
JADOSIMG  ?= $(HOME)/Developer/NKC/jadosimg/jadosimg.py
MUSIC     ?= music/theme.vgm
# Tang Nano 20K: if01 des SIPEED USB Debugger (if00 = JTAG)
PORT      ?= /dev/ttyUSB1
BAUD      ?= 115200

CC      = $(PREFIX)gcc
OBJCOPY = $(PREFIX)objcopy
OBJDUMP = $(PREFIX)objdump
SIZE    = $(PREFIX)size

# REC=1: Seiten radieren statt löschen (originale GDP, siehe gdp.h). Standard bei CPU=1
# (68008, nur originale GDP); CPU=2 ohne, weil jedes Mitschreiben auf dem Tang Nano Zeit
# kostet – make CPU=2 REC=1 baut nach build/cpu2r (echter 68000 mit originaler GDP).
ifeq ($(CPU),1)
  REC ?= 1
else
  REC ?= 0
endif

TARGET  = buggy
BUILD   = build/cpu$(CPU)
ifeq ($(CPU)$(REC),10)
  BUILD = build/cpu1n
endif
ifneq ($(CPU),1)
  ifeq ($(REC),1)
    BUILD = build/cpu$(CPU)r
  endif
endif
OBJDIR  = $(BUILD)/obj

ifeq ($(CPU),4)
  CPUFLAGS = -m68020 -msoft-float
else
  CPUFLAGS = -m68000
endif

CFLAGS  = -O2 $(CPUFLAGS) -Wall -Wextra -fomit-frame-pointer -nostartfiles -std=gnu99 \
          -Dndrcomp -DUSE_JADOS -DCPU=$(CPU) -DGDP_REC=$(REC) -I$(NKC_COMMON) -Isrc
# rm_ram1.ld verlangt STARTUP(obj/crt0.o) -> über -L$(BUILD) gefunden
LDFLAGS = -T $(NKC_COMMON)rm_ram1.ld -L$(BUILD) -Wl,-Map,$(BUILD)/$(TARGET).map

SRCS = src/main.c src/game.c src/shapes.c src/gfx.c src/gdp.c src/timer.c src/sound.c src/input.c src/prof.c \
       src/hiscore.c
OBJS = $(patsubst src/%.c,$(OBJDIR)/%.o,$(SRCS)) $(OBJDIR)/music.o
# Name der VGM steckt im Dateinamen -> Wechsel über MUSIC= baut sicher neu
MUSIC_C = build/music_$(basename $(notdir $(MUSIC))).c
HDRS = $(wildcard src/*.h)

.PHONY: all clean emu transfer transfer-ioetest transfer-formen music ioetest formen seiten sim

all: $(BUILD)/$(TARGET).68k

$(OBJDIR):
	mkdir -p $@

$(OBJDIR)/crt0.o: $(NKC_COMMON)crt0.c | $(OBJDIR)
	$(CC) $(CFLAGS) -Wno-extra -c -o $@ $<

$(OBJDIR)/%.o: src/%.c $(HDRS) Makefile | $(OBJDIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(MUSIC_C): $(MUSIC) tools/vgm2c.py
	mkdir -p build
	python3 tools/vgm2c.py $(MUSIC) $@

$(OBJDIR)/music.o: $(MUSIC_C) | $(OBJDIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(BUILD)/$(TARGET).elf: $(OBJS) $(OBJDIR)/crt0.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS)
	$(OBJDUMP) -S $@ > $(BUILD)/$(TARGET).lst
	$(SIZE) $@

$(BUILD)/%.68k: $(BUILD)/%.elf
	$(OBJCOPY) --output-target=binary $< $@

# Diagnoseprogramm IOETEST
IOETEST_OBJS = $(OBJDIR)/ioetest.o $(OBJDIR)/gfx.o $(OBJDIR)/gdp.o $(OBJDIR)/timer.o

ioetest: $(BUILD)/ioetest.68k

$(BUILD)/ioetest.elf: $(IOETEST_OBJS) $(OBJDIR)/crt0.o
	$(CC) $(CFLAGS) -T $(NKC_COMMON)rm_ram1.ld -L$(BUILD) -Wl,-Map,$(BUILD)/ioetest.map -o $@ $(IOETEST_OBJS)
	$(SIZE) $@

# Seitentest SEITEN (Seitenumschaltung und Löschbefehl auf echter GDP)
SEITEN_OBJS = $(OBJDIR)/seitentest.o $(OBJDIR)/gdp.o

seiten: $(BUILD)/seiten.68k

$(BUILD)/seiten.elf: $(SEITEN_OBJS) $(OBJDIR)/crt0.o
	$(CC) $(CFLAGS) -T $(NKC_COMMON)rm_ram1.ld -L$(BUILD) -Wl,-Map,$(BUILD)/seiten.map -o $@ $(SEITEN_OBJS)

# Probebild der Gegnerformen FORMEN
FORMEN_OBJS = $(OBJDIR)/formen.o $(OBJDIR)/shapes.o $(OBJDIR)/gfx.o $(OBJDIR)/gdp.o $(OBJDIR)/timer.o $(OBJDIR)/input.o

formen: $(BUILD)/formen.68k

$(BUILD)/formen.elf: $(FORMEN_OBJS) $(OBJDIR)/crt0.o
	$(CC) $(CFLAGS) -T $(NKC_COMMON)rm_ram1.ld -L$(BUILD) -Wl,-Map,$(BUILD)/formen.map -o $@ $(FORMEN_OBJS)
	$(SIZE) $@

emu:
	$(MAKE) CPU=1 all ioetest formen
	$(JADOSIMG) $(EMU_IMG) put build/cpu1/$(TARGET).68k BUGGY.68K
	$(JADOSIMG) $(EMU_IMG) put build/cpu1/ioetest.68k IOETEST.68K
	$(JADOSIMG) $(EMU_IMG) put build/cpu1/formen.68k FORMEN.68K

# Übertragung zum NKC (dort vorher rs232d starten). dl.py überträgt den Dateinamen
# ohne Pfad, deshalb erst unter dem JADOS-Namen in build/cpu2/up/ ablegen.
transfer:
	$(MAKE) CPU=2 all ioetest
	mkdir -p build/cpu2/up
	cp build/cpu2/$(TARGET).68k build/cpu2/up/BUGGY.68K
	python3 tools/dl.py -p $(PORT) -b $(BAUD) -u build/cpu2/up/BUGGY.68K

transfer-ioetest:
	$(MAKE) CPU=2 ioetest
	mkdir -p build/cpu2/up
	cp build/cpu2/ioetest.68k build/cpu2/up/IOETEST.68K
	python3 tools/dl.py -p $(PORT) -b $(BAUD) -u build/cpu2/up/IOETEST.68K

transfer-formen:
	$(MAKE) CPU=2 formen
	mkdir -p build/cpu2/up
	cp build/cpu2/formen.68k build/cpu2/up/FORMEN.68K
	python3 tools/dl.py -p $(PORT) -b $(BAUD) -u build/cpu2/up/FORMEN.68K

music: music/theme.vgm

music/theme.vgm: music/theme.txt tools/song2vgm.py
	python3 tools/song2vgm.py $< $@

# Simulation der Spiellogik auf dem Pi (Autopilot-/Regeltests ohne Emulator).
# game.c wird mit den Attrappen aus tools/sim übersetzt (dort statt gfx.h/sound.h …).
sim: build/sim/sim
build/sim/sim: tools/sim/sim.c tools/sim/*.h src/game.c src/game.h src/input.h
	mkdir -p build/sim
	cp src/game.c src/game.h src/input.h tools/sim/*.h build/sim/
	gcc -O2 -Wall -std=gnu99 -o $@ -I build/sim tools/sim/sim.c

clean:
	rm -rf build
