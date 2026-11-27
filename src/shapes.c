// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * shapes.c – Formen der Gegner, siehe shapes.h.
 */
#include "shapes.h"
#include "gfx.h"

/*
 * Feste Teile der Formen als Vektorformen (gfx_vs_*, beim ersten Zeichnen gebaut):
 * Rumpf, Flügel, Kanonen … Licht, Flamme, Fenster und Rauch bleiben beweglich.
 */
static gfx_vshape_t vs_saucer, vs_bomb;
/* Jäger und Mutterschiff mit allem Beweglichen als fertige Varianten: ein Durchlauf je
 * Gegner statt Stiftsetzen über gfx_move/gfx_to (Tang Nano 25.11.2026: zwei
 * Mutterschiffe mit Einblendung ruckelten; die drei Fenster allein kosteten ~1/3) */
static gfx_vshape_t vs_hunter[5][4][2];            /* dir -2..2, Flamme, Licht */
static gfx_vshape_t vs_mother[5][4][2];            /* Beulen, dunkles Fenster, Kanonen */
static gfx_vshape_t vs_big[BIG_DMG][5][2];         /* großes: Beulen, Fenster, Kanonen */
static gfx_vshape_t vs_spinner[SPINNER_STAGES];
static gfx_vshape_t vs_rammer;
static bool built;
static void rammer_build(gfx_vshape_t *s);

/* Silhouetten (shapes_set_opaque): Untertasse, Jäger je Ansicht, Mutterschiff und
 * Flaggschiff je Beulenstufe (mit Kanonen). Kreisel (nur Arme), feindlicher Buggy (am
 * Boden, unter den Bergen), Raketen und Bomben bleiben durchsichtig. */
static gfx_mask_t mk_saucer, mk_hunter[5], mk_mother[5], mk_big[BIG_DMG];
static bool opaque, masks_built;

void shapes_set_opaque(bool on)
{
    if (on && !masks_built) {
        if (!built)
            shapes_build();
        gfx_mask_build(&mk_saucer, &vs_saucer);
        for (int d = 0; d < 5; d++) {
            gfx_mask_build(&mk_hunter[d], &vs_hunter[d][0][0]);   /* kurze Flamme, Licht aus */
            gfx_mask_build(&mk_mother[d], &vs_mother[d][0][1]);   /* mit Kanonen */
        }
        for (int d = 0; d < BIG_DMG; d++)
            gfx_mask_build(&mk_big[d], &vs_big[d][0][1]);
        masks_built = true;
    }
    opaque = on;
}

bool shapes_opaque(void)
{
    return opaque;
}

void draw_saucer(int16_t x, int16_t y, int16_t t)
{
    if (!built)
        shapes_build();
    /* Rumpf als geschlossener Linienzug, Kuppel, umlaufendes Licht */
    if (opaque)
        gfx_mask_erase(x, y, &mk_saucer);
    gfx_vs_draw(x, y, &vs_saucer);
    int16_t lx = x + (int16_t)(((t >> 2) & 3) * 4 - 6);
    gfx_move(lx - 1, y - 1);
    gfx_to(lx + 1, y - 1);
}

/* Kreisel: je Drehstufe 3 Flügel zu (Knick x, y, Spitze x, y), Mitte -> Knick -> Spitze;
 * Knick bei r=4, Spitze bei r=9 und 35° weiter (gekrümmte Flügel), x mal 1,5 (Punkte
 * sind auf 4:3 etwa 1,5-mal so hoch wie breit); 6 Stufen à 20° = eine Drittelumdrehung */
static const int8_t spinner[SPINNER_STAGES][12] = {
    {   6,   0,  11,   5,  -3,   3, -12,   4,  -3,  -3,   1,  -9 },
    {   6,   1,   8,   7,  -5,   3, -13,   1,  -1,  -4,   6,  -8 },
    {   5,   3,   3,   9,  -6,   1, -13,  -2,   1,  -4,  10,  -6 },
    {   3,   3,  -1,   9,  -6,   0, -11,  -5,   3,  -3,  12,  -4 },
    {   1,   4,  -6,   8,  -6,  -1,  -8,  -7,   5,  -3,  13,  -1 },
    {  -1,   4, -10,   6,  -5,  -3,  -3,  -9,   6,  -1,  13,   2 },
};

