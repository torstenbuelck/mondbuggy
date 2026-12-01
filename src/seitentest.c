// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * seitentest.c – SEITEN.68K: Seitenumschaltung und Löschbefehl auf echter GDP prüfen.
 *
 * Anlass (28.11.2026): Am 68008 mit originaler GDP blieb im Spiel der Schirm schwarz,
 * Musik und Logik liefen. Verdacht: Der Löschbefehl 0x04 löscht dort nicht die
 * Schreibseite (wie FPGA-GDP und Emulator), sondern die angezeigte Seite. Das
 * Grundprogramm löscht beim Start jede Seite mit Schreib- = Anzeigeseite, Befehl 0x06
 * und CTRL1 Bit 2 gesetzt.
 *
 * Ergebnis am 68008: 0x04 löscht dort die angezeigte Seite. Jetzt (Seitentest 2) vier
 * Löscharten, je zwei Schritte (Taste, direkt gelesen). Seitentest 3 (29.11.2026): fünfte
 * Löschart wie GP-Funktion CLRINVIS (17): Radierer, 4×4-Block mit Faktor 16 = 64×64,
 * 8 × 4 Blöcke (Hinweis Andi, Forum #36; Routine im GP 68008 bei 0x6810). Seite 0 trägt links einen
 * Kasten „SEITE 0“, Seite 1 rechts „SEITE 1“. Was man in welchem Schritt sieht,
 * notieren; am Ende steht die Deutung auf dem Schirm. Mit -V nur der VSync-Test
 * (Seitentest 4, siehe vsync_test).
 */
#include <stdio.h>
#include "nkc/nkc.h"

#include "gdp.h"
#include "nkc_io.h"

static void box(int16_t x, int16_t y, int16_t w, int16_t h)
{
    gdp_line(x, y, x + w, y);
    gdp_line(x + w, y, x + w, y + h);
    gdp_line(x + w, y + h, x, y + h);
    gdp_line(x, y + h, x, y);
}

static void draw_page(uint8_t p, const char *txt)
{
    int16_t x = p ? 280 : 20;
    box(x, 60, 210, 120);
    gdp_line(x, 60, x + 210, 180);      /* Diagonale: auch ohne Text erkennbar */
    gdp_text((int16_t)(x + 20), 110, 0x33, txt);
}

/*
 * Löschbefehl in vier Spielarten: 0x04 oder 0x06, jeweils ohne/mit CTRL1 Bit 2. Das
 * Grundprogramm 68008 löscht mit CTRL1 Bit 2 und 0x06 (Routine bei 0x67B2).
 */
/*
 * Wie CLRINVIS im GP 7.10r7: Radierer, Stift ab, Linienstil/Neigung 0, CSIZE 0 (= Faktor
 * 16), Befehl 0x0B (4×4-Block, schiebt X weiter). Gibt die Statusabfragen beim Warten
 * zurück (Messung).
 */
static uint32_t clear_blocks(void)
{
    uint32_t n = 0;
    gdp_wait();
    uint8_t ctrl2 = GDP_REG(GDP_R_CTRL2);
    uint8_t csize = GDP_REG(GDP_R_CSIZE);
    GDP_REG(GDP_R_CMD) = GDP_C_ERASER;
    gdp_wait();
    GDP_REG(GDP_R_CMD) = GDP_C_PENDOWN;
    gdp_wait();
    GDP_REG(GDP_R_CTRL2) = (uint8_t)(ctrl2 & 0xF0);
    GDP_REG(GDP_R_CSIZE) = 0;
    for (uint8_t row = 0; row < 4; row++) {
        GDP_REG(GDP_R_XH) = 0;
        GDP_REG(GDP_R_XL) = 0;
        GDP_REG(GDP_R_YH) = 0;
        GDP_REG(GDP_R_YL) = (uint8_t)(row * 64);
        for (uint8_t i = 0; i < 8; i++) {
            GDP_REG(GDP_R_CMD) = 0x0B;
            while (!(GDP_REG(GDP_R_CMD) & GDP_ST_READY))
                n++;
        }
    }
    GDP_REG(GDP_R_CMD) = GDP_C_PEN;
    gdp_wait();
    GDP_REG(GDP_R_CMD) = GDP_C_PENDOWN;
    gdp_wait();
    GDP_REG(GDP_R_CTRL2) = ctrl2;
    GDP_REG(GDP_R_CSIZE) = csize;
    return n;
}

static void clear_variant(uint8_t v)
{
    if (v == 4) {
        (void)clear_blocks();
        return;
    }
    uint8_t cmd = (v & 1) ? 0x06 : 0x04;
    gdp_wait();
    if (v & 2)
        GDP_REG(GDP_R_CTRL1) |= 0x04;
    GDP_REG(GDP_R_CMD) = cmd;
    gdp_wait();
    if (v & 2)
        GDP_REG(GDP_R_CTRL1) &= (uint8_t)~0x04;
}

/*
 * Auf eine Taste warten – direkt an der KEY-Karte, nicht über gp_ci: Das Grundprogramm
 * stellt beim Warten selbst die GDP-Seiten um (Cursor-Blinken; erster Lauf am 68008:
 * alles blinkte). Port 0x68 Bit 7 = 0 -> Zeichen da, Lesen von 0x69 quittiert.
 * Schrittnummer nicht anzeigen (würde eine Seite verändern) – der Nutzer zählt mit.
 */
static void step(int n)
{
    (void)n;
    while (!(NKC_IO(PORT_KEY_DATA) & 0x80))
        (void)NKC_IO(PORT_KEY_DIP);         /* alte Zeichen und Wiederholungen verwerfen */
    while (NKC_IO(PORT_KEY_DATA) & 0x80) {}
    (void)NKC_IO(PORT_KEY_DIP);
}

/*
 * Dauer eines Löschbefehls ohne Uhr: Statusabfragen bis „bereit“ zählen und in
 * Bilddauern umrechnen (Abfragen zwischen zwei VSync-Anfängen). Ergebnis in 1/100 Bild.
 */
static uint32_t polls_per_frame(void)
{
    uint32_t n = 0;
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC)) {}
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC))
        n++;
    return n;
}

