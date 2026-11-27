// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * formen.c – FORMEN.68K: Probebild der geplanten Gegner (Entwurf 24.11.2026).
 *
 * Zeigt Kreisel (dreht sich, dazu seine 6 Drehstufen), Jäger und Mutterschiff (normal
 * und kurz vor dem Schuss), großes Mutterschiff (Beulen 0..7), feindlichen Buggy,
 * Raketen und zum Vergleich Untertasse, Bombe und unseren Buggy.
 * Nur zum Anschauen und Festlegen der Formen, nicht Teil des Spiels.
 *
 * Aufruf: FORMEN [-C | -M]   (ohne Angabe: Farb-GDP wird gesucht)   ESC/Q beendet.
 * Feuer schaltet auf die Raketenprobe (fliegende Raketen in drei Winkeln, Bahn
 * gepunktet; Sprung: Boden läuft wie im Spiel darunter weg oder steht) und zurück.
 */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "nkc/nkc.h"

#include "gfx.h"
#include "shapes.h"
#include "gdp.h"
#include "input.h"
#include "nkc_io.h"

static void poly(int16_t x, int16_t y, const int8_t *p, int n)
{
    gfx_move(x + p[0], y + p[1]);
    for (int i = 1; i < n; i++)
        gfx_to(x + p[2 * i], y + p[2 * i + 1]);
}

static void draw_wheel(int16_t cx, int16_t cy)
{
    static const int8_t px[9] = { 6, 4, 0, -4, -6, -4, 0, 4, 6 };
    static const int8_t py[9] = { 0, 3, 4, 3, 0, -3, -4, -3, 0 };
    gfx_move(cx + px[0], cy + py[0]);
    for (int k = 1; k < 9; k++)
        gfx_to(cx + px[k], cy + py[k]);
}

/* unser Buggy (wie in game.c, ohne Federung) zum Größenvergleich */
static void draw_buggy(int16_t x, int16_t ground)
{
    static const int16_t wx[3] = { 6, 22, 38 };
    int16_t wy = ground + 4, body = wy + 6;
    gfx_role(ROLE_PLAYER);
    for (int k = 0; k < 3; k++) {
        draw_wheel(x + wx[k], wy);
        gfx_move(x + wx[k], wy + 4);
        gfx_to(x + wx[k], body);
    }
    static const int8_t p[] = { -2, 0,  46, 0,  40, 8,  28, 8,  24, 15,  12, 15,  8, 8,
                                -2, 8,  -2, 0 };
    poly(x, body, p, 9);
}

static void label(int16_t cx, int16_t y, const char *s)
{
    gfx_role(ROLE_HUD);
    gfx_text_de((int16_t)(cx - gfx_text_len(s) * 3), y, 0x11, s);
}

/*
 * Raketenprobe (Rückmeldung des Nutzers 25.11.2026: Raketen wirken, als flögen sie in
 * eine andere Richtung, als sie zeigen). Form genau wie im Spiel (rocket_launch):
 * Schwanz 14 entgegen der Flugrichtung, Flossen 5 weiter hinten und 3 seitlich.
 * Tempo 3,5 Punkte je 50-Hz-Takt, hier je Bild bei 60 Hz (5/6).
 */