void draw_spinner(int16_t cx, int16_t cy, int stage)
{
    if (!built)
        shapes_build();
    const int8_t *s = spinner[stage];
    gfx_vs_draw(cx, cy, &vs_spinner[stage]);
    /* Kugeln an den Spitzen als Zeichen „o“ (~15 µs statt 8 Striche); das kleine o
     * liegt in der Zeichenzelle etwa bei Spalte 0–4, Zeile 1–5 -> Mitte (2, 3) */
    for (int b = 0; b < 3; b++)
        gfx_text((int16_t)(cx + s[4 * b + 2] - 2), (int16_t)(cy + s[4 * b + 3] - 3), 0x11, "o");
}

/*
 * Jäger ~34×10: schlanker Pfeil, Spitze in Flugrichtung, Kanzel, Leitwerk oben
 * hinten. Bewegung: Triebwerksflamme hinten flackert (Länge wechselt), Licht an der
 * Spitze blinkt langsam – vor einem Raketenabschuss (warn) schnell: Vorwarnung.
 * dir: -2 Spitze links, 2 rechts (gespiegelt); beim Wenden -1 halb links (Profil
 * halb so lang, Flügel links und rechts daneben), 0 von vorn (Rumpf, Flügel,
 * Leitwerk), 1 halb rechts.
 * Alle Ansichten im Rechteck x..x+34, y..y+12.
 */
static const int8_t hunter_side[] = { 0, 4,  8, 6,  12, 8,  18, 8,  20, 6,  28, 6,  31, 10,
                                      34, 10,  33, 6,  34, 5,  34, 3,  28, 2,  8, 2,  0, 4 };

/* Spitze (o) und Länge der Seitenansichten */
static int16_t hunter_o(int8_t dir)
{
    bool half = dir == -1 || dir == 1;
    return dir < 0 ? (half ? 8 : 0) : (half ? 26 : 34);
}

static void hunter_build(gfx_vshape_t *s, int8_t dir)
{
    gfx_vs_clear(s);
    if (dir == 0) {                                 /* von vorn */
        static const int8_t body[] = { 13, 5,  14, 7,  17, 8,  20, 7,  21, 5,  20, 3,
                                       17, 2,  14, 3,  13, 5 };
        gfx_vs_poly(s, body, 9);
        gfx_vs_move(s, 13, 5);                      /* Flügel */
        gfx_vs_to(s, 2, 6);
        gfx_vs_move(s, 21, 5);
        gfx_vs_to(s, 32, 6);
        gfx_vs_move(s, 17, 8);                      /* Leitwerk */
        gfx_vs_to(s, 17, 12);
        return;
    }
    /* Seitenansicht: Spitze bei o, Punkte o ± k·px (k = 1 bzw. halb) */
    const int8_t *p = hunter_side;
    bool half = dir == -1 || dir == 1;
    int16_t o = hunter_o(dir);
    for (int i = 0; i < 14; i++) {
        int16_t px = half ? p[2 * i] >> 1 : p[2 * i];
        int16_t x = dir < 0 ? o + px : o - px;
        if (i == 0)
            gfx_vs_move(s, x, p[1]);
        else
            gfx_vs_to(s, x, p[2 * i + 1]);
    }
    if (half) {                 /* Flügel neben dem Rumpf: vorderer tiefer, hinterer höher */
        if (dir < 0) {
            gfx_vs_move(s, 12, 2);
            gfx_vs_to(s, 3, 0);
            gfx_vs_move(s, 23, 4);
            gfx_vs_to(s, 32, 6);
        } else {
            gfx_vs_move(s, 22, 2);
            gfx_vs_to(s, 31, 0);
            gfx_vs_move(s, 11, 4);
            gfx_vs_to(s, 2, 6);
        }
    }
}

static const int8_t hunter_flame[4] = { 3, 6, 4, 7 };

/* Flamme (Länge Stufe fi) und Licht an die Form anhängen (wie früher je Bild gezeichnet) */
static void hunter_extras(gfx_vshape_t *s, int8_t dir, int fi, bool light)
{
    if (dir == 0) {
        if (light) {                                /* Licht vorn in der Mitte */
            gfx_vs_move(s, 16, 5);
            gfx_vs_to(s, 18, 5);
        }
        return;
    }
    bool half = dir == -1 || dir == 1;
    int16_t o = hunter_o(dir);
    int16_t len = half ? 17 : 34;
    int16_t f = hunter_flame[fi];
    if (half)
        f >>= 1;
    if (dir < 0) {
        gfx_vs_move(s, o + len, 4);                 /* Flamme ab dem Heck */
        gfx_vs_to(s, o + len + f, 4);
        if (light) {
            gfx_vs_move(s, o - 4, 4);
            gfx_vs_to(s, o - 2, 4);
        }
    } else {
        gfx_vs_move(s, o - len, 4);
        gfx_vs_to(s, o - len - f, 4);
        if (light) {
            gfx_vs_move(s, o + 2, 4);
            gfx_vs_to(s, o + 4, 4);
        }
    }
}

