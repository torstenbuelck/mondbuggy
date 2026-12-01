// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * sound.c – AY-3-8910: Musik-Player (Bildliste aus vgm2c.py) und Soundeffekte.
 *
 * Register 0..13 des AY:
 *   0/1, 2/3, 4/5  Tonperiode A, B, C (12 Bit)   6  Rauschperiode (5 Bit)
 *   7              Mixer: Bit 0-2 Ton aus, Bit 3-5 Rauschen aus (A, B, C)
 *   8, 9, 10       Lautstärke A, B, C (Bit 4 = Hüllkurve)
 *   11/12          Hüllkurvenperiode   13  Hüllkurvenform (Schreiben startet neu)
 * Takt der NKC-Soundkarte: 2 MHz -> f = 2 000 000 / (16 * Periode).
 */
#include <stdint.h>
#include "sound.h"
#include "nkc_io.h"

/* von tools/vgm2c.py erzeugt */
extern const uint8_t  music_data[];
extern const uint16_t music_loop;

#define NREG 14

/* Absenkung der Musik in Lautstärkestufen (0..15) gegenüber den Effekten.
 * Eine AY-Stufe sind oben etwa 1,5–3 dB. Gilt für jede eingebaute VGM. */
#ifndef MUSIC_ATTEN
#define MUSIC_ATTEN 3
#endif

static uint8_t mus[NREG];       /* Registerstand laut Musik */
static uint8_t chip[NREG];      /* zuletzt in den AY geschriebener Stand */
static bool    env_retrigger;   /* Musik hat in diesem Bild Register 13 geschrieben */

static bool           music_enabled;
static const uint8_t *mp;
static uint8_t        mwait;

/* ------------------------------------------------------------------------- */

static void ay_write(uint8_t reg, uint8_t val)
{
    NKC_IO(PORT_SOUND_ADR) = reg;
    NKC_IO(PORT_SOUND_DATA) = val;
    chip[reg] = val;
}

static void music_rewind(void)
{
    mp = music_data;
    mwait = 0;
}

static void music_step(void)
{
    if (mwait) {
        mwait--;
        return;
    }
    for (uint16_t guard = 0; guard < 512; guard++) {
        uint8_t b = *mp;
        if (b < NREG) {
            mus[b] = mp[1];
            if (b == 13)
                env_retrigger = true;
            mp += 2;
        } else if (b > 0x80 && b < 0xFE) {
            mwait = (uint8_t)(b - 0x81);
            mp++;
            return;
        } else if (b == 0xFE) {
            mp = music_data + music_loop;
        } else {                       /* 0xFF: Ende ohne Loop */
            music_enabled = false;
            return;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Soundeffekte: je Bild Tonperiode (0 = aus), Rauschperiode (0 = aus), Lautstärke */

typedef struct {
    uint16_t tone;
    uint8_t  noise;
    uint8_t  vol;
} sfx_frame_t;

#define SFX_END { 0, 0, 0xFF }

static const sfx_frame_t sfx_jump[] = {           /* aufsteigender Ton */
    { 420, 0, 12 }, { 360, 0, 12 }, { 310, 0, 12 }, { 270, 0, 11 }, { 235, 0, 11 },
    { 205, 0, 10 }, { 180, 0, 9 },  { 160, 0, 8 },  { 145, 0, 6 },  { 130, 0, 4 },
    SFX_END
};
static const sfx_frame_t sfx_shot[] = {           /* kurzer fallender Ton */
    { 60, 0, 13 }, { 85, 0, 12 }, { 115, 0, 10 }, { 150, 0, 8 }, { 190, 0, 5 }, { 240, 0, 3 },
    SFX_END
};
static const sfx_frame_t sfx_explosion[] = {      /* Rauschen, tiefer werdend */
    { 0, 12, 15 }, { 0, 14, 15 }, { 0, 16, 14 }, { 0, 18, 14 }, { 0, 20, 13 },
    { 0, 22, 12 }, { 0, 24, 11 }, { 0, 26, 10 }, { 0, 28, 9 },  { 0, 29, 8 },
    { 0, 30, 7 },  { 0, 31, 6 },  { 0, 31, 5 },  { 0, 31, 4 },  { 0, 31, 3 },
    { 0, 31, 2 },  { 0, 31, 1 },
    SFX_END
};

static const sfx_frame_t *const sfx_table[SFX_COUNT] = {
    [SFX_JUMP]      = sfx_jump,
    [SFX_SHOT]      = sfx_shot,
    [SFX_EXPLOSION] = sfx_explosion,
};

static const sfx_frame_t *sfx;   /* laufender Effekt oder NULL */

/* ------------------------------------------------------------------------- */

void snd_init(void)
{
    for (uint8_t r = 0; r < NREG; r++)
        mus[r] = 0;
    mus[7] = 0x3F;                  /* alles aus, IO-Ports als Eingang */
    for (uint8_t r = 0; r < 13; r++)
        ay_write(r, mus[r]);
    sfx = 0;
    env_retrigger = false;
    music_rewind();
    music_enabled = false;
}

void snd_shutdown(void)
{
    ay_write(8, 0);
    ay_write(9, 0);
    ay_write(10, 0);
    ay_write(7, 0x3F);
}

void snd_music(bool on)
{
    if (on && !music_enabled)
        music_rewind();
    music_enabled = on;
    if (!on) {
        mus[8] = mus[9] = mus[10] = 0;
        mus[7] = 0x3F;
    }
}

/* Vor einer langen Pause ohne Takte (Bestenliste speichern): AY stumm schalten, sonst
 * hängt der gerade klingende Ton (Nutzer am 68000, 1.12.2026). Der nächste snd_frame
 * schreibt die Lautstärken wieder (chip[] steht jetzt auf 0). */
void snd_hush(void)
{
    ay_write(8, 0);
    ay_write(9, 0);
    ay_write(10, 0);
}

bool snd_music_on(void)
{
    return music_enabled;
}

void snd_play(sfx_t s)
{
    if (s < SFX_COUNT)
        sfx = sfx_table[s];
}

void snd_frame(void)
{
    env_retrigger = false;
    if (music_enabled)
        music_step();

    uint8_t out[NREG];
    for (uint8_t r = 0; r < NREG; r++)
        out[r] = mus[r];

    /* Musik leiser als die Effekte: feste Lautstärken absenken (Hüllkurvenbetrieb,
     * Bit 4, lässt sich beim AY nicht abschwächen und bleibt unverändert). */
    for (uint8_t r = 8; r <= 10; r++)
        if (!(out[r] & 0x10))
            out[r] = out[r] > MUSIC_ATTEN ? (uint8_t)(out[r] - MUSIC_ATTEN) : 0;

    if (sfx) {
        if (sfx->vol == 0xFF) {
            sfx = 0;                /* Ende: Kanal C wieder der Musik überlassen */
        } else {
            out[4] = (uint8_t)sfx->tone;
            out[5] = (uint8_t)(sfx->tone >> 8);
            out[10] = sfx->vol;
            uint8_t mix = (uint8_t)(out[7] | 0x24);     /* Ton C und Rauschen C aus */
            if (sfx->tone)
                mix &= (uint8_t)~0x04;
            if (sfx->noise) {
                mix &= (uint8_t)~0x20;
                out[6] = sfx->noise;
            }
            out[7] = mix;
            sfx++;
        }
    }
    out[7] &= 0x3F;

    for (uint8_t r = 0; r < 13; r++)
        if (out[r] != chip[r])
            ay_write(r, out[r]);
    if (env_retrigger)
        ay_write(13, mus[13]);
}
