// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * input.c – Tastatur und IOE-Joystick -> Spielaktionen.
 */
#include <ctype.h>

#include "input.h"
#include "nkc_io.h"

#define KEY_ESC 27

/*
 * Die Tastatur meldet kein Loslassen. Schneller/langsamer gilt als gehalten, solange die
 * automatische Wiederholung der Taste kommt, plus Nachlauf. Der Nachlauf muss die
 * Anfangsverzögerung der Wiederholung überbrücken (Tang Nano: 250 ms = 12,5 Bilder).
 */
#define KEY_HOLD_FRAMES 16
/* VSyncs je Bild (fester Bildtakt der originalen GDP, gfx_frame_steps): Der Nachlauf
 * zählt VSyncs, nicht Bilder – mit 2 VSyncs je Bild wären es sonst 640 statt 320 ms */
static uint8_t frame_steps = 1;

void input_set_steps(uint8_t n)
{
    frame_steps = n ? n : 1;
}

typedef struct {
    uint8_t up, down, left, right, fire;   /* Bitmasken */
} joy_bits_t;

static const joy_bits_t layouts[] = {
    [JOY_NONE]  = { 0, 0, 0, 0, 0 },
    [JOY_IOE]   = { 0x04, 0x08, 0x01, 0x02, 0x10 },
    [JOY_BOOK]  = { 0x04, 0x08, 0x02, 0x01, 0x10 },
    [JOY_ATARI] = { 0x01, 0x02, 0x04, 0x08, 0x10 },
};

static joy_layout_t layout;
static uint8_t      joy_port;
static uint8_t      joy_invert;     /* 0x1F: gedrückt = 0 */
static uint8_t      joy_prev;       /* normierter Zustand des letzten Bildes */
static uint8_t      key_fast, key_slow;   /* Restbilder „gehalten“ per Tastatur */

static uint8_t joy_read(void)
{
    return (uint8_t)((NKC_IO(joy_port) ^ joy_invert) & 0x1F);
}

void input_init(joy_layout_t l, uint8_t port)
{
    layout = l;
    joy_port = port;
    joy_invert = 0;
    joy_prev = 0;
    key_fast = key_slow = 0;
    if (layout != JOY_NONE) {
        /* Ruhewert: überwiegend gesetzte Bits -> Leitungen ziehen bei Druck auf 0 */
        uint8_t rest = (uint8_t)(NKC_IO(joy_port) & 0x1F);
        uint8_t ones = 0;
        for (uint8_t m = 1; m < 0x20; m <<= 1)
            if (rest & m)
                ones++;
        joy_invert = ones >= 3 ? 0x1F : 0x00;
        joy_prev = joy_read();
    }
}

const char *input_joy_name(void)
{
    switch (layout) {
    case JOY_IOE:   return "JOY-IOE";
    case JOY_BOOK:  return "JOY-BUCH";
    case JOY_ATARI: return "JOY-ATARI";
    default:        return "TASTATUR";
    }
}

static uint8_t key_action(char c)
{
    switch ((unsigned char)c) {
    /* Cursortasten kommen als WordStar-Codes (Emulator und PS2_Decoder.vhd) */
    case 0x04:                            /* Cursor rechts (Ctrl-D) */
        return ACT_FASTER;
    case 0x13:                            /* Cursor links (Ctrl-S) */
        return ACT_SLOWER;
    case 0x05:                            /* Cursor hoch (Ctrl-E) */
    case ' ':
        return ACT_JUMP;
    case '\r':
        return ACT_FIRE;
    case KEY_ESC:
        return ACT_QUIT;
    default:
        break;
    }
    switch (toupper((unsigned char)c)) {
    case 'D': return ACT_FASTER;
    case 'A': return ACT_SLOWER;
    case 'W': return ACT_JUMP;
    case 'F': return ACT_FIRE;
    case 'P': return ACT_PAUSE;
    case 'M': return ACT_MUSIC;
    case 'Q': return ACT_QUIT;
    default:  return 0;
    }
}

/*
 * Tastatur direkt an der KEY-Karte lesen, nicht über das Grundprogramm: gp_csts/gp_ci
 * ließen beim Tastendruck das Bild flackern (vermutlich stellt das GP dabei die
 * GDP-Seiten um). Port 0x68: Bit 7 = 0 -> Zeichen in Bit 6-0; Lesen von 0x69 quittiert
 * (PS2Keyboard.vhd: holt das nächste Zeichen aus dem FIFO; Emulator key.c: gleich).
 */