void draw_hunter(int16_t x, int16_t y, int16_t t, bool warn, int8_t dir)
{
    if (!built)
        shapes_build();
    bool light = warn ? ((t >> 1) & 1) : ((t >> 4) & 1);
    if (opaque)
        gfx_mask_erase(x, y, &mk_hunter[dir + 2]);
    gfx_vs_draw(x, y, &vs_hunter[dir + 2][(t >> 1) & 3][light]);
}

/*
 * Mutterschiff ~56×12: flacher, breiter Rumpf mit Aufbau in der Mitte, vier Fenster mit
 * Lauflicht (eines ist dunkel und wandert), zwei Kanonen unten; vor einem Schuss (warn)
 * blinken die Kanonen. dmg = bisherige Treffer: je Treffer eine Beule mehr (oben links,
 * im Boden, oben rechts, in der Kuppel), ab 3 steigt Rauch auf.
 */
static void mother_build(gfx_vshape_t *s, uint8_t dmg)
{
    /* Rumpf: x, y, ab welchem Treffer der Punkt dazukommt (Beulen teilen die Kanten) */
    static const int8_t p[][3] = {
        { 0, 4, 0 }, { 6, 0, 0 },
        { 25, 0, 2 }, { 27, 3, 2 }, { 30, 0, 2 },  /* Beule im Boden */
        { 50, 0, 0 }, { 56, 4, 0 }, { 52, 8, 0 },
        { 48, 8, 3 }, { 46, 5, 3 }, { 43, 8, 3 },   /* oben rechts */
        { 40, 8, 0 }, { 36, 12, 0 },
        { 31, 12, 4 }, { 29, 9, 4 }, { 26, 12, 4 }, /* Kuppel */
        { 20, 12, 0 }, { 16, 8, 0 },
        { 12, 8, 1 }, { 10, 5, 1 }, { 7, 8, 1 },    /* oben links */
        { 4, 8, 0 }, { 0, 4, 0 },
    };
    gfx_vs_clear(s);
    gfx_vs_move(s, 0, 4);
    for (unsigned i = 1; i < sizeof p / sizeof p[0]; i++)
        if (p[i][2] <= dmg)
            gfx_vs_to(s, p[i][0], p[i][1]);
}

/* Fenster mit Lauflicht (dark bleibt aus) und Kanonen an den Rumpf hängen */
static void mother_extras(gfx_vshape_t *s, int dark, bool cannons)
{
    static const int8_t cannon_l[] = { 12, 0,  14, -4,  16, 0 };
    static const int8_t cannon_r[] = { 40, 0,  42, -4,  44, 0 };
    for (int w = 0; w < 4; w++) {
        if (w == dark)
            continue;
        gfx_vs_move(s, 11 + w * 10, 4);
        gfx_vs_to(s, 15 + w * 10, 4);
    }
    if (cannons) {
        gfx_vs_poly(s, cannon_l, 3);
        gfx_vs_poly(s, cannon_r, 3);
    }
}

void draw_mother(int16_t x, int16_t y, int16_t t, bool warn, uint8_t dmg)
{
    if (!built)
        shapes_build();
    if (dmg > 4)
        dmg = 4;
    /* Lauflicht: ein Fenster dunkel; Kanonen blinken vor dem Schuss */
    if (opaque)
        gfx_mask_erase(x, y, &mk_mother[dmg]);
    gfx_vs_draw(x, y, &vs_mother[dmg][(t >> 3) & 3][!warn || ((t >> 1) & 1)]);
    if (dmg >= 3) {                                 /* Rauch aus der Beule oben links */
        int16_t s = (t >> 2) & 3;
        gfx_move(x + 9 + (s & 1), y + 10 + s);
        gfx_to(x + 11 - (s & 1), y + 13 + s);
        gfx_move(x + 11 + (s >> 1), y + 16 + s);
        gfx_to(x + 9 + (s >> 1), y + 18 + s);
    }
}

