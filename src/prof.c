// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * prof.c – Zeitmessung je Bildabschnitt mit dem FPGA-Timer (siehe prof.h).
 */
#include <stdio.h>
#include <stdint.h>

#include "prof.h"
#include "gdp.h"
#include "gfx.h"
#include "timer.h"

bool prof_on;

static uint16_t last;
static uint32_t sum[P_COUNT];
static uint16_t peak[P_COUNT];
static uint16_t cur[P_COUNT];        /* laufendes Bild */
static uint32_t frames;
static uint32_t busy_sum;            /* Bildzeit ohne VSync-Warten */
static uint16_t busy_peak;
static uint32_t over;                /* Bilder mit Arbeitszeit > Bilddauer (VSync verpasst) */
static uint16_t budget;              /* Bilddauer in µs: 20000 bei 50 Hz, 16667 bei 60 Hz */

/* je Zustand */
static const char *const *tag_names;
static int      n_tags;
static uint32_t tag_frames[PROF_TAGS];
static uint32_t tag_sum[PROF_TAGS];
static uint16_t tag_peak[PROF_TAGS];
static uint32_t tag_over[PROF_TAGS];

static const char *const names[P_COUNT] = {
    "Logik", "Autopilot", "Loeschen", "Berge fern", "Berge nah", "Boden",
    "Objekte", "HUD", "Texte", "VSync-Warten", "Sound",
};

void prof_set_tags(const char *const *names, int n)
{
    tag_names = names;
    n_tags = n > PROF_TAGS ? PROF_TAGS : n;
}

void prof_start(void)
{
    timer_run();
    budget = (uint16_t)(1000000UL / gfx_frame_rate());
    if (gfx_vsync_period()) {
        budget = gfx_vsync_period();    /* beim Start über den Timer gemessen (gfx.c) */
    } else if (gfx_has_vsync()) {
        /* Echte Bilddauer messen: Die Tang-Nano-GDP hat 60,3 Hz (16,58 ms), nicht genau
         * 60 – mit 16,67 ms fielen knapp verpasste Bilder nicht auf. 8 Bilder einzeln
         * (der 16-Bit-Zähler läuft nach 65 ms über). */
        uint32_t sum = 0;
        gdp_wait_vsync();
        uint16_t t = timer_read();
        for (int i = 0; i < 8; i++) {
            gdp_wait_vsync();
            uint16_t now = timer_read();
            sum += (uint16_t)(t - now);
            t = now;
        }
        if (sum)                    /* ohne Timer (Emulator): Wert aus der Bildrate */
            budget = (uint16_t)(sum >> 3);
    }
    prof_on = true;
    last = timer_read();
}

void prof_stop(void)
{
    if (prof_on && !gfx_uses_timer())  /* sonst braucht ihn der Bildtakt noch */
        timer_halt();
    prof_on = false;
}

void prof_mark_(prof_part_t p)
{
    /* P_LOGIC/P_AUTO ohne Warten: die Logik läuft parallel zum Löschen der Seite */
    if (p != P_LOGIC && p != P_AUTO)
        gdp_wait();
    uint16_t now = timer_read();
    uint16_t d = (uint16_t)(last - now);     /* zählt abwärts */
    last = now;
    cur[p] += d;
}

void prof_frame_end(int tag)
{
    if (!prof_on)
        return;
    uint16_t busy = 0;
    for (int i = 0; i < P_COUNT; i++) {
        sum[i] += cur[i];
        if (cur[i] > peak[i])
            peak[i] = cur[i];
        if (i != P_VSYNC)
            busy += cur[i];
        cur[i] = 0;
    }
    busy_sum += busy;
    if (busy > busy_peak)
        busy_peak = busy;
    if (busy > budget)
        over++;
    frames++;
    if (tag >= 0 && tag < PROF_TAGS) {
        tag_frames[tag]++;
        tag_sum[tag] += busy;
        if (busy > tag_peak[tag])
            tag_peak[tag] = busy;
        if (busy > budget)
            tag_over[tag]++;
    }
}

void prof_report(void)
{
    if (!frames)
        return;
    iprintf("Zeitmessung (us je Bild, %lu Bilder):  Mittel  Spitze\r\n", (unsigned long)frames);
    for (int i = 0; i < P_COUNT; i++)
        if (peak[i] >= 100 || i == P_LOGIC)  /* Kleinkram (Sound) weglassen: Platz */
            iprintf("  %-14s %6lu  %6u\r\n", names[i],
                    (unsigned long)(sum[i] / frames), (unsigned)peak[i]);
    iprintf("  %-14s %6lu  %6u   > %u us: %lu Bilder\r\n", "Arbeit gesamt",
            (unsigned long)(busy_sum / frames), (unsigned)busy_peak, (unsigned)budget,
            (unsigned long)over);
    iprintf("Arbeit je Zustand (us):       Bilder  Mittel  Spitze  > %u us\r\n", (unsigned)budget);
    for (int t = 0; t < n_tags; t++) {
        if (!tag_frames[t])
            continue;
        iprintf("  %-19s %8lu  %6lu  %6u  %6lu\r\n", tag_names[t],
                (unsigned long)tag_frames[t], (unsigned long)(tag_sum[t] / tag_frames[t]),
                (unsigned)tag_peak[t], (unsigned long)tag_over[t]);
    }
}

