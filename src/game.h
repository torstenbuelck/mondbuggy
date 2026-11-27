// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * game.h – Spiellogik: Landschaft, Buggy, Hindernisse (Krater, Felsen), Schüsse,
 * Punkte und Leben. Kennt nur Aktionen (input.h) und Rollen (gfx.h).
 */
#ifndef GAME_H
#define GAME_H

#include <stdbool.h>
#include <stdint.h>

#define GAME_SEED 0x1234               /* Strecke des echten Spiels (immer gleich) */
void     game_init(void);              /* neues Spiel: game_start(GAME_SEED, false) */
/* Spiel mit Strecke seed; scenery: nur Kulisse (Titelbild) – Landschaft und fahrender
 * Buggy, keine Hindernisse, keine UFOs, kein HUD */
void     game_start(uint16_t seed, bool scenery);
bool     game_crashing(void);          /* Absturz läuft gerade (Explosion) */
/* nach einem Absturz: schwarze Seite, dann geht es am letzten Checkpoint weiter */
bool     game_blank(void);
uint8_t  game_section(void);           /* aktueller Abschnitt, ab 1 (wie auf dem Schild) */
/* Zeitmessung -P: Einblendung läuft bzw. stärkste Sorte am Himmel */
enum { GT_PLAIN, GT_SAUCER, GT_SPINNER, GT_HUNTER, GT_MOTHER, GT_RAMMER, GT_MSG };
uint8_t  game_prof_tag(void);
void     game_set_invulnerable(bool on);   /* -U: Treffer bleiben folgenlos (Test) */
void     game_skip_to(uint8_t sec);    /* Test (-L): am Schild von Abschnitt sec (ab 1) beginnen */
uint8_t  game_lives(void);
/*
 * Zeit: Die Logik läuft in festen 50-Hz-Takten (game_update). Was das Auge als
 * Bewegung sieht – Bildlauf und Sprungkurve – rechnet game_frame() je angezeigtem Bild
 * mit dt in 1/300 s weiter: 6 bei 50 Hz (GDP64), 5 bei 60 Hz (Tang-Nano-GDP).
 */
#define GAME_TICK 6                    /* ein Logiktakt in 1/300 s */
void     game_update(uint8_t act);     /* ein Logiktakt (1/50 s), act = ACT_*-Maske */
void     game_frame(uint8_t dt);       /* je angezeigtem Bild: Bildlauf, Sprung */
void     game_draw(void);              /* Szene und Spiel-HUD zeichnen */
bool     game_over(void);
uint8_t  game_autopilot(void);         /* ACT_*-Maske eines einfachen Autopiloten (Tests, Demo) */
uint32_t game_score(void);

typedef struct {
    uint16_t craters;   /* übersprungen */
    uint16_t rocks;     /* zerstört */
    uint16_t passed;    /* Felsen übersprungen */
    uint16_t crashes;
    uint16_t bomb_hits; /* davon Bombentreffer */
    uint16_t ufos;      /* abgeschossen */
    uint16_t bombs;     /* abgeschossen */
    uint16_t bomb_craters; /* von Bomben neu gerissen */
    uint16_t bomb_grown;   /* von Bomben vergrößert */
    uint16_t rock_cratered; /* Felsen durch Bombe zum Krater */
    uint16_t carpets;   /* Bombenteppiche des Flaggschiffs */
    uint16_t sections;  /* Checkpoints erreicht */
    uint16_t rockets_fired; /* Raketen gestartet */
    uint16_t rockets;   /* Raketen abgeschossen */
    uint16_t rocket_hits; /* Abstürze durch Raketen */
    uint16_t extra_lives; /* Extraleben bekommen */
    uint16_t rammers;   /* feindliche Buggys erschienen */
    uint16_t rammers_shot; /* ... abgeschossen */
    uint16_t rammers_lost; /* ... an Krater/Felsen zerschellt */
    uint16_t rammer_hits;  /* Abstürze durch ihn (gerammt oder auf ihm gelandet) */
    uint16_t shielded;  /* unverwundbar (-U): Treffer ohne Folgen */
} game_stats_t;
const game_stats_t *game_stats(void);

#endif /* GAME_H */