/*
 * Großes Mutterschiff ~84×22 (Entwurf 25.11.2026, Idee des Nutzers: eines statt zwei
 * kleiner, zäher und mit mehr Feuer): Rumpf wie das kleine, 1,5-fach, dazu ein
 * Kommandoturm auf der Kuppel; fünf Fenster, ein dunkles wandert hin und her; drei
 * Kanonen. Bis zu 7 Beulen (8 Treffer), ab 4 Rauch, ab 6 eine zweite Rauchfahne.
 * Kosten: bis 53 Striche gegen ~35 beim kleinen (zwei kleine ~70).
 */
static void big_build(gfx_vshape_t *s, uint8_t dmg)
{
    static const int8_t p[][3] = {
        { 0, 6, 0 }, { 9, 0, 0 },
        { 27, 0, 2 }, { 30, 4, 2 }, { 33, 0, 2 },  /* Boden links */
        { 51, 0, 4 }, { 54, 4, 4 }, { 57, 0, 4 },  /* Boden rechts */
        { 75, 0, 0 }, { 84, 6, 0 }, { 78, 12, 0 },
        { 74, 12, 3 }, { 71, 8, 3 }, { 68, 12, 3 }, /* oben rechts */
        { 60, 12, 0 }, { 54, 18, 0 },
        { 53, 18, 6 }, { 51, 15, 6 }, { 49, 18, 6 }, /* Kuppel rechts */
        { 48, 18, 0 }, { 46, 22, 0 },
        { 44, 22, 5 }, { 42, 19, 5 }, { 40, 22, 5 }, /* Turm */
        { 38, 22, 0 }, { 36, 18, 0 },
        { 35, 18, 7 }, { 33, 15, 7 }, { 31, 18, 7 }, /* Kuppel links */
        { 30, 18, 0 }, { 24, 12, 0 },
        { 18, 12, 1 }, { 15, 8, 1 }, { 12, 12, 1 }, /* oben links */
        { 6, 12, 0 }, { 0, 6, 0 },
    };
    gfx_vs_clear(s);
    gfx_vs_move(s, 0, 6);
    for (unsigned i = 1; i < sizeof p / sizeof p[0]; i++)
        if (p[i][2] <= dmg)
            gfx_vs_to(s, p[i][0], p[i][1]);
}

static void big_extras(gfx_vshape_t *s, int dark, bool cannons)
{
    for (int w = 0; w < 5; w++) {
        if (w == dark)
            continue;
        gfx_vs_move(s, 20 + w * 10, 7);
        gfx_vs_to(s, 25 + w * 10, 7);
    }
    if (cannons)
        for (int k = 0; k < 3; k++) {
            int16_t cx = (int16_t)(18 + k * 24);
            gfx_vs_move(s, cx - 3, 0);
            gfx_vs_to(s, cx, -6);
            gfx_vs_to(s, cx + 3, 0);
        }
}

void draw_mother_big(int16_t x, int16_t y, int16_t t, bool warn, uint8_t dmg)
{
    static const uint8_t scan[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };   /* dunkles Fenster */
    if (!built)
        shapes_build();
    if (dmg >= BIG_DMG)
        dmg = BIG_DMG - 1;
    if (opaque)
        gfx_mask_erase(x, y, &mk_big[dmg]);
    gfx_vs_draw(x, y, &vs_big[dmg][scan[(t >> 3) & 7]][!warn || ((t >> 1) & 1)]);
    if (dmg >= 4) {                                 /* Rauch aus der Beule oben links */
        int16_t s = (t >> 2) & 3;
        gfx_move(x + 14 + (s & 1), y + 14 + s);
        gfx_to(x + 16 - (s & 1), y + 18 + s);
        gfx_move(x + 16 + (s >> 1), y + 22 + s);
        gfx_to(x + 14 + (s >> 1), y + 25 + s);
    }
    if (dmg >= 6) {                                 /* ... und oben rechts */
        int16_t s = ((t >> 2) + 2) & 3;
        gfx_move(x + 71 - (s & 1), y + 14 + s);
        gfx_to(x + 69 + (s & 1), y + 18 + s);
        gfx_move(x + 69 - (s >> 1), y + 22 + s);
        gfx_to(x + 71 - (s >> 1), y + 25 + s);
    }
}

