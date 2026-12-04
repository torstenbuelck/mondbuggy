// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * gfx.h – Grafikschicht mit Rollen.
 *
 * Der Spielcode zeichnet ausschließlich in Rollen. Die Abbildung auf Farbe bzw.
 * Linienstil steckt allein in gfx.c (Tabelle roles[]). Im Spielcode gibt es keine
 * Abfragen auf den Farbmodus.
 *
 *   Farbmodus: Palettenfarbe (+ Linienstil)
 *   SW-Modus : Linienstil, ggf. Weglassen
 */
#ifndef GFX_H
#define GFX_H

#include <stdbool.h>
#include <stdint.h>
#include "gdp.h"

typedef enum {
    ROLE_PLAYER,
    ROLE_ENEMY,         /* UFOs */
    ROLE_BOMB,
    ROLE_SHOT,
    ROLE_GROUND,
    ROLE_ROCK,
    ROLE_MOUNTAIN_FAR,
    ROLE_MOUNTAIN_NEAR,
    ROLE_HUD,
    ROLE_TITLE,         /* Schriftzug im Titelbild */
    ROLE_SPINNER,       /* Kreisel (UFO-Sorte, Entwurf) */
    ROLE_HUNTER,        /* Jäger */
    ROLE_MOTHER,        /* Mutterschiff */
    ROLE_RAMMER,        /* feindlicher Buggy */
    ROLE_ROCKET,        /* Rakete */
    ROLE_COUNT
} gfx_role_t;

/* Farb-GDP vorhanden? (Schreib-/Lesetest an 0xA0, verändert danach nichts) */
bool gfx_detect_color(void);

void gfx_init(bool color);
/* -X: Startschritte auf der Konsole melden (Fehlersuche: Start ohne Uhr-Baugruppe) */
extern bool gfx_trace;
void gfx_trace_step(const char *s);
void gfx_shutdown(void);
bool gfx_is_color(void);       /* nur für Statusanzeigen, nicht für Zeichenentscheidungen */
bool gfx_has_vsync(void);      /* Bildtakt über VSync */
bool gfx_has_timer(void);      /* ohne VSync: Bildtakt über den FPGA-Timer (sonst Schleife) */
void gfx_ignore_vsync(void);   /* vor gfx_init: VSync nicht nutzen (Test des Ersatztakts, -V) */
bool gfx_clut_9bit(void);      /* Grundfarben im 9-Bit-Modus geschrieben (älterer Bitstream) */
bool gfx_uses_timer(void);     /* Bildtakt braucht den FPGA-Timer (Ersatztakt oder VSync-Prüfung) */
bool gfx_vsync_rejected(void); /* VSync gefunden, aber unplausibel: Ersatztakt über den Timer */
uint16_t gfx_vsync_period(void);   /* Bilddauer in µs (Timer), 0 = nicht gemessen */
uint16_t gfx_vsync_raw_min(void);  /* kürzester VSync-Abstand beim Messen in µs */
uint32_t gfx_vsync_glitches(void); /* verworfene VSyncs (zu früh) */
uint8_t gfx_frame_rate(void);  /* gemessene Bilder/s (50 oder 60), Ersatztakt Timer 60, Schleife 50 */
uint8_t gfx_frame_dt(void);    /* Bilddauer in 1/300 s: 6 bei 50 Hz, 5 bei 60 Hz */
void gfx_force_rate(uint8_t hz);  /* Messung überschreiben (Test, Option -H) */
/* Fester Bildtakt (originale GDP, REC-Fassungen): ein Bild = N VSyncs, N Logiktakte */
void gfx_force_vsyncs(uint8_t n);  /* vor gfx_init: N vorgeben (-N), 0 = automatisch */
bool gfx_fixed_rate(void);         /* fester Bildtakt aktiv (VSyncs werden gezählt) */
uint8_t gfx_frame_vsyncs(void);    /* N (1 ohne festen Bildtakt); kann im Lauf steigen */
uint8_t gfx_frame_steps(void);     /* Takte/Bildlaufschritte des nächsten Bilds: N, nach
                                      einem zu späten Bild N+1 (aufholen); sonst 1 */
bool gfx_frame_vsyncs_forced(void);
uint32_t gfx_frames_late(void);    /* Bilder, deren N-ter VSync schon vorbei war */
uint32_t gfx_frames_with(uint8_t n);  /* Bilder mit n VSyncs (n = 1 … 5, 5 = mehr) */

void gfx_begin_frame(void);    /* Rückseite wählen und löschen */
void gfx_end_frame(void);      /* auf Bild warten, Seiten tauschen */

/*
 * Seite löschen auf originaler GDP: Radieren statt Löschbefehl (nur mit GDP_REC).
 * gfx_erase_mode vor gfx_init: -1 nie (-K), 1 immer (-W, auch FPGA-GDP), 0 automatisch.
 */
void gfx_erase_mode(int8_t m);
bool gfx_erasing(void);
uint16_t gfx_erase_log_max(void);
uint32_t gfx_erase_clears(void);

void gfx_role(gfx_role_t role);
void gfx_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1);   /* mit Clipping */
void gfx_text(int16_t x, int16_t y, uint8_t size, const char *s);
/*
 * Text mit echten Umlauten: s ist UTF-8, ä ö ü (auch groß) werden als Grundbuchstabe
 * geschrieben und die zwei Punkte als Grafik darüber gesetzt (der Zeichensatz der GDP
 * kennt nur ASCII). gfx_text_len() zählt Zeichen statt Bytes (zum Zentrieren).
 */
