// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * shapes.h – Formen der Gegner (Entwurf vom 24.11.2026, vom Nutzer abgenommen).
 *
 * Gemeinsam für Spiel, Titelbild und das Probebild FORMEN. Die Funktionen setzen
 * keine Rolle: Der Aufrufer wählt sie vorher (ein Wechsel kostet ~60 µs, mehrere
 * Gegner gleicher Sorte zeichnen so ohne Wechsel).
 * t ist ein Bild- bzw. Taktzähler für die Bewegung (Licht, Flamme, Lauflicht).
 */
#ifndef SHAPES_H
#define SHAPES_H

#include <stdbool.h>
#include <stdint.h>

#define SPINNER_STAGES 6

/* Untertasse 24×7, Mitte (x, y) auf der Rumpfkante, umlaufendes Licht (ROLE_ENEMY) */
void draw_saucer(int16_t x, int16_t y, int16_t t);
/* Kreisel ~26×18 um (cx, cy), Drehstufe 0..SPINNER_STAGES-1 (ROLE_SPINNER) */
void draw_spinner(int16_t cx, int16_t cy, int stage);
/* Jäger ~34×10 ab (x, y) unten links; dir -2 Spitze links … 0 von vorn … 2 rechts
 * (Wenden über ±1 halb); warn: Licht blinkt schnell (ROLE_HUNTER) */
#define HUNTER_LEFT  (-2)
#define HUNTER_RIGHT   2
void draw_hunter(int16_t x, int16_t y, int16_t t, bool warn, int8_t dir);
/* Mutterschiff ~56×12 ab (x, y) unten links; warn: Kanonen blinken; dmg: Treffer
 * bisher (0–4, Beulen, ab 3 Rauch) (ROLE_MOTHER) */
void draw_mother(int16_t x, int16_t y, int16_t t, bool warn, uint8_t dmg);
/* großes Mutterschiff ~84×22 ab (x, y) unten links, Kanonen bis y-6; warn: Kanonen
 * blinken; dmg: Treffer bisher (0..BIG_DMG-1: Beulen, ab 4 Rauch, ab 6 zweimal) */
#define BIG_DMG 8
void draw_mother_big(int16_t x, int16_t y, int16_t t, bool warn, uint8_t dmg);
/* feindlicher Buggy ~38×20 von x-2 bis x+36 (Sporn), ground = Bodenhöhe; t Takt für
 * das Blinken; mode: fährt, Vorwarnung (Licht blinkt), rammt (Fahrtstriche) (ROLE_RAMMER) */
enum { RAMMER_DRIVE, RAMMER_WARN, RAMMER_CHARGE };
void draw_rammer(int16_t x, int16_t ground, int16_t t, uint8_t mode);
/* Rakete: Spitze (x, y), r = Schwanz, Flosse 1, Flosse 2 relativ zur Spitze (ROLE_ROCKET) */
void draw_rocket(int16_t x, int16_t y, const int8_t *r);
/* Bombe: Raute 5×7 um (x, y) (ROLE_BOMB) */
void draw_bomb(int16_t x, int16_t y);
/* Vektorformen bauen (geschieht beim ersten Zeichnen auch von selbst) */
void shapes_build(void);
/* Gegner verdecken, was hinter ihnen liegt (Radierer vor jeder Form, gfx_mask_*);
 * baut beim ersten Einschalten die Silhouetten. Nur auf schnellen Maschinen. */
void shapes_set_opaque(bool on);
bool shapes_opaque(void);

#endif /* SHAPES_H */