static bool key_get(char *c)
{
    uint8_t k = NKC_IO(PORT_KEY_DATA);
    if (k & 0x80)
        return false;
    (void)NKC_IO(PORT_KEY_DIP);
    *c = (char)(k & 0x7F);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Textmodus (Namenseingabe)                                                 */
/* ------------------------------------------------------------------------- */

#define TQ_SIZE 8
#define JOY_REPEAT_FIRST 15     /* VSyncs bis zur ersten Wiederholung (hoch/runter) */
#define JOY_REPEAT_NEXT   5     /* danach alle n VSyncs */

static bool    text_mode;
static uint8_t tq[TQ_SIZE];
static uint8_t tq_r, tq_n;
static uint8_t joy_rep;         /* Wiederholzähler für hoch/runter */

static void tq_put(uint8_t k)
{
    if (tq_n < TQ_SIZE) {
        tq[(uint8_t)(tq_r + tq_n) % TQ_SIZE] = k;
        tq_n++;
    }
}

void input_text_mode(bool on)
{
    text_mode = on;
    tq_r = tq_n = 0;
    joy_rep = 0;
    key_fast = key_slow = 0;
}

int input_text_key(void)
{
    if (!tq_n)
        return 0;
    uint8_t k = tq[tq_r];
    tq_r = (uint8_t)((tq_r + 1) % TQ_SIZE);
    tq_n--;
    return k;
}

static uint8_t text_key(char c)
{
    switch ((unsigned char)c) {
    case 0x05: return NAV_UP;             /* Cursor hoch */
    case 0x18: return NAV_DOWN;           /* Cursor runter */
    case 0x13: return NAV_LEFT;           /* Cursor links */
    case 0x08: case 0x7F: return NAV_BACK;   /* Rückschritt */
    case 0x04: return NAV_RIGHT;          /* Cursor rechts */
    case '\r': case '\n': return NAV_DONE;
    default: break;
    }
    c = (char)toupper((unsigned char)c);
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == ' ')
        return (uint8_t)c;
    return 0;
}

static uint8_t text_poll(void)
{
    uint8_t act = 0;
    char c;
    for (int n = 0; n < 8 && key_get(&c); n++) {
        if (c == KEY_ESC) {
            act |= ACT_QUIT;
            continue;
        }
        uint8_t k = text_key(c);
        if (k)
            tq_put(k);
    }
    if (layout != JOY_NONE) {
        const joy_bits_t *b = &layouts[layout];
        uint8_t now = joy_read();
        uint8_t pressed = (uint8_t)(now & ~joy_prev);
        if (pressed & b->left)  tq_put(NAV_LEFT | NAV_FROM_JOY);
        if (pressed & b->right) tq_put(NAV_RIGHT | NAV_FROM_JOY);
        if (pressed & b->fire)  tq_put(NAV_NEXT | NAV_FROM_JOY);
        /* hoch/runter: gehalten blättert weiter */
        uint8_t ud = (uint8_t)(now & (b->up | b->down));
        if (!ud) {
            joy_rep = 0;
        } else if (joy_rep > frame_steps) {
            joy_rep = (uint8_t)(joy_rep - frame_steps);     /* zählt VSyncs */
        } else {
            tq_put((uint8_t)(((ud & b->up) ? NAV_UP : NAV_DOWN) | NAV_FROM_JOY));
            joy_rep = (pressed & ud) ? JOY_REPEAT_FIRST : JOY_REPEAT_NEXT;
        }
        joy_prev = now;
    }
    return act;
}

uint8_t input_poll(void)
{
    uint8_t act = 0;
    char c;

    if (text_mode)
        return text_poll();

    /* Tastatur: alle anstehenden Zeichen abholen (Wiederholung läuft dort auf) */
    for (int n = 0; n < 8 && key_get(&c); n++) {
        uint8_t a = key_action(c);
        if (a & ACT_FASTER) { key_fast = KEY_HOLD_FRAMES; key_slow = 0; }
        if (a & ACT_SLOWER) { key_slow = KEY_HOLD_FRAMES; key_fast = 0; }
        act |= (uint8_t)(a & ~(ACT_FASTER | ACT_SLOWER));
    }
    if (key_fast) {
        act |= ACT_FASTER;
        key_fast = key_fast > frame_steps ? (uint8_t)(key_fast - frame_steps) : 0;
    }
    if (key_slow) {
        act |= ACT_SLOWER;
        key_slow = key_slow > frame_steps ? (uint8_t)(key_slow - frame_steps) : 0;
    }

    if (layout != JOY_NONE) {
        const joy_bits_t *b = &layouts[layout];
        uint8_t now = joy_read();
        uint8_t pressed = (uint8_t)(now & ~joy_prev);     /* Flanke 0 -> 1 */

        if (pressed & b->up)   act |= ACT_JUMP;
        if (pressed & b->fire) act |= ACT_FIRE;

        if (now & b->right) act |= ACT_FASTER;
        if (now & b->left)  act |= ACT_SLOWER;
        joy_prev = now;
    }
    if ((act & ACT_FASTER) && (act & ACT_SLOWER))
        act &= (uint8_t)~(ACT_FASTER | ACT_SLOWER);
    return act;
}
