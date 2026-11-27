// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/* Attrappe für die Simulation (tools/sim): Gegnerformen ohne Wirkung */
#ifndef SHAPES_H
#define SHAPES_H
#include <stdbool.h>
#include <stdint.h>
#define SPINNER_STAGES 6
#define HUNTER_LEFT  (-2)
#define HUNTER_RIGHT   2
static inline void draw_saucer(int16_t x, int16_t y, int16_t t) { (void)x; (void)y; (void)t; }
static inline void draw_spinner(int16_t x, int16_t y, int s) { (void)x; (void)y; (void)s; }
static inline void draw_bomb(int16_t x, int16_t y) { (void)x; (void)y; }
static inline void draw_hunter(int16_t x, int16_t y, int16_t t, bool w, int8_t r)
{ (void)x; (void)y; (void)t; (void)w; (void)r; }
static inline void draw_rocket(int16_t x, int16_t y, const int8_t *r) { (void)x; (void)y; (void)r; }
enum { RAMMER_DRIVE, RAMMER_WARN, RAMMER_CHARGE };
static inline void draw_rammer(int16_t x, int16_t g, int16_t t, uint8_t m)
{ (void)x; (void)g; (void)t; (void)m; }
static inline void draw_mother(int16_t x, int16_t y, int16_t t, bool w, uint8_t d)
{ (void)x; (void)y; (void)t; (void)w; (void)d; }
#define BIG_DMG 8
static inline void draw_mother_big(int16_t x, int16_t y, int16_t t, bool w, uint8_t d)
{ (void)x; (void)y; (void)t; (void)w; (void)d; }
#endif