static uint32_t clear_polls(uint8_t v)
{
    if (v == 4)
        return clear_blocks();
    uint8_t cmd = (v & 1) ? 0x06 : 0x04;
    uint32_t n = 0;
    gdp_wait();
    if (v & 2)
        GDP_REG(GDP_R_CTRL1) |= 0x04;
    GDP_REG(GDP_R_CMD) = cmd;
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_READY))
        n++;
    if (v & 2)
        GDP_REG(GDP_R_CTRL1) &= (uint8_t)~0x04;
    return n;
}

/*
 * Beide Seiten füllen. Erster Lauf am 68008 (28.11.2026): 0x04 löscht dort die
 * *angezeigte* Seite – deshalb hier je Seite Schreib- = Anzeigeseite. Danach Seite 0
 * zeigen, Seite 1 beschreiben.
 */
static void fill(void)
{
    gdp_pages(0, 0);
    gdp_clear();
    draw_page(0, "SEITE 0");
    gdp_pages(1, 1);
    gdp_clear();
    draw_page(1, "SEITE 1");
    gdp_wait();
    gdp_pages(1, 0);
}

/*
 * VSync-Test (Seitentest 4, Aufruf SEITEN -V, 30.11.2026). Frage: Lässt sich ohne Uhr
 * und ohne FPGA-Timer erkennen, dass ein Bild länger als eine Bilddauer gebraucht hat?
 * Idee: Beim Warten auf „bereit“ steht im selben Statusregister das VSync-Bit; zählt die
 * Warteschleife dessen Anstiege mit, sieht man verpasste VSyncs – sofern das Bit lange
 * genug steht und die CPU in der Zeit überhaupt nach der GDP fragt.
 *  A) Länge des VSync-Bits: über 50 Bilder alle Statusabfragen und die mit VSync zählen.
 *  B) Striche (200 Punkte) je Bild, Anstiege nur in der Warteschleife gezählt.
 *  C) Ab dem Ende eines VSync k Striche (50 … 310 % eines Bildes) zeichnen, je 20 Mal:
 *     wie viele Anstiege sah die Warteschleife? Erwartet 0 unter 100 %, 1 bis 200 %,
 *     2 darüber. Zweite Hälfte mit einer Rechenpause ohne GDP-Zugriff (~3 ms, wie die
 *     Logik im Spiel) an wechselnder Stelle – fällt der VSync hinein, wird er verpasst.
 */