#define RP_N 3
static void rocket_probe(long t, bool scroll)
{
    /* Flugrichtung in 1/16 Punkt je Takt (Länge 56): 20°, 40°, 65° nach links unten */
    static const int16_t v[RP_N][2] = { { -53, -19 }, { -43, -36 }, { -24, -51 } };
    static const int16_t start[RP_N][2] = { { 500, 200 }, { 470, 230 }, { 330, 235 } };
    const int16_t ground = 40, period = 150;

    gfx_role(ROLE_TITLE);
    gfx_text_de(8, 240, 0x11, scroll ? "RAKETEN - Boden läuft (Sprung: steht)   Feuer: zurück"
                                     : "RAKETEN - Boden steht (Sprung: läuft)   Feuer: zurück");
    /* Boden mit Strichen, die wie im Spiel nach links laufen (4 Punkte je Takt) */
    gfx_role(ROLE_GROUND);
    gfx_move(0, ground);
    gfx_to(GDP_WIDTH - 1, ground);
    int16_t off = scroll ? (int16_t)((t * 10 / 3) % 32) : 0;
    for (int16_t x = (int16_t)(16 - off); x < GDP_WIDTH; x += 32) {
        gfx_move(x, ground - 6);
        gfx_to(x + 8, ground - 6);
    }
    for (int i = 0; i < RP_N; i++) {
        int16_t vx = v[i][0], vy = v[i][1];
        /* Bahn gepunktet */
        gfx_role(ROLE_MOUNTAIN_FAR);
        for (int k = 0; k < 40; k++) {
            int16_t px = (int16_t)(start[i][0] + vx * k * 2 / 16);
            int16_t py = (int16_t)(start[i][1] + vy * k * 2 / 16);
            if (py < ground || px < 0)
                break;
            gfx_move(px, py);
            gfx_to(px, py);
        }
        /* Form wie rocket_launch */
        int16_t bx = (int16_t)-vx, by = (int16_t)-vy;
        int8_t r[6];
        int16_t tx = (int16_t)((bx * 64 + 128) >> 8), ty = (int16_t)((by * 64 + 128) >> 8);
        int16_t ax = (int16_t)((bx * 23 + 128) >> 8), ay = (int16_t)((by * 23 + 128) >> 8);
        int16_t px = (int16_t)((by * 14 + 128) >> 8), py = (int16_t)((-bx * 14 + 128) >> 8);
        r[0] = (int8_t)tx;            r[1] = (int8_t)ty;
        r[2] = (int8_t)(tx + ax + px); r[3] = (int8_t)(ty + ay + py);
        r[4] = (int8_t)(tx + ax - px); r[5] = (int8_t)(ty + ay - py);
        long f = (t + i * 50) % period;             /* Bilder seit dem Start */
        int16_t x = (int16_t)(start[i][0] + vx * f * 5 / 6 / 16);
        int16_t y = (int16_t)(start[i][1] + vy * f * 5 / 6 / 16);
        if (y > ground) {
            gfx_role(ROLE_ROCKET);
            draw_rocket(x, y, r);
        }
    }
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    int mode = -1;                                  /* -C / -M aus der Befehlszeile */
    for (const char *p = argc > 0 && argv[0] ? argv[0] : ""; *p; p++)
        if (p[0] == '-' && p[1]) {
            char c = (char)toupper((unsigned char)p[1]);
            if (c == 'C') mode = 1;
            if (c == 'M') mode = 0;
        }
    gp_clearscreen();
    bool color = mode >= 0 ? mode == 1 : gfx_detect_color();
    gfx_init(color);
    input_init(JOY_NONE, PORT_IOE_A);

    /* Flugrichtungen der Beispielraketen: Schwanz, Flosse 1, Flosse 2 relativ zur Spitze */
    static const int8_t rk[3][6] = {
        { 10, 10, 15, 11, 11, 15 },                 /* 45° nach links unten */
        { 6, 13, 10, 16, 5, 18 },                   /* steil */
        { 13, 6, 18, 5, 16, 10 },                   /* flach */
    };
    const int16_t ground = 44;

    bool probe = false, scroll = true;
    for (long t = 0;; t++) {
        uint8_t act = input_poll();
        if (act & ACT_QUIT)
            break;
        if (act & ACT_FIRE)
            probe = !probe;
        if (act & ACT_JUMP)
            scroll = !scroll;
        gfx_begin_frame();
        if (probe) {
            rocket_probe(t, scroll);
            gfx_end_frame();
            continue;
        }

        gfx_role(ROLE_TITLE);
        gfx_text(8, 240, 0x11, color ? "FORMEN - Probebild (Farbe)   Feuer: Raketen   ESC: Ende"
                                     : "FORMEN - Probebild (SW)   Feuer: Raketen   ESC: Ende");

        /* Reihe 1: alle Sorten im Normalzustand; Kreisel dreht schnell (Stufe je 2 Bilder) */
        gfx_role(ROLE_ENEMY);
        draw_saucer(40, 205, (int16_t)t);
        label(40, 184, "Untertasse");
        gfx_role(ROLE_HUNTER);
        draw_hunter(100, 201, (int16_t)t, false, HUNTER_LEFT);
        label(117, 184, "Jäger");
        gfx_role(ROLE_MOTHER);
        draw_mother(190, 200, (int16_t)t, false, 0);
        label(218, 184, "Mutterschiff");
        gfx_role(ROLE_SPINNER);
        draw_spinner(320, 205, (int)((t / 2) % 6));
        label(320, 184, "Kreisel");
        /* großes Mutterschiff: Beulen 0..7 je 1 s, Kanonen blinken jede zweite Sekunde */
        gfx_role(ROLE_MOTHER);
        draw_mother_big(400, 204, (int16_t)t, (t / 50) & 1, (uint8_t)((t / 50) % BIG_DMG));
        label(442, 184, "Flaggschiff");   /* ß kennt der Zeichensatz nicht */
        {
            char d[] = "Treffer 0";
            d[8] = (char)('0' + (t / 50) % BIG_DMG);
            label(442, 172, d);
        }

        /* Jäger beim Wenden: links, halb links, von vorn, halb rechts, rechts; daneben
         * einer, der laufend wendet (Stufe je 3 Bilder, dann 1 s Pause) */
        gfx_role(ROLE_HUNTER);
        for (int k = 0; k < 5; k++)
            draw_hunter((int16_t)(40 + k * 46), 160, (int16_t)t, false, (int8_t)(k - 2));
        {
            static const int8_t seq[] = { -2, -1, 0, 1, 2 };
            int ph = (int)(t % 130);                /* 0..129: hin und zurück */
            int st = ph < 50 ? 0 : ph < 62 ? (ph - 50) / 3 + 1 : ph < 115 ? 4 : 4 - ((ph - 115) / 3 + 1);
            if (st < 0) st = 0;
            if (st > 4) st = 4;
            draw_hunter(300, 160, (int16_t)t, false, seq[st]);
        }
        label(370, 162, "Wenden");

        /* Reihe 2: kurz vor dem Schuss; Kreisel in seinen 6 Drehstufen */
        gfx_role(ROLE_HUNTER);
        draw_hunter(40, 136, (int16_t)t, true, HUNTER_LEFT);
        label(57, 118, "Jäger feuert");
        gfx_role(ROLE_MOTHER);
        draw_mother(150, 135, (int16_t)t, true, (uint8_t)((t / 50) % 5));   /* Beulen 0..4 */
        label(178, 118, "Mutterschiff feuert");
        {
            char d[] = "Treffer 0";
            d[8] = (char)('0' + (t / 50) % 5);
            label(178, 104, d);
        }
        for (int k = 0; k < 6; k++) {
            gfx_role(ROLE_SPINNER);
            draw_spinner((int16_t)(330 + k * 32), 140, k);
            char n[2] = { (char)('1' + k), 0 };
            label((int16_t)(330 + k * 32), 118, n);
        }

        /* Reihe 3: Buggy, feindlicher Buggy, Raketen, Bombe; Boden als Linie */
        gfx_role(ROLE_GROUND);
        gfx_move(0, ground);
        gfx_to(GDP_WIDTH - 1, ground);
        draw_buggy(20, ground);
        label(42, 20, "Buggy");
        gfx_role(ROLE_RAMMER);
        draw_rammer(120, ground, (int16_t)t, (uint8_t)((t / 50) % 3));   /* fährt, warnt, rammt */
        label(137, 20, "Feind-Buggy");
        gfx_role(ROLE_ROCKET);
        for (int k = 0; k < 3; k++)
            draw_rocket((int16_t)(250 + k * 50), 80, rk[k]);
        label(305, 60, "Raketen");
        gfx_role(ROLE_BOMB);
        draw_bomb(430, 80);
        label(430, 60, "Bombe");

        gfx_end_frame();
    }

    gfx_shutdown();
    gp_clearscreen();
    iprintf("FORMEN beendet.\r\n");
    return 0;
}
