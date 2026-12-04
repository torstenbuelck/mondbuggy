// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * gfx.c – Grafikschicht mit Rollen, Doppelpufferung und Farb-/SW-Abbildung.
 */
#include "gfx.h"
#include <stdio.h>
#include "nkc/nkc.h"     /* _gettime: Echtzeituhr */
#include "gdp.h"
#include "timer.h"

/* Standardfarben der FPGA-GDP (nkc.h); DARK per ODER ergibt dunkle Varianten. */
enum {
    C_BLACK = 0, C_WHITE = 1, C_YELLOW = 2, C_GREEN = 3, C_RED = 4,
    C_BLUE = 5, C_MAGENTA = 6, C_CYAN = 7, C_GRAY = 8, C_DARK = 8,
    C_LIGHTGRAY = 9             /* Tang-Nano-Palette: 8 = #404040, 9 = #808080 */
};

#define HIDE 0xFF   /* Rolle in diesem Modus nicht zeichnen */

typedef struct {
    uint8_t color;        /* Farbmodus: Palettenindex */
    uint8_t style_color;  /* Farbmodus: Linienstil */
    uint8_t style_mono;   /* SW-Modus: Linienstil oder HIDE */
} role_def_t;

static const role_def_t roles[ROLE_COUNT] = {
    [ROLE_PLAYER]        = { C_WHITE,           GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_ENEMY]         = { C_GREEN,           GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_BOMB]          = { C_RED,             GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_SHOT]          = { C_YELLOW,          GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_GROUND]        = { C_YELLOW | C_DARK, GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_ROCK]          = { C_RED,             GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },   /* dunkelrot war am Fernseher kaum zu sehen */
    [ROLE_MOUNTAIN_FAR]  = { C_BLUE,            GDP_STYLE_SOLID,  GDP_STYLE_DOTTED  },
    [ROLE_MOUNTAIN_NEAR] = { C_MAGENTA,         GDP_STYLE_SOLID,  GDP_STYLE_DASHED  },
    [ROLE_HUD]           = { C_CYAN,            GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_TITLE]         = { C_YELLOW,          GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    /* neue Gegner (Entwurf 24.11.2026, Probebild FORMEN.68K); Mutterschiff grau, weil
     * die nahen Berge schon magenta sind – hellgrau seit 25.11.2026 (Nutzer: dunkelgrau
     * zu dunkel) */
    [ROLE_SPINNER]       = { C_CYAN,            GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_HUNTER]        = { C_YELLOW,          GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_MOTHER]        = { C_LIGHTGRAY,       GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_RAMMER]        = { C_RED,             GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
    [ROLE_ROCKET]        = { C_WHITE,           GDP_STYLE_SOLID,  GDP_STYLE_SOLID   },
};

bool gfx_trace;

void gfx_trace_step(const char *s)
{
    if (gfx_trace)
        iprintf("%s\r\n", s);
}

static bool color_mode;
static bool clut_9bit;           /* CLUT nur mit 9 Bit beschreibbar (älterer Bitstream) */
static bool have_vsync;
static uint8_t frame_rate = 50;  /* gemessen (VSync) bzw. 60 mit Ersatztakt über den Timer */
static bool pace_timer;          /* ohne VSync: Bildtakt über den FPGA-Timer */
static bool ignore_vsync;        /* -V: Ersatztakt erzwingen (Test) */
static uint16_t frame_t;         /* Timerstand am Ende des letzten Bilds */
/* Bilddauer der FPGA-GDP in Timerschritten: 1056 × 628 Pixeltakte, der Timer zählt mit
 * Pixeltakt / 40 → 16579,2. Damit läuft der Ersatztakt im Gleichschritt mit der Anzeige
 * (mit 20 ms = 50 Hz zeigte sie jedes 5. Bild doppelt: Nutzer sah es leicht ruckeln). */
#define TIMER_FRAME 16579u
static uint8_t back_page;
bool gfx_hidden;                 /* Rolle wird nicht gezeichnet (SW: HIDE) */
static void measure_rate(void);
static bool measure_rate_timer(void);

/*
 * VSync mit dem FPGA-Timer prüfen (seit 28.11.2026). Andi sah auf dem Tang Nano mit
 * 68020 „50HZ“ und ein viel zu schnelles Spiel, obwohl die GDP 60,3 Hz liefert: Die
 * Messung über die Echtzeituhr war gescheitert (Startwert 50). Ursache unbekannt –
 * entweder stand die Uhr, oder gdp_wait_vsync kam öfter zurück als einmal je Bild.
 * Deshalb mit FPGA-GDP: Bildrate über den Timer messen (ohne Echtzeituhr) und im Spiel
 * jeden VSync verwerfen, der weniger als 3/4 Bilddauer nach dem letzten kommt.
 */
#define VS_GATE_MEASURE 10000u   /* µs: kürzer als jede echte Bilddauer (16,6/20 ms) */
#define VS_PERIOD_MIN   14000u   /* plausible Bilddauer: 71 … 40 Hz */
#define VS_PERIOD_MAX   25000u
#define VS_GLITCH_MAX   2000u    /* so viele Fehlimpulse beim Messen: VSync unbrauchbar */
static uint16_t vs_gate;         /* kürzester gültiger VSync-Abstand in µs, 0 = keine Prüfung */
static uint16_t vs_t;            /* Timerstand beim letzten gültigen VSync */
static uint16_t vs_period;       /* gemessene Bilddauer in µs (Timer), 0 = nicht gemessen */
static uint16_t vs_raw_min = 0xFFFF;  /* kürzester Abstand zweier VSyncs beim Messen */
static uint32_t vs_glitches;     /* verworfene VSyncs (beim Messen und im Spiel) */
static bool vs_rejected;         /* VSync verworfen, Ersatztakt über den Timer */

/*
 * Radieren statt Löschen (originale GDP, GDP_REC): Jede Seite hat ein Protokoll ihrer
 * GDP-Befehle (gdp.h). Vor dem nächsten Bild auf dieser Seite wird es mit dem Radierer
 * abgespielt – das löscht genau das Gezeichnete, bei sichtbarem Bild und ohne die ~24 ms
 * des Löschbefehls. log_end = 0: Protokoll unbrauchbar (übergelaufen), Seite löschen.
 */
#if GDP_REC
#define LOG_SIZE 4096u              /* Emulator 29.11.2026: höchstens ~1,1 KB je Bild */
static uint8_t page_log[2][LOG_SIZE];
static uint8_t *log_end[2];
static uint16_t log_max;            /* längstes Protokoll (Byte) */
static uint32_t log_clears;         /* Bilder mit Löschen statt Radieren */
#endif
static bool rec_on;                 /* Radieren statt Löschen */

/*
 * Fester Bildtakt (originale GDP mit VSync, nur REC-Fassungen; Plan vom 30.11.2026):
 * Ein Bild steht genau N VSyncs, je Bild laufen N Logiktakte (main.c über
 * gfx_frame_vsyncs). Vorher brauchte ein Bild auf dem 68000 zwei VSyncs, rechnete aber
 * nur einen Takt – das Spiel lief in halber Geschwindigkeit. Gezählt wird in gdp_wait
 * (gdp.h), keine Uhr nötig. Kommt ein Bild zu spät (N-ter VSync schon vorbei), steht
 * es N+1 VSyncs, und das nächste Bild rechnet N+1 Takte (Aufholen, gfx_frame_steps):
 * Das Tempo stimmt immer, einzelne Bilder stehen etwas länger. N steigt nur, wenn in
 * einem Fenster von FN_WINDOW Bildern FN_LATE zu spät kommen – 68000 mit N = 2:
 * gut 10 % zu spät, die Automatik mit 10 von 100 ging auf N = 3 (16,7 statt 25
 * Bilder/s, 1.12.2026). -N<n> gibt N vor.
 * Ein verpasster VSync (CPU rechnet länger, als das Bit steht) macht das Bild höchstens
 * einen VSync länger und lässt N eher klein – nie zu groß.
 */
#define FN_MAX     4
#define FN_WINDOW  100
#define FN_LATE    50
static bool vs_count;               /* fester Bildtakt über gezählte VSyncs */
static uint8_t frame_n = 1;         /* N: VSyncs je Bild */
static uint8_t frame_steps = 1;     /* VSyncs des letzten Bilds = Takte des nächsten */
static uint8_t frame_n_req;         /* -N: vorgegeben (0 = automatisch) */
#if GDP_REC
static uint8_t fn_frames, fn_late;  /* laufendes Fenster */
static uint32_t fn_late_total;      /* Bilder zu spät */
static uint32_t fn_hist[FN_MAX + 1];  /* Bilder mit 1, 2, … FN_MAX, mehr VSyncs */
#endif
static int8_t rec_mode;             /* -K: -1 aus, -W: 1 erzwingen, 0 automatisch */
static void vs_fast(int16_t x, int16_t y, const gfx_vshape_t *s);

static int16_t fg_shadow = -1;      /* zuletzt geschriebene Vordergrundfarbe */

static void set_fg(uint8_t c)
{
    if (c == fg_shadow)
        return;                     /* jeder GDP-Zugriff kostet ~10 µs */
    fg_shadow = c;
    gdp_wait();                     /* laufende Linie noch in der alten Farbe */
    NKC_IO(PORT_COL_FG) = c;
}

static void set_bg(uint8_t c)
{
    gdp_wait();
    NKC_IO(PORT_COL_BG) = c;
}

/*
 * Erkennung nach CLAUDE.md: zwei Werte schreiben und zurücklesen. Im 16-Farben-Modus
 * liefert die FPGA-GDP nur Bit 3-0. Ohne Farb-GDP (und im Emulator) kommt etwas
 * anderes zurück. ⚠️ Auf originaler Hardware noch zu verifizieren.
 */
bool gfx_detect_color(void)
{
    gdp_wait();
    NKC_IO(PORT_COL_FG) = 0x05;
    bool ok = (NKC_IO(PORT_COL_FG) & 0x0F) == 0x05;
    NKC_IO(PORT_COL_FG) = 0x0A;
    ok = ok && (NKC_IO(PORT_COL_FG) & 0x0F) == 0x0A;
    NKC_IO(PORT_COL_FG) = C_WHITE;   /* Standard: weiß auf schwarz */
    return ok;
}

/*
 * Grundfarben 0–15 der FPGA-GDP (reset_f in gdp_clut_256_24.vhd, je R, G, B). Die CLUT
 * hat keinen Reset: Nur das Laden des Bitstreams setzt sie. Hat ein anderes Programm
 * (z. B. Doom) sie verstellt, bleibt das auch nach dem Reset-Taster – nach den Doom-
 * Timedemos am Tang Nano waren Boden und Krater schwarz auf schwarz (3.12.2026).
 * Deshalb schreibt Mondbuggy die Grundfarben beim Start selbst.
 */
static const uint8_t base_clut[16][3] = {
    { 0x00, 0x00, 0x00 }, { 0xFF, 0xFF, 0xFF }, { 0xFF, 0xFF, 0x00 }, { 0x00, 0xFF, 0x00 },
    { 0xFF, 0x00, 0x00 }, { 0x00, 0x00, 0xFF }, { 0x80, 0x00, 0xFF }, { 0x00, 0xFF, 0xFF },
    { 0x40, 0x40, 0x40 }, { 0x80, 0x80, 0x80 }, { 0x60, 0x60, 0x00 }, { 0x00, 0x60, 0x00 },
    { 0x60, 0x00, 0x00 }, { 0x00, 0x00, 0x60 }, { 0x60, 0x00, 0x60 }, { 0x00, 0x60, 0x60 },
};

/* Nur mit Farb-GDP (0xA0-Test bestanden bzw. -C): Register 15 und die CLUT gibt es
 * auf der originalen GDP nicht. */
static void set_base_colors(void)
{
    gdp_wait();
    /* Register 15: Bit 0 = 0 → 16 Farben, Bit 1 = 0 → Zeichen ohne Kantenglättung.
     * Setzt der Reset zwar zurück, ein Vorgänger ohne Reset könnte es aber verstellt
     * haben. */
    GDP_REG(15) = 0;
    bool ok = true;
    for (uint8_t i = 0; i < 16; i++) {
        NKC_IO(PORT_CLUT_ADR) = i;          /* Reihenfolge laut VHDL: Index, R, G, B; */
        NKC_IO(PORT_CLUT_R) = base_clut[i][0];
        NKC_IO(PORT_CLUT_G) = base_clut[i][1];  /* ohne G: 9-Bit-Kompatibilitätsmodus */
        NKC_IO(PORT_CLUT_B) = base_clut[i][2];  /* B übernimmt den Eintrag */
    }
    /* Zurücklesen (gleiche Reihenfolge, B liest und zählt weiter). Ältere Bitstreams
     * (Tang Nano des Nutzers, 04.12.2026) kennen nur die 9-Bit-CLUT: 0xA7 wirkt nicht,
     * die 24-Bit-Werte werden als 9 Bit gelesen (Gelb → dunkelrot, Grün → schwarz), und
     * Lesen liefert nicht die CLUT (dort 0x04). Dann im 9-Bit-Modus neu schreiben. */
    for (uint8_t i = 0; i < 16 && ok; i++) {
        NKC_IO(PORT_CLUT_ADR) = i;
        ok = NKC_IO(PORT_CLUT_R) == base_clut[i][0]
          && NKC_IO(PORT_CLUT_G) == base_clut[i][1]
          && NKC_IO(PORT_CLUT_B) == base_clut[i][2];
    }
    if (ok)
        return;
    for (uint8_t i = 0; i < 16; i++) {
        /* 9 Bit: 0xA5 Bit 0 = R2, 0xA6 = R1 R0 G2 G1 G0 B2 B1 B0 */
        uint8_t r = base_clut[i][0] >> 5, g = base_clut[i][1] >> 5, b = base_clut[i][2] >> 5;
        NKC_IO(PORT_CLUT_ADR) = i;
        NKC_IO(PORT_CLUT_R) = r >> 2;
        NKC_IO(PORT_CLUT_B) = (uint8_t)(((r & 3) << 6) | (g << 3) | b);
    }
    clut_9bit = true;
}

void gfx_init(bool color)
{
    color_mode = color;
    fg_shadow = -1;
    gdp_init();
    if (color_mode) {
        set_base_colors();
        set_bg(C_BLACK);
        set_fg(C_WHITE);
    }
    gfx_trace_step("  VSync suchen (Grenze ueber die Uhr)");
    have_vsync = !ignore_vsync && gdp_probe_vsync();
    gfx_trace_step(have_vsync ? "  VSync gefunden" : "  kein VSync");
    /* Den Timer gibt es nur mit FPGA-GDP; auf originaler Hardware 0xF4–0xF6 nicht
     * anfassen (dort hat die GDP ohnehin VSync) */
    bool fpga = (gp_system() & GDP_FPGA) != 0;
    if (have_vsync && fpga && timer_detect()) {
        if (!measure_rate_timer()) {
            have_vsync = false;     /* VSync unbrauchbar: Ersatztakt wie ohne VSync */
            vs_rejected = true;
            vs_gate = 0;
            pace_timer = true;
            frame_t = timer_read();
            frame_rate = 60;
        }
    } else if (have_vsync) {
        gfx_trace_step("  Bildrate ueber die Uhr messen");
        measure_rate();
        gfx_trace_step("  Bildrate gemessen");
    } else {
        /* Timer nur anfassen, wenn er gebraucht wird: originale GDPs haben VSync, auf
         * originaler Hardware liegt an 0xF4–0xF6 kein Timer */
        pace_timer = timer_detect();
        frame_t = timer_read();
        if (pace_timer)
            frame_rate = 60;        /* FPGA-GDP: 60,3 Hz, siehe TIMER_FRAME */
    }

    /* beide Seiten löschen, Seite 0 zeigen, auf Seite 1 zeichnen */
    gdp_pages(0, 0);
    gdp_clear();
    gdp_pages(1, 0);
    gdp_clear();
    back_page = 1;
#if GDP_REC
    rec_on = rec_mode > 0 || (rec_mode == 0 && gdp_clear_dark());
    log_end[0] = page_log[0];       /* beide Seiten leer */
    log_end[1] = page_log[1];
    vs_count = have_vsync && gdp_clear_dark();
    if (vs_count && frame_n_req)
        frame_n = frame_n_req > FN_MAX ? FN_MAX : frame_n_req;
    frame_steps = frame_n;
    gdp_vs_n = 0;
    gdp_vs_last = GDP_REG(GDP_R_CMD) & GDP_ST_VSYNC;
#endif
}

void gfx_force_vsyncs(uint8_t n)
{
    frame_n_req = n;
}

bool gfx_fixed_rate(void)
{
    return vs_count;
}

uint8_t gfx_frame_vsyncs(void)
{
    return frame_n;
}

uint8_t gfx_frame_steps(void)
{
    return frame_steps;
}

bool gfx_frame_vsyncs_forced(void)
{
    return frame_n_req != 0;
}

uint32_t gfx_frames_late(void)
{
#if GDP_REC
    return fn_late_total;
#else
    return 0;
#endif
}

uint32_t gfx_frames_with(uint8_t n)
{
#if GDP_REC
    return n >= 1 && n <= FN_MAX + 1 ? fn_hist[n - 1] : 0;
#else
    (void)n;
    return 0;
#endif
}

void gfx_erase_mode(int8_t m)
{
    rec_mode = m;
}

bool gfx_erasing(void)
{
    return rec_on;
}

uint16_t gfx_erase_log_max(void)
{
#if GDP_REC
    return log_max;
#else
    return 0;
#endif
}

uint32_t gfx_erase_clears(void)
{
#if GDP_REC
    return log_clears;
#else
    return 0;
#endif
}

#if GDP_REC
/* Protokoll mit dem Radierer abspielen (Einträge siehe gdp.h) */
static void erase_log(const uint8_t *p, const uint8_t *e)
{
    uint8_t c2 = gdp_get_ctrl2();
    gdp_set_ctrl2((uint8_t)(c2 & ~0x03));  /* durchgezogen radieren (gdp.h) */
    gdp_cmd(GDP_C_ERASER);
    while (p < e) {
        uint8_t c = *p++;
        if (c >= 0x20) {                    /* Zeichen */
            gdp_wait();
            GDP_REG(GDP_R_CMD) = c;
        } else if (c >= 0x10) {             /* Vektor */
            gdp_wait();
            GDP_REG(GDP_R_DELTAX) = p[0];
            GDP_REG(GDP_R_DELTAY) = p[1];
            GDP_REG(GDP_R_CMD) = c;
            p += 2;
        } else if (c == GDP_L_MOVE) {
            gdp_wait();
            GDP_REG(GDP_R_XH) = p[0];
            GDP_REG(GDP_R_XL) = p[1];
            GDP_REG(GDP_R_YH) = p[2];
            GDP_REG(GDP_R_YL) = p[3];
            p += 4;
        } else if (c == GDP_L_SHAPE) {
            const gfx_vshape_t *sh = (const gfx_vshape_t *)(uintptr_t)
                (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint16_t)p[2] << 8) | p[3]);
            int16_t x = (int16_t)(((uint16_t)p[4] << 8) | p[5]);
            int16_t y = (int16_t)(((uint16_t)p[6] << 8) | p[7]);
            vs_fast(x, y, sh);
            p += 8;
        } else {                            /* Zeichengröße */
            gdp_wait();
            GDP_REG(GDP_R_CSIZE) = *p++;
        }
    }
    gdp_cmd(GDP_C_PEN);
    gdp_set_ctrl2(c2);
}
#endif