void gfx_text_de(int16_t x, int16_t y, uint8_t size, const char *s);
int16_t gfx_text_len(const char *s);

/*
 * Linienzüge: gfx_move() setzt den Stift, gfx_to() zeichnet zum nächsten Punkt.
 * Liegen beide Punkte im Bild, geht gfx_to() den schnellen Weg (nur Vektorbefehl, ~10
 * CPU-Befehle statt ~60 bei gfx_line), sonst über gfx_line() mit Clipping.
 */
extern int16_t gfx_px, gfx_py;     /* Stift laut Spielcode */
extern bool    gfx_fast;           /* GDP-Stift steht dort, im Bild, Rolle sichtbar */
extern bool    gfx_hidden;         /* aktuelle Rolle wird nicht gezeichnet */

void gfx_to_slow(int16_t x, int16_t y);

/* inline: zwei Funktionsaufrufe je Stiftsetzen kosteten auf dem 68000 spürbar Zeit
 * (jeder Trümmerstrich, Schuss, jede Bombe, jedes Rad beginnt mit gfx_move) */
static inline void gfx_move(int16_t x, int16_t y)
{
    gfx_px = x;
    gfx_py = y;
    gfx_fast = !gfx_hidden && (uint16_t)x < GDP_WIDTH && (uint16_t)y < GDP_HEIGHT;
    if (gfx_fast)
        gdp_moveto(x, y);
}

static inline void gfx_to(int16_t x, int16_t y)
{
    int16_t dx = x - gfx_px, dy = y - gfx_py;
    if (gfx_fast && (uint16_t)x < GDP_WIDTH && (uint16_t)y < GDP_HEIGHT &&
        (uint16_t)(dx + 255) <= 510 && (uint16_t)(dy + 255) <= 510) {
        gdp_rel(gfx_px, gfx_py, dx, dy);
        gfx_px = x;
        gfx_py = y;
    } else {
        gfx_to_slow(x, y);
    }
}

/*
 * Vektorformen: feste Linienzüge (Räder, Buggy, Gegner), einmal in GDP-Befehle
 * übersetzt. Liegt die Form ganz im Bild, gibt gfx_vs_draw() nur noch die Befehle aus
 * (je Strich: warten, DELTAX, DELTAY, Befehl – ~8 statt ~35 CPU-Befehle über gfx_to);
 * ragt sie über den Rand, geht es über gfx_move/gfx_to mit Clipping.
 * Einträge zu 3 Byte: c = 0x10..0x17 Vektor mit |dx|, |dy|; c = 0 Stift setzen auf
 * Bezugspunkt + (dx, dy) (vorzeichenbehaftet). Koordinaten relativ zum Bezugspunkt.
 * Tang Nano 25.11.2026: Jäger/Mutterschiff/Einblendung bis 18,0 ms (Budget 16,58).
 */
#define GFX_VS_MAX 56               /* Einträge je Form (großes Mutterschiff bis 53) */
typedef struct {
    int8_t  x0, y0, x1, y1;         /* Umriss */
    int8_t  cx, cy;                 /* zuletzt erreichter Punkt (Bauen; danach Endpunkt) */
    uint8_t len;                    /* belegte Bytes in d */
    uint8_t d[GFX_VS_MAX * 3];
} gfx_vshape_t;

void gfx_vs_clear(gfx_vshape_t *s);
void gfx_vs_move(gfx_vshape_t *s, int16_t x, int16_t y);
void gfx_vs_to(gfx_vshape_t *s, int16_t x, int16_t y);
/* Polylinie aus n Punkten (x, y) als int8-Paare */
void gfx_vs_poly(gfx_vshape_t *s, const int8_t *p, int n);
void gfx_vs_draw(int16_t x, int16_t y, const gfx_vshape_t *s);

/*
 * Silhouetten (Radierer): Gegner verdecken, was hinter ihnen liegt (Berge, andere
 * Gegner). gfx_mask_build() rechnet aus einer Vektorform einmal die Innenfläche
 * (Umriss rastern, Außenraum vom Rand her füllen, Rest = Fläche) als waagerechte
 * Strecken; gfx_mask_erase() löscht sie mit dem GDP-Radierer (Befehl 1, schreibt die
 * Hintergrundfarbe) – direkt vor dem Zeichnen der Form, gleicher Bezugspunkt. Offene
 * Linien (Flamme, Flügel) bleiben durchsichtig. Kostet je Strecke Stift setzen +
 * Vektor, deshalb nur auf schnellen Maschinen (Eichung in main.c).
 */
typedef struct {
    int8_t  x0, y0, x1, y1;         /* Umriss der Strecken */
    uint16_t n;                     /* Zahl der Strecken */
    const int8_t *s;                /* je Strecke: y, x von, x bis (relativ) */
} gfx_mask_t;

bool gfx_mask_build(gfx_mask_t *m, const gfx_vshape_t *s);    /* false: zu groß/kein Platz */
void gfx_mask_erase(int16_t x, int16_t y, const gfx_mask_t *m);

#endif /* GFX_H */
