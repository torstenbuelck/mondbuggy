// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * sound.h – AY-3-8910 der NKC-Soundkarte: Musik und Soundeffekte.
 *
 * Alles wird bildweise getaktet: snd_frame() einmal je Bild (50 Hz) aufrufen.
 * Kein Timer-Interrupt nötig, läuft daher auch ohne FPGA-Timer.
 *
 * Musik: music_data[] wird beim Bauen von tools/vgm2c.py aus einer VGM erzeugt
 * (Standard music/theme.vgm, austauschbar über make MUSIC=datei.vgm).
 * Effekte belegen vorübergehend Kanal C (Schlagzeug der Musik).
 */
#ifndef SOUND_H
#define SOUND_H

#include <stdbool.h>

typedef enum {
    SFX_JUMP,
    SFX_SHOT,
    SFX_EXPLOSION,
    SFX_COUNT
} sfx_t;

void snd_init(void);
void snd_shutdown(void);
void snd_music(bool on);
void snd_hush(void);    /* vor langen Pausen: stumm bis zum nächsten snd_frame */
bool snd_music_on(void);
void snd_play(sfx_t s);
void snd_frame(void);

#endif /* SOUND_H */