void gfx_shutdown(void)
{
    if (gfx_uses_timer())
        timer_halt();
    gdp_style(GDP_STYLE_SOLID);
    if (color_mode) {
        set_bg(C_BLACK);
        set_fg(C_WHITE);
    }
    /* beide Seiten löschen: welche zuletzt sichtbar war, hängt von der Bildzahl ab */
    gdp_pages(1, 0);
    gdp_clear();
    gdp_pages(0, 0);
    gdp_clear();
}

bool gfx_is_color(void)
{
    return color_mode;
}

bool gfx_has_vsync(void)
{
    return have_vsync;
}

bool gfx_has_timer(void)
{
    return pace_timer;
}

void gfx_ignore_vsync(void)
{
    ignore_vsync = true;
}

bool gfx_clut_9bit(void)
{
    return clut_9bit;
}

bool gfx_uses_timer(void)
{
    return pace_timer || vs_gate != 0;
}

bool gfx_vsync_rejected(void)
{
    return vs_rejected;
}

uint16_t gfx_vsync_period(void)
{
    return vs_period;
}

uint16_t gfx_vsync_raw_min(void)
{
    return vs_raw_min;
}

uint32_t gfx_vsync_glitches(void)
{
    return vs_glitches;
}


uint8_t gfx_frame_rate(void)
{
    return frame_rate;
}

