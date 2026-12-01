// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * input.h – Eingabeschicht: liefert je Bild Spielaktionen statt Tasten.
 *
 * Tastatur (immer aktiv): KEY-Karte bzw. PS/2 des Tang Nano melden nur Tastendrücke,
 * kein Loslassen. Jede Taste erzeugt deshalb ein Ereignis.
 * Joystick an der IOE (optional): echter Zustand. Sprung/Feuer als Flanke,
 * schneller/langsamer als Zustand; bei der Tastatur gilt eine Taste als gehalten,
 * solange ihre automatische Wiederholung kommt.
 * Der Spielcode fragt nur Aktionen ab und kennt weder Tasten noch Bits.
 */
#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>
#include <stdint.h>

/* ACT_FASTER/ACT_SLOWER sind Zustände (gehalten), alle anderen Ereignisse (gedrückt). */
enum {
    ACT_FASTER = 1u << 0,
    ACT_SLOWER = 1u << 1,
    ACT_JUMP   = 1u << 2,
    ACT_FIRE   = 1u << 3,
    ACT_PAUSE  = 1u << 4,
    ACT_QUIT   = 1u << 5,
    ACT_MUSIC  = 1u << 6,
};

/* Belegung des Joysticks an der IOE */
typedef enum {
    JOY_NONE,       /* kein Joystick */
    JOY_IOE,        /* Bit 0 links, 1 rechts, 2 hoch, 3 runter, 4 Feuer (echte IOE, 22.11.2026) */
    JOY_BOOK,       /* Bit 0 rechts, 1 links, 2 hoch, 3 runter, 4 Feuer (NKC-Buch, Emulator) */
    JOY_ATARI,      /* Bit 0 hoch, 1 runter, 2 links, 3 rechts, 4 Feuer (Atari-Stecker) */
} joy_layout_t;

/* port: PORT_IOE_A oder PORT_IOE_B. Die Polarität wird beim Start aus dem Ruhewert
 * bestimmt (Stick dabei nicht bewegen). */
void input_init(joy_layout_t layout, uint8_t port);
uint8_t input_poll(void);          /* einmal je Bild: Bitmaske ACT_* */
void input_set_steps(uint8_t n);   /* VSyncs je Bild (Nachlauf der Tempotasten), Standard 1 */
const char *input_joy_name(void);  /* für Statusanzeigen */

/*
 * Textmodus für die Namenseingabe: Die Tastatur liefert dann Zeichen statt Aktionen
 * (sonst wären W, A, S, D, F, M … belegt). input_poll() meldet nur noch ACT_QUIT (ESC);
 * alles andere holt input_text_key() aus einer kleinen Warteschlange:
 *   'A'–'Z', '0'–'9', '-', ' '   getippte Zeichen (Kleinbuchstaben werden groß)
 *   NAV_UP/NAV_DOWN              Cursor hoch/runter, Joystick hoch/runter (mit Wiederholung)
 *   NAV_LEFT/NAV_RIGHT           Cursor links/rechts, Joystick links/rechts
 *   NAV_BACK                     Rückschritt (Taste 0x08 bzw. 0x7F)
 *   NAV_NEXT                     Feuerknopf des Joysticks
 *   NAV_DONE                     Return
 */
enum { NAV_UP = 0x80, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_NEXT, NAV_DONE, NAV_BACK };
/* Vom Joystick stammende NAV_*-Codes tragen zusätzlich dieses Bit (0x90…), damit die
 * Namenseingabe Joystick und Cursortasten unterscheiden kann */
#define NAV_FROM_JOY 0x10
void input_text_mode(bool on);
int  input_text_key(void);         /* nächstes Zeichen/NAV_* oder 0 */

#endif /* INPUT_H */
