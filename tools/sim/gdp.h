// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/* Attrappe für die Simulation (tools/sim) */
#ifndef NKC_GDP_H
#define NKC_GDP_H
#define GDP_WIDTH  512
#define GDP_HEIGHT 256
#include <stdint.h>
static inline void gdp_vec(int16_t x0, int16_t y0, uint8_t ax, uint8_t ay, uint8_t c)
{ (void)x0; (void)y0; (void)ax; (void)ay; (void)c; }
#endif