void gfx_force_rate(uint8_t hz)
{
    frame_rate = hz;
}

uint8_t gfx_frame_dt(void)
{
    return frame_rate >= 55 ? 5 : 6;
}

/*
 * Bildrate messen: VSyncs zwischen zwei Sekundenwechseln der Echtzeituhr zählen
 * (dauert bis zu 2 s). GDP64: 50 Hz, Tang-Nano-GDP: 60 Hz (gdp_video.vhd, 800×600).
 * Ohne Uhr bzw. ohne Sekundenwechsel bleibt es bei 50.
 */
static void measure_rate(void)
{
    uint16_t n = 0;
    time_t t0 = _gettime();
    while (_gettime() == t0 && n < 80) {      /* auf den nächsten Sekundenwechsel warten */
        gdp_wait_vsync();
        n++;
    }
    if (n >= 80)
        return;
    t0 = _gettime();
    n = 0;
    while (n < 80) {
        gdp_wait_vsync();
        n++;
        if (_gettime() != t0)
            break;
    }
    if (n >= 40 && n < 80)
        frame_rate = (uint8_t)n;
}

/*
 * Bildrate über den FPGA-Timer: 8 Bilddauern einzeln (der 16-Bit-Zähler läuft nach
 * 65 ms über), VSyncs unter VS_GATE_MEASURE nach dem letzten gültigen zählen als
 * Fehlimpuls. false = keine plausible Bilddauer (VSync nicht nutzen).
 */