static uint8_t vs_last;
static uint16_t vs_rises;
static volatile uint16_t ram_dummy;

static inline void wait_watch(void)
{
    uint8_t s;
    do {
        s = GDP_REG(GDP_R_CMD);
        if (s & (uint8_t)~vs_last & GDP_ST_VSYNC)
            vs_rises++;
        vs_last = s;
    } while (!(s & GDP_ST_READY));
}

static void line_w(uint8_t y)
{
    wait_watch();
    GDP_REG(GDP_R_XH) = 0;
    GDP_REG(GDP_R_XL) = 20;
    GDP_REG(GDP_R_YH) = 0;
    GDP_REG(GDP_R_YL) = y;
    GDP_REG(GDP_R_DELTAX) = 200;
    GDP_REG(GDP_R_CMD) = 0x10;
}

/* bis zum Ende des nächsten VSync warten, Zähler auf null */
static void sync_fall(void)
{
    gdp_wait();
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC)) {}
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}
    vs_last = 0;
    vs_rises = 0;
}

/* Pause ohne GDP-Zugriff, etwa so lang wie n Statusabfragen */
static void cpu_pause(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        (void)ram_dummy;
}

static void vsync_test(void)
{
    gdp_pages(1, 0);
    gdp_clear();

    /* A) Länge des VSync-Bits */
    uint32_t tot = 0, hi = 0, run = 0, run_min = 0xFFFFFFFFUL, run_max = 0;
    uint32_t fr = 0, fr_min = 0xFFFFFFFFUL, fr_max = 0;
    uint16_t edges = 0;
    gdp_wait();
    while (GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC) {}
    while (!(GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC)) {}
    uint8_t last = GDP_ST_VSYNC;
    while (edges < 50) {
        uint8_t v = GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC;
        tot++;
        fr++;
        if (v) {
            hi++;
            run++;
            if (!last) {
                edges++;
                if (fr < fr_min) fr_min = fr;
                if (fr > fr_max) fr_max = fr;
                fr = 0;
            }
        } else if (last) {
            if (run < run_min) run_min = run;
            if (run > run_max) run_max = run;
            run = 0;
        }
        last = v;
    }

    /* B) Striche je Bild (über 10 Bilder) */
    sync_fall();
    uint16_t lines = 0;
    while (vs_rises < 10 && lines < 60000)
        line_w((uint8_t)(10 + (lines++ & 127)));
    uint16_t lpf = (uint16_t)(lines / 10);

    /* C) Erkennung je Arbeitsdauer */
    static const uint16_t pct[8] = { 50, 90, 110, 150, 190, 210, 290, 310 };
    uint8_t hist[2][8][4];
    uint32_t pause = tot / 50 * 3 / 20;         /* ~3 ms bei 50 Hz */
    for (uint8_t g = 0; g < 2; g++)
        for (uint8_t f = 0; f < 8; f++) {
            uint16_t k = (uint16_t)((uint32_t)lpf * pct[f] / 100);
            for (uint8_t h = 0; h < 4; h++)
                hist[g][f][h] = 0;
            for (uint8_t t = 0; t < 20; t++) {
                uint16_t at = g ? (uint16_t)((uint32_t)k * t / 20) : 0xFFFF;
                sync_fall();
                for (uint16_t i = 0; i < k; i++) {
                    if (i == at)
                        cpu_pause(pause);
                    line_w((uint8_t)(10 + (i & 127)));
                }
                wait_watch();
                hist[g][f][vs_rises > 3 ? 3 : vs_rises]++;
            }
        }

    gdp_pages(0, 0);
    gdp_clear();
    gdp_pages(1, 1);
    gdp_clear();
    gdp_pages(0, 0);
    gp_clearscreen();
    uint32_t ppf = tot / 50;
    iprintf("Seitentest 4 (VSync), CPU=%d\r\n", CPU);
    iprintf("A) Statusabfragen je Bild %lu (min %lu, max %lu), davon VSync %lu\r\n",
            (unsigned long)ppf, (unsigned long)fr_min, (unsigned long)fr_max,
            (unsigned long)(hi / 50));
    iprintf("   VSync-Bit je Bild min %lu, max %lu Abfragen = ca. %lu us bei 50 Hz\r\n",
            (unsigned long)run_min, (unsigned long)run_max,
            (unsigned long)(ppf ? hi / 50 * 20000UL / ppf : 0));
    iprintf("B) Striche (200 Punkte) je Bild: %u\r\n", lpf);
    iprintf("C) Anstiege gesehen (0/1/2/3+), je 20 Laeufe\r\n");
    iprintf("   Arbeit  ohne Pause      mit Pause ca. 3 ms\r\n");
    for (uint8_t f = 0; f < 8; f++)
        iprintf("   %3u%%   %2u %2u %2u %2u     %2u %2u %2u %2u\r\n", pct[f],
                hist[0][f][0], hist[0][f][1], hist[0][f][2], hist[0][f][3],
                hist[1][f][0], hist[1][f][1], hist[1][f][2], hist[1][f][3]);
    /* Läufe beginnen am Ende des VSync-Bits: Anstiege nach (100 - VSync-Anteil) %,
     * 200 - … %, 300 - … % der Bilddauer. */
    uint16_t up = (uint16_t)(100 - (tot ? hi * 100 / tot : 0));
    iprintf("   Erwartet: Anstiege bei %u%%, %u%%, %u%% der Bilddauer\r\n",
            up, up + 100, up + 200);
}

