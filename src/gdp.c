// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * gdp.c – direkter Zugriff auf die GDP64 (EF9366-kompatibel).
 */
#include "gdp.h"
#include "nkc/nkc.h"     /* _gettime: Echtzeituhr */

static uint8_t ctrl2_shadow;

/*
 * Löschen mit abgeschaltetem Bild (CTRL1 Bit 2, laut gdp_decoder.vhd „vidEnable =
 * not Ctrl1(2)“). Gemessen am 68008 mit originaler GDP (SEITEN.68K, 28.11.2026): Der
 * Löschbefehl trifft dort ohne Bit 2 die *angezeigte* Seite, mit Bit 2 die
 * Schreibseite – so löscht auch das Grundprogramm (CTRL1 Bit 2, 0x06, warten, Bit 2
 * zurück). Die FPGA-GDP löscht immer die Schreibseite; dort bleibt das Bild an.
 */
static bool clear_dark;

#if GDP_REC
uint8_t *gdp_rp, *gdp_rend;     /* Protokoll der Schreibseite (gfx.c), aus = 0 */
uint8_t gdp_vs_last;
uint16_t gdp_vs_n;
#endif

bool gdp_clear_dark(void)
{
    return clear_dark;
}

/*
 * Messlauf auf dem Tang Nano: Registerzugriffe sind billig, teuer ist jeder CPU-Befehl
 * (68000 @ 10 MHz ≈ 0,7 Mio. Befehle/s, eine Linie über gdp_line ≈ 60 Befehle ≈ 81 µs).
 * Vergleiche „Register schon richtig?“ kosten mehr, als ein Schreibzugriff spart.
 * Für Linienzüge gibt es deshalb gdp_rel() (gdp.h) ohne Positionsregister.
 */

void gdp_init(void)
{
    clear_dark = !(gp_system() & GDP_FPGA);
    gdp_cmd(GDP_C_PEN);
    gdp_cmd(GDP_C_PENDOWN);
    ctrl2_shadow = 0;
    gdp_wait();
    GDP_REG(GDP_R_CTRL2) = ctrl2_shadow;
}

/*
 * Strecke mit absoluter Startposition. Vektorbefehle siehe gdp_rel().
 * DELTAX/DELTAY sind 8 Bit, längere Strecken werden geteilt.
 */
void gdp_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    int16_t dx = x1 - x0;
    int16_t dy = y1 - y0;
    int16_t adx = dx < 0 ? -dx : dx;
    int16_t ady = dy < 0 ? -dy : dy;

    if (adx > 255 || ady > 255) {
        int16_t xm = x0 + dx / 2;
        int16_t ym = y0 + dy / 2;
        gdp_line(x0, y0, xm, ym);
        gdp_line(xm, ym, x1, y1);
        return;
    }
    gdp_moveto(x0, y0);
    gdp_rel(x0, y0, dx, dy);
}

uint8_t gdp_get_style(void)
{
    return ctrl2_shadow & 0x03;
}

uint8_t gdp_get_ctrl2(void)
{
    return ctrl2_shadow;
}

void gdp_set_ctrl2(uint8_t c2)
{
    ctrl2_shadow = c2;
    gdp_wait();
    GDP_REG(GDP_R_CTRL2) = c2;
}

void gdp_style(uint8_t style)
{
    uint8_t c2 = (uint8_t)((ctrl2_shadow & ~0x03) | (style & 0x03));
    if (c2 == ctrl2_shadow)
        return;
    gdp_set_ctrl2(c2);
}

void gdp_text(int16_t x, int16_t y, uint8_t csize, const char *s)
{
    gdp_moveto(x, y);
    gdp_rec2(GDP_L_CSIZE, csize);
    GDP_REG(GDP_R_CSIZE) = csize;
    while (*s) {
        char ch = *s++;
        if (ch >= 0x20 && ch <= 0x7E) {
#if GDP_REC
            uint8_t *p = gdp_rp;
            if (p < gdp_rend) {
                *p++ = (uint8_t)ch;
                gdp_rp = p;
            }
#endif
            gdp_cmd((uint8_t)ch);
        }
    }
}

void gdp_pages(uint8_t write_page, uint8_t show_page)
{
    gdp_wait();
    NKC_IO(PORT_GDP_PAGE) = (uint8_t)(((write_page & 3) << 6) | ((show_page & 3) << 4));
}

void gdp_clear(void)
{
    if (!clear_dark) {
        gdp_cmd(GDP_C_CLS);         /* läuft neben der Logik weiter */
        return;
    }
    /* Bit 2 muss bis zum Ende des Löschens stehen bleiben: hier warten */
    gdp_wait();
    GDP_REG(GDP_R_CTRL1) |= 0x04;
    GDP_REG(GDP_R_CMD) = GDP_C_CLS;
    gdp_wait();
    GDP_REG(GDP_R_CTRL1) &= (uint8_t)~0x04;
}

/*
 * Ob die GDP ein VSync-Bit liefert: den Status lesen, bis das Bit einmal gesetzt und
 * einmal gelöscht war. Es ist je Bild nur ~0,1 ms gesetzt (Tang Nano: 4 von 628 Zeilen).
 *
 * Begrenzt wird nach Zeit (Echtzeituhr: zweiter Sekundenwechsel, also 1–2 s), nicht nach
 * der Zahl der Lesezugriffe: Früher waren es fest 200000 – auf dem 68000 ~1,5 s, auf
 * einem 68020 mit 40 MHz und Cache womöglich kürzer als ein Bild. Dann fehlte der VSync,
 * der Ersatztakt griff und das Spiel lief viel zu schnell. Mit VSync endet die Probe nach
 * höchstens einem Bild. Die Höchstzahl gilt nur, falls die Uhr steht.
 */
#define PROBE_MAX 2000000UL

bool gdp_probe_vsync(void)
{
    bool seen_on = false, seen_off = false;
    time_t t0 = _gettime();
    uint8_t ticks = 0;
    for (uint32_t i = 1; !(seen_on && seen_off); i++) {
        if (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC)
            seen_on = true;
        else
            seen_off = true;
        if ((i & 0x3FF) == 0) {             /* Uhr nur ab und zu fragen (Trap) */
            time_t t = _gettime();
            if (t != t0) {
                t0 = t;
                if (++ticks >= 2)
                    break;
            }
            if (i >= PROBE_MAX)
                break;
        }
    }
    return seen_on && seen_off;
}

void gdp_wait_vsync(void)
{
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}     /* laufende Austastung abwarten */
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC)) {}  /* Beginn der nächsten */
}