static bool measure_rate_timer(void)
{
    uint32_t sum = 0;
    gdp_wait_vsync();
    uint16_t t = timer_read(), last = t;
    for (uint8_t n = 0; n < 8; ) {
        gdp_wait_vsync();
        uint16_t now = timer_read();
        uint16_t d = (uint16_t)(last - now);
        if (d < vs_raw_min)
            vs_raw_min = d;
        last = now;
        uint16_t e = (uint16_t)(t - now);
        if (e < VS_GATE_MEASURE) {
            if (++vs_glitches >= VS_GLITCH_MAX)
                return false;
            continue;
        }
        sum += e;
        t = now;
        n++;
    }
    vs_period = (uint16_t)(sum >> 3);
    if (vs_period < VS_PERIOD_MIN || vs_period > VS_PERIOD_MAX)
        return false;
    frame_rate = (uint8_t)((1000000UL + vs_period / 2) / vs_period);
    vs_gate = (uint16_t)(vs_period - vs_period / 4);
    vs_t = t;
    return true;
}

void gfx_begin_frame(void)
{
    gfx_fast = false;
#if GDP_REC
    if (rec_on) {
        uint8_t *b = page_log[back_page];
        if (log_end[back_page]) {
            erase_log(b, log_end[back_page]);
        } else {
            gdp_clear();
            log_clears++;
        }
        gdp_rp = b;
        gdp_rend = b + LOG_SIZE - GDP_L_ROOM;
        return;
    }
#endif
    gdp_clear();
}