int main(int argc, char **argv)
{
    gp_clearscreen();
    gdp_init();

    /* argv[0] enthält die Parameter (crt0/JADOS) */
    for (int a = 0; a < argc; a++)
        for (const char *c = argv[a]; c && *c; c++)
            if (c[0] == '-' && (c[1] == 'V' || c[1] == 'v')) {
                vsync_test();
                return 0;
            }

    static const char *const names[5] = {
        "0x04", "0x06", "CTRL1 Bit 2 + 0x04", "CTRL1 Bit 2 + 0x06 (wie GP)",
        "Bloecke 64x64 mit Radierer (wie GP CLRINVIS)"
    };
    for (uint8_t v = 0; v < 5; v++) {
        fill();                     /* zeigt Seite 0, schreibt Seite 1 */
        clear_variant(v);
        step(2 * v + 1);            /* Schritt 1, 3, 5, 7: Seite 0 noch da? */
        gdp_pages(1, 1);
        step(2 * v + 2);            /* Schritt 2, 4, 6, 8: Seite 1 gelöscht? */
    }

    /* Messung (Seite 1 löschen, Seite 0 zeigen): je Löschart viermal */
    gdp_pages(1, 0);
    uint32_t ppf = polls_per_frame();
    uint32_t meas[5][4];
    for (uint8_t v = 0; v < 5; v++)
        for (uint8_t k = 0; k < 4; k++)
            meas[v][k] = clear_polls(v);

    gdp_pages(0, 0);
    gdp_clear();
    gdp_pages(1, 1);
    gdp_clear();
    gdp_pages(0, 0);
    gp_clearscreen();
    iprintf("Seitentest 3, CPU=%d. Je Loeschart zwei Schritte:\r\n", CPU);
    for (uint8_t v = 0; v < 5; v++)
        iprintf(" %d/%d %s\r\n", 2 * v + 1, 2 * v + 2, names[v]);
    iprintf("Erster Schritt: angezeigte Seite 0, Seite 1 wurde geloescht.\r\n");
    iprintf("  SEITE 0 links = angezeigte Seite blieb, schwarz = sie wurde geloescht\r\n");
    iprintf("Zweiter Schritt: Seite 1 angezeigt.\r\n");
    iprintf("  schwarz = Schreibseite geloescht (richtig), SEITE 1 rechts = nicht\r\n");
    iprintf("FPGA-GDP: bei allen fuenf SEITE 0 links, dann schwarz.\r\n");
    iprintf("Dauer des Loeschens (Abfragen; %lu je Bild):\r\n", (unsigned long)ppf);
    for (uint8_t v = 0; v < 5; v++) {
        static const char *const shortn[5] = {
            "0x04", "0x06", "B2+0x04", "B2+0x06", "Bloecke"
        };
        iprintf(" %-8s", shortn[v]);
        for (uint8_t k = 0; k < 4; k++) {
            uint32_t h = ppf ? meas[v][k] * 100 / ppf : 0;    /* 1/100 Bild */
            iprintf(" %6lu=%lu.%02luB", (unsigned long)meas[v][k],
                    (unsigned long)(h / 100), (unsigned long)(h % 100));
        }
        iprintf("\r\n");
    }
    return 0;
}
