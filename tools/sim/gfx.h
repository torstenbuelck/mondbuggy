// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/* Attrappe für die Simulation (tools/sim): Grafik ohne Wirkung */
#ifndef GFX_H
#define GFX_H
#include <stdbool.h>
#include <stdint.h>
#include "gdp.h"
typedef enum {
    ROLE_PLAYER, ROLE_ENEMY, ROLE_BOMB, ROLE_SHOT, ROLE_GROUND, ROLE_ROCK,
    ROLE_MOUNTAIN_FAR, ROLE_MOUNTAIN_NEAR, ROLE_HUD, ROLE_TITLE,
    ROLE_SPINNER, ROLE_HUNTER, ROLE_MOTHER, ROLE_RAMMER, ROLE_ROCKET, ROLE_COUNT
} gfx_role_t;
static bool gfx_hidden;
static int16_t gfx_px, gfx_py;
static bool gfx_fast;
static inline void gfx_role(gfx_role_t r) { (void)r; }
static inline void gfx_line(int16_t a, int16_t b, int16_t c, int16_t d) { (void)a; (void)b; (void)c; (void)d; }
static inline void gfx_text(int16_t x, int16_t y, uint8_t s, const char *t) { (void)x; (void)y; (void)s; (void)t; }
static inline void gfx_move(int16_t x, int16_t y) { (void)x; (void)y; }
static inline void gfx_to(int16_t x, int16_t y) { (void)x; (void)y; }
typedef struct { uint8_t len; } gfx_vshape_t;
static inline void gfx_vs_clear(gfx_vshape_t *s) { s->len = 0; }
static inline void gfx_vs_move(gfx_vshape_t *s, int16_t x, int16_t y) { (void)s; (void)x; (void)y; }
static inline void gfx_vs_to(gfx_vshape_t *s, int16_t x, int16_t y) { (void)s; (void)x; (void)y; }
static inline void gfx_vs_poly(gfx_vshape_t *s, const int8_t *p, int n) { (void)s; (void)p; (void)n; }
static inline void gfx_vs_draw(int16_t x, int16_t y, const gfx_vshape_t *s) { (void)x; (void)y; (void)s; }
#endif