void gfx_end_frame(void)
{
#if GDP_REC
    if (rec_on) {
        uint8_t *b = page_log[back_page], *e = gdp_rp;
        log_end[back_page] = e < gdp_rend ? e : 0;  /* übergelaufen: nächstes Mal löschen */
        if ((uint16_t)(e - b) > log_max)
            log_max = (uint16_t)(e - b);
        gdp_rp = gdp_rend = 0;
    }
#endif
#if GDP_REC
    if (vs_count) {
        /* auf den N-ten VSync seit dem letzten Wechsel warten; ist er schon vorbei
         * (Bild zu spät), auf den nächsten */
        uint16_t c = gdp_vs_n, target = frame_n;
        bool late = c >= target;
        if (late)
            target = (uint16_t)(c + 1);
        while (gdp_vs_n < target)
            (void)gdp_vs_poll();
        gdp_vs_n = 0;
        /* aufholen, aber höchstens einen Takt: Nach einem langen Halt (Bestenliste
         * speichern) nicht Dutzende Takte auf einmal */
        frame_steps = (uint8_t)(target > frame_n ? frame_n + 1 : frame_n);
        fn_hist[target > FN_MAX ? FN_MAX : target - 1]++;
        if (late)
            fn_late_total++;
        if (!frame_n_req && frame_n < FN_MAX) {
            if (late && ++fn_late >= FN_LATE) {
                frame_n++;
                fn_frames = fn_late = 0;
            } else if (++fn_frames >= FN_WINDOW) {
                fn_frames = fn_late = 0;
            }
        }
    } else
#endif
    if (have_vsync) {
        gdp_wait_vsync();
        if (vs_gate) {
            /* zu früher VSync = kein neues Bild: auf den nächsten warten. Dauerte das
             * Bild über 65 ms (Zählerüberlauf), wartet es schlimmstenfalls ein Bild mehr */
            uint16_t now = timer_read();
            while ((uint16_t)(vs_t - now) < vs_gate) {
                vs_glitches++;
                gdp_wait_vsync();
                now = timer_read();
            }
            vs_t = now;
        }
    } else if (pace_timer) {
        /* Ersatztakt ohne VSync: feste Bilddauer TIMER_FRAME, unabhängig von der CPU, in
         * festem Raster (frame_t rückt je Bild genau eine Bilddauer weiter). Mehr als ein
         * Bild im Verzug: neu aufsetzen. Dauert ein Bild über 65 ms (Zählerüberlauf),
         * wird höchstens ein Bild zu lang. */
        uint16_t now;
        do {
            now = timer_read();
        } while ((uint16_t)(frame_t - now) < TIMER_FRAME);
        frame_t -= TIMER_FRAME;
        if ((uint16_t)(frame_t - now) >= TIMER_FRAME)
            frame_t = now;
    } else {
        /* letzter Ausweg (weder VSync noch Timer): Tempo hängt von der CPU ab */
        for (volatile uint16_t i = 0; i < 2000; i++) {}
    }
    uint8_t shown = back_page;
    back_page ^= 1;
    gdp_pages(back_page, shown);
}

void gfx_role(gfx_role_t role)
{
    const role_def_t *r = &roles[role];
    if (color_mode) {
        gfx_hidden = false;
        set_fg(r->color);
        gdp_style(r->style_color);
    } else {
        gfx_hidden = (r->style_mono == HIDE);
        if (!gfx_hidden)
            gdp_style(r->style_mono);
        else
            gfx_fast = false;       /* verborgene Rolle: nie über den schnellen Weg */
    }
}

/* Cohen-Sutherland-Clipping auf 0..511 × 0..255 */
enum { OUT_L = 1, OUT_R = 2, OUT_B = 4, OUT_T = 8 };

static uint8_t outcode(int16_t x, int16_t y)
{
    uint8_t c = 0;
    if (x < 0) c |= OUT_L; else if (x > GDP_WIDTH - 1) c |= OUT_R;
    if (y < 0) c |= OUT_B; else if (y > GDP_HEIGHT - 1) c |= OUT_T;
    return c;
}

/* a * b / c mit muls.w/divs.w (32-Bit-Zwischenergebnis); der Quotient muss in 16 Bit
 * passen – beim Clipping liegt er immer zwischen den Endpunkten. */
static inline int16_t muldiv(int16_t a, int16_t b, int16_t c)
{
    int32_t r = a;
    __asm__("muls.w %1,%0\n\tdivs.w %2,%0" : "+d"(r) : "dmi"(b), "dmi"(c) : "cc");
    return (int16_t)r;
}

void gfx_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    if (gfx_hidden)
        return;
    uint8_t c0 = outcode(x0, y0), c1 = outcode(x1, y1);
    while (c0 | c1) {
        if (c0 & c1)
            return;
        uint8_t c = c0 ? c0 : c1;
        int16_t x, y;
        int16_t dx = x1 - x0, dy = y1 - y0;
        if (c & OUT_T)      { y = GDP_HEIGHT - 1; x = x0 + muldiv(dx, y - y0, dy); }
        else if (c & OUT_B) { y = 0;              x = x0 + muldiv(dx, y - y0, dy); }
        else if (c & OUT_R) { x = GDP_WIDTH - 1;  y = y0 + muldiv(dy, x - x0, dx); }
        else                { x = 0;              y = y0 + muldiv(dy, x - x0, dx); }
        if (c == c0) { x0 = (int16_t)x; y0 = (int16_t)y; c0 = outcode(x0, y0); }
        else         { x1 = (int16_t)x; y1 = (int16_t)y; c1 = outcode(x1, y1); }
    }
    gdp_line(x0, y0, x1, y1);
    gfx_fast = false;
}

