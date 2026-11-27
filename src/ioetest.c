// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * ioetest.c – IOETEST.68K: die beiden IOE-Eingabeports laufend anzeigen.
 *
 * Zum Ermitteln der Joystick-Belegung an der echten IOE: Stick bewegen, Feuer drücken
 * und ablesen, welches Bit sich wie ändert (1 = gedrückt oder 0 = gedrückt?).
 * ESC beendet.
 *
 * Im Emulator wirken Cursortasten und Ziffernblock-Enter (bzw. ein USB-Joystick) auf
 * die IOE.
 */
#include <stdio.h>
#include "nkc/nkc.h"

#include "gfx.h"
#include "gdp.h"
#include "nkc_io.h"

#define KEY_ESC 27

static void bits(char *dst, uint8_t v)
{
    for (int b = 7; b >= 0; b--) {
        *dst++ = (v & (1u << b)) ? '1' : '0';
        *dst++ = ' ';
    }
    *dst = '\0';
}

int main(void)
{
    gp_clearscreen();
    gfx_init(false);

    uint8_t prev[2] = { NKC_IO(PORT_IOE_A), NKC_IO(PORT_IOE_B) };
    uint8_t start[2] = { prev[0], prev[1] };
    char last[48] = "noch keine";
    char line[48];
    long changes = 0;

    for (;;) {
        uint8_t v[2] = { NKC_IO(PORT_IOE_A), NKC_IO(PORT_IOE_B) };

        for (int p = 0; p < 2; p++) {
            uint8_t diff = (uint8_t)(v[p] ^ prev[p]);
            for (int b = 0; b < 8; b++) {
                if (diff & (1u << b)) {
                    siprintf(last, "Port %c Bit %d: %d -> %d", 'A' + p, b,
                            (prev[p] >> b) & 1, (v[p] >> b) & 1);
                    changes++;
                }
            }
            prev[p] = v[p];
        }

        gfx_begin_frame();
        gfx_role(ROLE_HUD);
        gfx_text(8, 228, 0x22, "IOE-TEST   ESC = Ende");
        gfx_text(8, 196, 0x11, "Bit:                  7 6 5 4 3 2 1 0");
        for (int p = 0; p < 2; p++) {
            char b[20];
            bits(b, v[p]);
            siprintf(line, "Port %c (0x%02X): %s  = %02X", 'A' + p, 0x30 + p, b, v[p]);
            gfx_text(8, 176 - p * 20, 0x11, line);
        }
        gfx_text(8, 136, 0x11, gfx_has_vsync() ? "Bildtakt: VSYNC" :
                                  gfx_has_timer() ? "Bildtakt: Timer" : "Bildtakt: Warteschleife");
        siprintf(line, "Ruhewerte beim Start: A=%02X B=%02X", start[0], start[1]);
        gfx_text(8, 116, 0x11, line);
        siprintf(line, "Letzte Aenderung (%ld): %s", changes, last);
        gfx_text(8, 96, 0x11, line);
        gfx_text(8, 56, 0x11, "Stick langsam in jede Richtung, dann Feuer.");
        gfx_text(8, 40, 0x11, "Ablesen: welches Bit, und 0->1 oder 1->0?");
        gfx_end_frame();

        if (gp_csts() && gp_ci() == KEY_ESC)
            break;
    }

    gfx_shutdown();
    gp_clearscreen();
    iprintf("IOETEST beendet. Ruhewerte A=%02X B=%02X\r\n", start[0], start[1]);
    return 0;
}
