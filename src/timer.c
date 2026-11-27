// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * timer.c – FPGA-Timer (siehe timer.h).
 */
#include "timer.h"
#include "nkc_io.h"

#define PORT_T1_CTRL 0xF4   /* Bit 0 Lauf, Bit 2-1 Schreibmodus (2 = Zähler + Nachladewert) */
#define PORT_T1_HI   0xF5
#define PORT_T1_LO   0xF6

static bool running;

void timer_run(void)
{
    if (running)
        return;                      /* nicht neu laden: andere Nutzer zählen mit */
    NKC_IO(PORT_T1_CTRL) = 0x04;     /* anhalten, Schreibmodus „beide“ */
    NKC_IO(PORT_T1_HI) = 0xFF;
    NKC_IO(PORT_T1_LO) = 0xFF;       /* Zähler und Nachladewert = 0xFFFF */
    NKC_IO(PORT_T1_CTRL) = 0x05;     /* laufen, ohne Interrupt */
    running = true;
}

void timer_halt(void)
{
    if (running)
        NKC_IO(PORT_T1_CTRL) = 0x00;
    running = false;
}

bool timer_running(void)
{
    return running;
}

/* 16-Bit-Zähler ohne Zwischenspeicher: High-Byte vor und nach dem Low-Byte lesen */
uint16_t timer_read(void)
{
    uint8_t h1, l, h2;
    do {
        h1 = NKC_IO(PORT_T1_HI);
        l  = NKC_IO(PORT_T1_LO);
        h2 = NKC_IO(PORT_T1_HI);
    } while (h1 != h2);
    return (uint16_t)((h1 << 8) | l);
}

/*
 * Zählt er? Mit 1 MHz ändert sich der Wert spätestens nach 1 µs, also nach wenigen
 * Lesezugriffen. Ohne Timer (Emulator, originale Hardware) bleibt der Wert stehen.
 */
bool timer_detect(void)
{
    timer_run();
    uint16_t t0 = timer_read();
    for (uint16_t i = 0; i < 1000; i++)
        if (timer_read() != t0)
            return true;
    timer_halt();
    return false;
}