void gfx_text(int16_t x, int16_t y, uint8_t size, const char *s)
{
    if (gfx_hidden)
        return;
    gdp_text(x, y, size, s);
    gfx_fast = false;
}

int16_t gfx_px, gfx_py;
bool    gfx_fast;

static bool inside(int16_t x, int16_t y)
{
    return (uint16_t)x < GDP_WIDTH && (uint16_t)y < GDP_HEIGHT;
}

int16_t gfx_text_len(const char *s)
{
    int16_t n = 0;
    for (; *s; s++)
        if (((uint8_t)*s & 0xC0) != 0x80)          /* UTF-8-Folgebytes nicht zählen */
            n++;
    return n;
}

/*
 * Zeichenzelle der GDP (gdp_font_array.vhd, im Emulator ef9366charset.h): 5 Spalten ×
 * 8 Zeilen, Zeile 0 unten (Unterlänge), Grundlinie Zeile 1, Kleinbuchstaben a/o/u bis
 * Zeile 5, Großbuchstaben bis 7; Vorschub 6 Spalten. Punkte: Spalte 1 und 3, bei
 * Kleinbuchstaben in Zeile 7, bei großen in Zeile 8 (über der Zelle). Ein Punkt ist ein
 * Block aus X-Faktor × Y-Faktor Bildpunkten, genau ein vergrößertes Schriftpixel.
 */
void gfx_text_de(int16_t x, int16_t y, uint8_t size, const char *s)
{
    char buf[96];                   /* Positionen in dots[] bis 127 */
    uint8_t dots[16];               /* Zeichenposition | 0x80 bei Großbuchstaben */
    int n = 0, nd = 0;
    for (; *s && n < (int)sizeof(buf) - 1; s++) {
        uint8_t c = (uint8_t)*s;
        if (c == 0xC3 && s[1]) {
            uint8_t c2 = (uint8_t)*++s;
            char base = c2 == 0xA4 ? 'a' : c2 == 0xB6 ? 'o' : c2 == 0xBC ? 'u' :
                        c2 == 0x84 ? 'A' : c2 == 0x96 ? 'O' : c2 == 0x9C ? 'U' : '?';
            if (base != '?' && nd < (int)sizeof(dots))
                dots[nd++] = (uint8_t)(n | (base < 'a' ? 0x80 : 0));
            buf[n++] = base;
        } else if (c < 0x80) {
            buf[n++] = (char)c;
        }
    }
    buf[n] = 0;
    gfx_text(x, y, size, buf);

    int16_t sx = size >> 4 ? size >> 4 : 16, sy = size & 15 ? size & 15 : 16;
    for (int i = 0; i < nd; i++) {
        int16_t cx = x + (int16_t)(dots[i] & 0x7F) * 6 * sx;
        int16_t row = dots[i] & 0x80 ? 8 : 7;
        for (int col = 1; col <= 3; col += 2)
            for (int16_t r = 0; r < sy; r++) {
                int16_t px = cx + col * sx, py = y + row * sy + r;
                gfx_line(px, py, px + sx - 1, py);
            }
    }
}

void gfx_to_slow(int16_t x, int16_t y)
{
    int16_t x0 = gfx_px, y0 = gfx_py;
    gfx_px = x;
    gfx_py = y;
    if (gfx_hidden) {
        gfx_fast = false;
        return;
    }
    gfx_line(x0, y0, x, y);
    /* Liegt der Endpunkt im Bild, endet auch die geclippte Strecke genau dort */
    gfx_fast = inside(x, y);
}

/* ------------------------------------------------------------------------- */
/* Vektorformen (siehe gfx.h)                                                */
/* ------------------------------------------------------------------------- */

void gfx_vs_clear(gfx_vshape_t *s)
{
    s->x0 = s->y0 = 127;
    s->x1 = s->y1 = -128;
    s->cx = s->cy = 0;
    s->len = 0;
}

static void vs_bound(gfx_vshape_t *s, int16_t x, int16_t y)
{
    if (x < s->x0) s->x0 = (int8_t)x;
    if (x > s->x1) s->x1 = (int8_t)x;
    if (y < s->y0) s->y0 = (int8_t)y;
    if (y > s->y1) s->y1 = (int8_t)y;
    s->cx = (int8_t)x;
    s->cy = (int8_t)y;
}

void gfx_vs_move(gfx_vshape_t *s, int16_t x, int16_t y)
{
    if (s->len > sizeof s->d - 3)
        return;
    uint8_t *p = s->d + s->len;
    p[0] = 0;
    p[1] = (uint8_t)(int8_t)x;
    p[2] = (uint8_t)(int8_t)y;
    s->len += 3;
    vs_bound(s, x, y);
}

void gfx_vs_to(gfx_vshape_t *s, int16_t x, int16_t y)
{
    if (s->len > sizeof s->d - 3)
        return;
    int16_t dx = x - s->cx, dy = y - s->cy;
    uint8_t c;
    if (dy == 0)      c = dx < 0 ? 0x16 : 0x10;
    else if (dx == 0) c = dy < 0 ? 0x14 : 0x12;
    else              c = (uint8_t)((dx < 0 ? 0x13 : 0x11) + (dy < 0 ? 4 : 0));
    uint8_t *p = s->d + s->len;
    p[0] = c;
    p[1] = (uint8_t)(dx < 0 ? -dx : dx);
    p[2] = (uint8_t)(dy < 0 ? -dy : dy);
    s->len += 3;
    vs_bound(s, x, y);
}