void shapes_build(void)
{
    static const int8_t saucer_hull[] = { -12, 0,  -6, -3,  6, -3,  12, 0,  -12, 0 };
    static const int8_t saucer_dome[] = { -5, 0,  -3, 4,  3, 4,  5, 0 };
    static const int8_t bomb[] = { 0, 3,  2, 0,  0, -3,  -2, 0,  0, 3 };
    gfx_vs_clear(&vs_saucer);
    gfx_vs_poly(&vs_saucer, saucer_hull, 5);
    gfx_vs_poly(&vs_saucer, saucer_dome, 4);
    gfx_vs_clear(&vs_bomb);
    gfx_vs_poly(&vs_bomb, bomb, 5);
    for (int d = 0; d < 5; d++)
        for (int a = 0; a < 4; a++)
            for (int b = 0; b < 2; b++) {
                hunter_build(&vs_hunter[d][a][b], (int8_t)(d - 2));
                hunter_extras(&vs_hunter[d][a][b], (int8_t)(d - 2), a, b);
                mother_build(&vs_mother[d][a][b], (uint8_t)d);
                mother_extras(&vs_mother[d][a][b], a, b);
            }
    for (int d = 0; d < BIG_DMG; d++)
        for (int a = 0; a < 5; a++)
            for (int b = 0; b < 2; b++) {
                big_build(&vs_big[d][a][b], (uint8_t)d);
                big_extras(&vs_big[d][a][b], a, b);
            }
    rammer_build(&vs_rammer);
    for (int k = 0; k < SPINNER_STAGES; k++) {
        const int8_t *s = spinner[k];
        gfx_vs_clear(&vs_spinner[k]);
        for (int b = 0; b < 3; b++) {
            gfx_vs_move(&vs_spinner[k], 0, 0);
            gfx_vs_to(&vs_spinner[k], s[4 * b], s[4 * b + 1]);
            gfx_vs_to(&vs_spinner[k], s[4 * b + 2], s[4 * b + 3]);
        }
    }
    built = true;
}

/*
 * Feindlicher Buggy ~38×20: zwei Räder, flacher Aufbau mit Kabine, Rammsporn vorn
 * rechts (bei x + 36, Höhe ground + 13). mode: RAMMER_WARN Licht am Sporn blinkt
 * schnell (Vorwarnung), RAMMER_CHARGE Fahrtstriche hinter dem Heck (rammt).
 */
static void rammer_build(gfx_vshape_t *s)
{
    static const int8_t wheel[] = { 6, 0,  4, 3,  0, 4,  -4, 3,  -6, 0,  -4, -3,  0, -4,
                                    4, -3,  6, 0 };
    static const int8_t body[] = { -2, 10,  28, 10,  36, 13,  28, 16,  20, 16,  16, 20,
                                   6, 20,  2, 16,  -2, 16,  -2, 10 };
    gfx_vs_clear(s);
    for (int k = 0; k < 2; k++) {
        int8_t w[18];
        for (int i = 0; i < 18; i++)
            w[i] = (int8_t)(wheel[i] + (i & 1 ? 4 : (k ? 24 : 4)));
        gfx_vs_poly(s, w, 9);
        gfx_vs_move(s, k ? 24 : 4, 8);              /* Federbein */
        gfx_vs_to(s, k ? 24 : 4, 10);
    }
    gfx_vs_poly(s, body, 10);
}

void draw_rammer(int16_t x, int16_t ground, int16_t t, uint8_t mode)
{
    if (!built)
        shapes_build();
    gfx_vs_draw(x, ground, &vs_rammer);
    if (mode == RAMMER_WARN && ((t >> 1) & 1)) {   /* Licht am Sporn */
        gfx_move(x + 38, ground + 13);
        gfx_to(x + 41, ground + 13);
    } else if (mode == RAMMER_CHARGE) {             /* Fahrtstriche */
        int16_t d = (t & 1) * 3;
        gfx_move(x - 12 - d, ground + 12);
        gfx_to(x - 5 - d, ground + 12);
        gfx_move(x - 16 + d, ground + 16);
        gfx_to(x - 7 + d, ground + 16);
    }
}

void draw_rocket(int16_t x, int16_t y, const int8_t *r)
{
    gfx_move(x, y);
    gfx_to(x + r[0], y + r[1]);                     /* Rumpf */
    gfx_to(x + r[2], y + r[3]);                     /* Flosse 1 */
    gfx_move(x + r[0], y + r[1]);
    gfx_to(x + r[4], y + r[5]);                     /* Flosse 2 */
}

void draw_bomb(int16_t x, int16_t y)
{
    if (!built)
        shapes_build();
    gfx_vs_draw(x, y, &vs_bomb);
}
