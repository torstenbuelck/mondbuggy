// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/* Attrappe für die Simulation (tools/sim) */
#ifndef SOUND_H
#define SOUND_H
typedef enum { SFX_JUMP, SFX_SHOT, SFX_EXPLOSION, SFX_COUNT } sfx_t;
static inline void snd_play(sfx_t s) { (void)s; }
#endif