void gfx_vs_poly(gfx_vshape_t *s, const int8_t *p, int n)
{
    gfx_vs_move(s, p[0], p[1]);
    for (int i = 1; i < n; i++)
        gfx_vs_to(s, p[2 * i], p[2 * i + 1]);
}

/* Vorzeichen der Vektorbefehle 0x10..0x17 (Bit 0–2) */
static const int8_t vs_sx[8] = { 1, 1, 0, -1, 0, 1, -1, -1 };
static const int8_t vs_sy[8] = { 0, 1, 1, 1, -1, -1, 0, -1 };

/* Form ragt über den Rand: Strich für Strich mit Clipping */
/*
 * Form ragt über den Rand. Striche ganz jenseits einer Kante werden hier verworfen, ohne
 * gfx_line (Tang Nano 25.11.2026: zwei abziehende Mutterschiffe am oberen Rand gingen
 * mit je ~40 Strichen durch gfx_line – Objekte bis 8,7 ms, Einblendung 17,8 ms).
 */
static void vs_slow(int16_t x, int16_t y, const gfx_vshape_t *s)
{
    const uint8_t *p = s->d, *e = p + s->len;
    int16_t cx = x, cy = y;
    for (; p < e; p += 3) {
        uint8_t c = p[0];
        if (!c) {
            cx = x + (int8_t)p[1];
            cy = y + (int8_t)p[2];
            gfx_move(cx, cy);
        } else {
            int8_t sx = vs_sx[c & 7], sy = vs_sy[c & 7];
            int16_t px = cx, py = cy;
            cx += sx < 0 ? -(int16_t)p[1] : sx ? p[1] : 0;
            cy += sy < 0 ? -(int16_t)p[2] : sy ? p[2] : 0;
            if ((py >= GDP_HEIGHT && cy >= GDP_HEIGHT) || (px < 0 && cx < 0) ||
                (px >= GDP_WIDTH && cx >= GDP_WIDTH) || (py < 0 && cy < 0)) {
                gfx_px = cx;                /* unsichtbar: nur den Stift nachführen */
                gfx_py = cy;
                gfx_fast = false;
            } else {
                gfx_to(cx, cy);
            }
        }
    }
}

/* Vektorform ganz im Bild ausgeben, ohne Mitschreiben (auch beim Radieren) */
static void vs_fast(int16_t x, int16_t y, const gfx_vshape_t *s)
{
    const uint8_t *p = s->d, *e = p + s->len;
#if CPU == 1
    int16_t cx = x, cy = y;         /* Emulator: Stift bei jedem Vektor setzen */
#endif
    while (p < e) {
        uint8_t c = *p++;
        if (!c) {
            int16_t mx = x + (int8_t)p[0], my = y + (int8_t)p[1];
            p += 2;
            gdp_moveto_nr(mx, my);
#if CPU == 1
            cx = mx;
            cy = my;
#endif
        } else {
            uint8_t a = *p++, b = *p++;
#if CPU == 1
            gdp_vec_nr(cx, cy, a, b, c);
            int8_t sx = vs_sx[c & 7], sy = vs_sy[c & 7];
            cx += sx < 0 ? -(int16_t)a : sx ? a : 0;
            cy += sy < 0 ? -(int16_t)b : sy ? b : 0;
#else
            gdp_vec_nr(0, 0, a, b, c);
#endif
        }
    }
}

void gfx_vs_draw(int16_t x, int16_t y, const gfx_vshape_t *s)
{
    if (gfx_hidden)
        return;
    if ((uint16_t)(x + s->x0) >= GDP_WIDTH || (uint16_t)(x + s->x1) >= GDP_WIDTH ||
        (uint16_t)(y + s->y0) >= GDP_HEIGHT || (uint16_t)(y + s->y1) >= GDP_HEIGHT) {
        if (y + s->y0 >= GDP_HEIGHT || x + s->x1 < 0 || x + s->x0 >= GDP_WIDTH ||
            y + s->y1 < 0) {
            gfx_px = x + s->cx;             /* ganz außerhalb: nichts zu zeichnen */
            gfx_py = y + s->cy;
            gfx_fast = false;
            return;
        }
        vs_slow(x, y, s);
        return;
    }
#if GDP_REC
    uint8_t *r = gdp_rp;                /* ganze Form als ein Protokolleintrag */
    if (r < gdp_rend) {
        uint32_t a = (uint32_t)(uintptr_t)s;
        r[0] = GDP_L_SHAPE;
        r[1] = (uint8_t)(a >> 24);
        r[2] = (uint8_t)(a >> 16);
        r[3] = (uint8_t)(a >> 8);
        r[4] = (uint8_t)a;
        r[5] = (uint8_t)((uint16_t)x >> 8);
        r[6] = (uint8_t)x;
        r[7] = (uint8_t)((uint16_t)y >> 8);
        r[8] = (uint8_t)y;
        gdp_rp = r + 9;
    }
#endif
    vs_fast(x, y, s);
    gfx_px = x + s->cx;
    gfx_py = y + s->cy;
    gfx_fast = true;                /* Stift steht auf dem Endpunkt, im Bild */
}

/* ------------------------------------------------------------------------- */
/* Silhouetten (siehe gfx.h)                                                 */
/* ------------------------------------------------------------------------- */

#define MB_W 96                     /* Rasterfeld: größte Form + 1 Rand je Seite */
#define MB_H 40                     /* (Flaggschiff 85 × 29) */
#define MASK_POOL 6144              /* Strecken aller Silhouetten, je 3 Byte */

static uint8_t  mb[MB_H][MB_W];     /* 0 frei, 1 Umriss, 2 außen */
static uint16_t mb_stack[MB_W * MB_H];
static int8_t   mask_pool[MASK_POOL];
static uint16_t mask_used;