/* ------------------------------------------------------------------------- */
/* Messlauf -B                                                               */
/* ------------------------------------------------------------------------- */

#define BENCH_N 100

typedef struct {
    const char *name;
    uint32_t us;        /* gesamt für n Vorgänge */
    uint16_t n;
} bench_t;

static bench_t bench[16];
static int n_bench;

static uint32_t t_acc;
static void t_begin(void) { gdp_wait(); last = timer_read(); t_acc = 0; }
static void t_add(void)   { uint16_t now = timer_read(); t_acc += (uint16_t)(last - now); last = now; }
static void t_end(const char *name, uint16_t n)
{
    gdp_wait();
    t_add();
    bench[n_bench++] = (bench_t){ name, t_acc, n };
}

/* n Linien mit festem Vektor, Startpunkte über die Seite verteilt */
static void bench_lines(const char *name, int16_t dx, int16_t dy)
{
    t_begin();
    for (int i = 0; i < BENCH_N; i++) {
        int16_t x = (int16_t)(260 + (i & 7) * 4 - (dx > 0 ? dx / 2 : 0));
        int16_t y = (int16_t)(20 + (i & 15) * 2);
        gdp_line(x, y, x + dx, y + dy);
        if ((i & 15) == 15)
            t_add();            /* Zwischenstand: 16-Bit-Zähler läuft nach 65 ms über */
    }
    t_end(name, BENCH_N);
}

void prof_bench(void)
{
    prof_start();
    prof_on = false;            /* keine Abschnittsmessung */
    n_bench = 0;

    bench_lines("Linie  1 waagerecht", 1, 0);
    bench_lines("Linie 16 waagerecht", 16, 0);
    bench_lines("Linie 64 waagerecht", 64, 0);
    bench_lines("Linie 64 senkrecht", 0, 64);
    bench_lines("Linie 64 diagonal", 64, 64);
    bench_lines("Linie 64x20 schraeg", 64, 20);
    bench_lines("Linie 200 waagerecht", 200, 0);

    /* Linienzug über gfx_to (schneller Weg): Zickzack 16 × ±5 */
    gfx_role(ROLE_GROUND);
    t_begin();
    for (int r = 0; r < BENCH_N / 25; r++) {
        gfx_move(50, 60 + r * 12);
        for (int i = 0; i < 25; i++)
            gfx_to(66 + i * 16, (i & 1) ? 60 + r * 12 : 65 + r * 12);
        t_add();
    }
    t_end("Linienzug gfx_to", BENCH_N);

    /* gfx_line mit Clipping (Start links außerhalb) */
    t_begin();
    for (int i = 0; i < BENCH_N; i++) {
        gfx_line(-20, 30 + (i & 15), 40, 50 + (i & 15));
        if ((i & 15) == 15)
            t_add();
    }
    t_end("gfx_line geclippt", BENCH_N);

    /* Zeichen */
    t_begin();
    for (int i = 0; i < BENCH_N / 10; i++) {
        gdp_text(10, 100 + (i & 7) * 10, 0x11, "ABCDEFGHIJ");
        if ((i & 3) == 3)
            t_add();
    }
    t_end("Zeichen (0x11)", BENCH_N);

    t_begin();
    for (int i = 0; i < BENCH_N / 10; i++) {
        gdp_text(10, 20 + (i & 7) * 20, 0x22, "ABCDEFGHIJ");
        if ((i & 3) == 3)
            t_add();
    }
    t_end("Zeichen (0x22)", BENCH_N);

    t_begin();
    for (int i = 0; i < BENCH_N / 10; i++) {
        gdp_text(10, 20 + (i & 3) * 40, 0x43, "ABCDEFGHIJ");
        t_add();
    }
    t_end("Zeichen (0x43)", BENCH_N);

    /* Farbe/Linienstil setzen */
    t_begin();
    for (int i = 0; i < BENCH_N; i++)
        gfx_role((gfx_role_t)(i & 7));
    t_end("gfx_role", BENCH_N);

    /* Seite löschen */
    t_begin();
    for (int i = 0; i < 10; i++) {
        gdp_clear();
        gdp_wait();
        t_add();
    }
    t_end("Seite loeschen", 10);

    prof_stop();
}

void prof_bench_report(void)
{
    iprintf("Messlauf (us je Vorgang):\r\n");
    for (int i = 0; i < n_bench; i++) {
        uint32_t per10 = bench[i].us * 10 / bench[i].n;
        iprintf("  %-22s %5lu.%lu\r\n", bench[i].name,
                (unsigned long)(per10 / 10), (unsigned long)(per10 % 10));
    }
}
