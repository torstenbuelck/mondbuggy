// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * gdp.h – direkter Zugriff auf die GDP64 (EF9366-kompatibel).
 *
 * Bildschirm 512 × 256 Punkte, Ursprung links UNTEN (y wächst nach oben).
 * Befehle und Register laut 68k-NKCEmu (gdp64.c), xmas.c (Andi/smed) und
 * den VHDL-Quellen der FPGA-GDP (gdp_top.vhd).
 *
 * Diese Schicht kennt keine Farben und keine Spielobjekte – das macht gfx.c.
 */
#ifndef NKC_GDP_H
#define NKC_GDP_H

#include <stdbool.h>
#include <stdint.h>
#include "nkc_io.h"

#define GDP_WIDTH   512
#define GDP_HEIGHT  256

#define GDP_REG(n)  NKC_IO(PORT_GDP + (n))

/* Register-Nummern (Offset zu PORT_GDP) */
#define GDP_R_CMD     0   /* schreiben: Befehl, lesen: Status */
#define GDP_R_CTRL1   1
#define GDP_R_CTRL2   2   /* Bit 1-0: Linienstil */
#define GDP_R_CSIZE   3   /* Zeichengröße: Bit 7-4 X-Faktor, Bit 3-0 Y-Faktor */
#define GDP_R_DELTAX  5
#define GDP_R_DELTAY  7
#define GDP_R_XH      8
#define GDP_R_XL      9
#define GDP_R_YH     10
#define GDP_R_YL     11

/* Statusbits */
#define GDP_ST_VSYNC  0x02
#define GDP_ST_READY  0x04

/* Befehle */
#define GDP_C_PEN     0x00   /* Stift (zeichnen) */
#define GDP_C_ERASER  0x01   /* Radierer (löschen) */
#define GDP_C_PENDOWN 0x02
#define GDP_C_PENUP   0x03
#define GDP_C_CLS     0x04   /* Schreibseite löschen */

/* Linienstile (CTRL2 Bit 1-0) */
#define GDP_STYLE_SOLID    0
#define GDP_STYLE_DOTTED   1
#define GDP_STYLE_DASHED   2
#define GDP_STYLE_DOTDASH  3

static inline void gdp_wait(void)
{
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_READY)) {}
}

static inline void gdp_cmd(uint8_t c)
{
    gdp_wait();
    GDP_REG(GDP_R_CMD) = c;
}

/* Stift setzen (inline: wird für jeden Strich, jedes Rad, jeden Trümmer gebraucht) */
static inline void gdp_moveto(int16_t x, int16_t y)
{
    gdp_wait();
    GDP_REG(GDP_R_XH) = (uint8_t)((uint16_t)x >> 8);
    GDP_REG(GDP_R_XL) = (uint8_t)x;
    GDP_REG(GDP_R_YH) = (uint8_t)((uint16_t)y >> 8);
    GDP_REG(GDP_R_YL) = (uint8_t)y;
}

/*
 * Vektor vom aktuellen Stift aus (|dx|, |dy| <= 255). Danach steht der Stift auf dem
 * Endpunkt (gdp_decoder.vhd: XPos/YPos += delta). Befehle 0x10..0x17:
 *   0x10 +x   0x11 +x+y   0x12 +y   0x13 -x+y
 *   0x14 -y   0x15 +x-y   0x16 -x   0x17 -x-y
 * x0/y0 = aktuelle Stiftposition; nur der Emulator braucht sie (CPU=1): Er führt den
 * Stift bei waagerechten/senkrechten Vektoren nicht mit.
 */
static inline void gdp_rel(int16_t x0, int16_t y0, int16_t dx, int16_t dy)
{
    uint8_t c, ax, ay;
    if (dy == 0) {
        ay = 0;
        if (dx < 0) { ax = (uint8_t)-dx; c = 0x16; } else { ax = (uint8_t)dx; c = 0x10; }
    } else if (dx == 0) {
        ax = 0;
        if (dy < 0) { ay = (uint8_t)-dy; c = 0x14; } else { ay = (uint8_t)dy; c = 0x12; }
    } else {
        c = 0x11;
        ax = (uint8_t)dx;
        ay = (uint8_t)dy;
        if (dx < 0) { ax = (uint8_t)-dx; c = 0x13; }
        if (dy < 0) { ay = (uint8_t)-dy; c += 4; }
    }
    gdp_wait();
#if CPU == 1
    GDP_REG(GDP_R_XH) = (uint8_t)((uint16_t)x0 >> 8);
    GDP_REG(GDP_R_XL) = (uint8_t)x0;
    GDP_REG(GDP_R_YH) = (uint8_t)((uint16_t)y0 >> 8);
    GDP_REG(GDP_R_YL) = (uint8_t)y0;
#else
    (void)x0; (void)y0;
#endif
    GDP_REG(GDP_R_DELTAX) = ax;
    GDP_REG(GDP_R_DELTAY) = ay;
    GDP_REG(GDP_R_CMD) = c;
}

/*
 * Vektor mit fertigem Befehl c (0x10..0x17) und Beträgen ax/ay, z. B. aus einer
 * vorberechneten Tabelle: spart die Fallunterscheidung von gdp_rel. x0/y0 = Stift,
 * nur für den Emulator (CPU=1).
 */
static inline void gdp_vec(int16_t x0, int16_t y0, uint8_t ax, uint8_t ay, uint8_t c)
{
    gdp_wait();
#if CPU == 1
    GDP_REG(GDP_R_XH) = (uint8_t)((uint16_t)x0 >> 8);
    GDP_REG(GDP_R_XL) = (uint8_t)x0;
    GDP_REG(GDP_R_YH) = (uint8_t)((uint16_t)y0 >> 8);
    GDP_REG(GDP_R_YL) = (uint8_t)y0;
#else
    (void)x0; (void)y0;
#endif
    GDP_REG(GDP_R_DELTAX) = ax;
    GDP_REG(GDP_R_DELTAY) = ay;
    GDP_REG(GDP_R_CMD) = c;
}

void gdp_init(void);
/* Strecke ohne Clipping; Koordinaten müssen auf dem Bildschirm liegen. */
void gdp_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1);
void gdp_style(uint8_t style);
uint8_t gdp_get_style(void);
void gdp_text(int16_t x, int16_t y, uint8_t csize, const char *s);
void gdp_pages(uint8_t write_page, uint8_t show_page);
void gdp_clear(void);   /* löscht die aktuelle Schreibseite */

/* VSync: einmal prüfen, ob das Statusbit wechselt (Ersatz, falls nicht). */
bool gdp_probe_vsync(void);
void gdp_wait_vsync(void);   /* nur aufrufen, wenn gdp_probe_vsync() true lieferte */

#endif /* NKC_GDP_H */
