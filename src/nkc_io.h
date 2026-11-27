// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * nkc_io.h – I/O-Adressen des NKC, unabhängig von der CPU-Karte.
 *
 * Die NKC-Ports (Z80-Zählung 0x00..0xFF) liegen beim 68008 auf aufeinanderfolgenden
 * Adressen, beim 68000 auf jeder zweiten und beim 68020 auf jeder vierten. Üblich ist
 * daher das Schema  Adresse = (0xFFFFFF00 | Port) * CPU  (vgl. nkc.h, xmas.c):
 *   CPU = 1 (68008):  0xFFFFFF70
 *   CPU = 2 (68000):  0xFFFFFF70 * 2 = 0xFFFFFEE0   (32-Bit-Überlauf ist gewollt)
 *   CPU = 4 (68020):  0xFFFFFF70 * 4 = 0xFFFFFDC0
 *
 * CPU wird vom Makefile gesetzt (make CPU=1 für den Emulator, CPU=2 für den Tang Nano).
 * Die CPU-abhängigen Strukturen aus <ndrcomp/target.h> (fest auf 68000) werden für
 * Hardwarezugriffe bewusst NICHT verwendet.
 */
#ifndef NKC_IO_H
#define NKC_IO_H

#include <stdint.h>

#ifndef CPU
#define CPU 2
#endif

#if CPU != 1 && CPU != 2 && CPU != 4
#error "CPU muss 1 (68008), 2 (68000) oder 4 (68020) sein"
#endif

#define NKC_IO_ADDR(port)  ((uint32_t)((0xFFFFFF00UL | (uint32_t)(port)) * (uint32_t)CPU))
#define NKC_IO(port)       (*(volatile uint8_t *)NKC_IO_ADDR(port))

/* Ports (Z80-Zählung) */
#define PORT_IOE_A       0x30   /* IOE: Eingabeport A (Joystick) */
#define PORT_IOE_B       0x31   /* IOE: Eingabeport B */
#define PORT_SOUND_ADR   0x50   /* AY-3-8910 Registerauswahl */
#define PORT_SOUND_DATA  0x51   /* AY-3-8910 Daten */
#define PORT_GDP_PAGE    0x60   /* Bit 7-6 Schreibseite, Bit 5-4 Leseseite, Bit 0 RMW */
#define PORT_GDP_SCROLL  0x61   /* Hardscroll */
#define PORT_KEY_DATA    0x68   /* Tastatur */
#define PORT_KEY_DIP     0x69   /* DIL-Schalter der KEY-Karte */
#define PORT_GDP         0x70   /* EF9366-Register 0x70..0x7F */
#define PORT_COL_FG      0xA0   /* Farb-GDP: Vordergrundfarbe */
#define PORT_COL_BG      0xA1   /* Farb-GDP: Hintergrundfarbe */
#define PORT_CLUT_ADR    0xA4   /* Farb-GDP: CLUT-Index */
#define PORT_CLUT_R      0xA5   /* Farb-GDP: CLUT Rot */
#define PORT_CLUT_B      0xA6   /* Farb-GDP: CLUT Blau (übernimmt den Eintrag) */
#define PORT_CLUT_G      0xA7   /* Farb-GDP: CLUT Grün */

#endif /* NKC_IO_H */