static void mb_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    int16_t dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int16_t dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int16_t err = dx + dy;
    for (;;) {
        mb[y0][x0] = 1;
        if (x0 == x1 && y0 == y1)
            break;
        int16_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

bool gfx_mask_build(gfx_mask_t *m, const gfx_vshape_t *s)
{
    m->n = 0;
    m->s = 0;
    int16_t w = s->x1 - s->x0 + 3, h = s->y1 - s->y0 + 3;
    if (s->len == 0 || w > MB_W || h > MB_H)
        return false;
    /* Feldkoordinaten: Form-x - x0 + 1 (eine freie Spalte/Zeile ringsum) */
    int16_t ox = 1 - s->x0, oy = 1 - s->y0;
    for (int16_t r = 0; r < h; r++)
        for (int16_t c = 0; c < w; c++)
            mb[r][c] = 0;

    /* Umriss rastern: Befehlsliste wie vs_slow durchlaufen */
    const uint8_t *p = s->d, *e = p + s->len;
    int16_t cx = 0, cy = 0;
    for (; p < e; p += 3) {
        uint8_t c = p[0];
        if (!c) {
            cx = (int8_t)p[1];
            cy = (int8_t)p[2];
        } else {
            int16_t px = cx, py = cy;
            int8_t sx = vs_sx[c & 7], sy = vs_sy[c & 7];
            cx += sx < 0 ? -(int16_t)p[1] : sx ? p[1] : 0;
            cy += sy < 0 ? -(int16_t)p[2] : sy ? p[2] : 0;
            mb_line(px + ox, py + oy, cx + ox, cy + oy);
        }
    }

    /* Außenraum vom Rand her füllen (4er-Nachbarschaft: diagonale Umrisse sind dicht) */
    uint16_t sp = 0;
    for (int16_t c = 0; c < w; c++) {
        mb[0][c] = mb[h - 1][c] = 2;
        mb_stack[sp++] = (uint16_t)c;
        mb_stack[sp++] = (uint16_t)((h - 1) * MB_W + c);
    }
    for (int16_t r = 1; r < h - 1; r++) {
        mb[r][0] = mb[r][w - 1] = 2;
        mb_stack[sp++] = (uint16_t)(r * MB_W);
        mb_stack[sp++] = (uint16_t)(r * MB_W + w - 1);
    }
    while (sp) {
        uint16_t i = mb_stack[--sp];
        int16_t r = (int16_t)(i / MB_W), c = (int16_t)(i % MB_W);
        static const int8_t nr[4] = { -1, 1, 0, 0 }, nc[4] = { 0, 0, -1, 1 };
        for (int k = 0; k < 4; k++) {
            int16_t r2 = r + nr[k], c2 = c + nc[k];
            if (r2 < 0 || r2 >= h || c2 < 0 || c2 >= w || mb[r2][c2])
                continue;
            mb[r2][c2] = 2;
            mb_stack[sp++] = (uint16_t)(r2 * MB_W + c2);
        }
    }

    /* Strecken: zusammenhängende Läufe von „nicht außen“ je Zeile */
    int8_t *out = mask_pool + mask_used;
    uint16_t n = 0;
    m->x0 = m->y0 = 127;
    m->x1 = m->y1 = -128;
    for (int16_t r = 1; r < h - 1; r++) {
        int16_t c = 1;
        while (c < w - 1) {
            if (mb[r][c] == 2) {
                c++;
                continue;
            }
            int16_t a = c;
            while (c < w - 1 && mb[r][c] != 2)
                c++;
            if (mask_used + 3 * (n + 1) > MASK_POOL)
                return false;
            int8_t y = (int8_t)(r - oy), xa = (int8_t)(a - ox), xb = (int8_t)(c - 1 - ox);
            out[3 * n] = y;
            out[3 * n + 1] = xa;
            out[3 * n + 2] = xb;
            n++;
            if (xa < m->x0) m->x0 = xa;
            if (xb > m->x1) m->x1 = xb;
            if (y < m->y0) m->y0 = y;
            if (y > m->y1) m->y1 = y;
        }
    }
    m->n = n;
    m->s = out;
    mask_used += 3 * n;
    return true;
}

void gfx_mask_erase(int16_t x, int16_t y, const gfx_mask_t *m)
{
    if (gfx_hidden || !m->n)
        return;
    if (y + m->y0 >= GDP_HEIGHT || y + m->y1 < 0 || x + m->x0 >= GDP_WIDTH || x + m->x1 < 0)
        return;
    bool in = (uint16_t)(x + m->x0) < GDP_WIDTH && (uint16_t)(x + m->x1) < GDP_WIDTH &&
              (uint16_t)(y + m->y0) < GDP_HEIGHT && (uint16_t)(y + m->y1) < GDP_HEIGHT;
    uint8_t style = gdp_get_style();
    gdp_style(GDP_STYLE_SOLID);             /* gestrichelt bliebe die Hälfte stehen */
    gdp_cmd(GDP_C_ERASER);
    const int8_t *p = m->s, *e = p + 3 * m->n;
    for (; p < e; p += 3) {
        int16_t sy = y + p[0], xa = x + p[1], xb = x + p[2];
        if (!in) {                          /* am Rand: Strecke abschneiden */
            if ((uint16_t)sy >= GDP_HEIGHT)
                continue;
            if (xa < 0)
                xa = 0;
            if (xb >= GDP_WIDTH)
                xb = GDP_WIDTH - 1;
            if (xa > xb)
                continue;
        }
        gdp_moveto_nr(xa, sy);             /* Radierstriche nicht ins Protokoll */
        gdp_vec_nr(xa, sy, (uint8_t)(xb - xa), 0, 0x10);
    }
    gdp_cmd(GDP_C_PEN);
    gdp_style(style);
    gfx_fast = false;
}
