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
 * notieren; am Ende steht die Deutung auf dem Schirm.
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

int main(void)
{
    gp_clearscreen();
    gdp_init();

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
