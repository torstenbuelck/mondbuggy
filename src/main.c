// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * main.c – Mondbuggy (Arbeitstitel): Optionen, Moduswahl, Hauptschleife.
 *
 * Aufruf unter JADOS:  BUGGY [-C | -M] [-S] [-J | -JN | -JA] [-I] [-A[n]] [-F<n>]
 *                      [-T] [-P] [-B] [-H<n>]
 * Ablauf: Titelbild (10 s) -> schwarz mit „LOS GEHT'S“ -> Vorführung mit Autopilot (bis
 *   zum ersten Absturz, höchstens 40 s) -> Bestenliste (8 s) -> Seite mit Spielangaben
 *   (5 s) -> Titelbild … Feuer oder Sprung startet ein Spiel (ebenfalls über „LOS
 *   GEHT'S“). Nach SPIEL VORBEI startet Feuer/Sprung ein neues, sonst nach 10 s zurück
 *   zum Titelbild. Reichen die Punkte für die Bestenliste, folgt nach 2 s die Eingabe
 *   des Namens (bis 8 Zeichen), dann die Bestenliste. Sie steht in BUGGY.HS auf dem
 *   Laufwerk des Programms (hiscore.h).
 *   -C      Farbmodus erzwingen
 *   -M      SW-Modus erzwingen (ohne Hardwaretest an 0xA0)
 *   -S      ohne Musik starten (M schaltet sie ein)
 *   -J      Joystick an IOE-Port A, Belegung der echten IOE (L R H R F)
 *   -JN     Joystick an IOE-Port A, Belegung wie NKC-Buch/Emulator (R L H R F)
 *   -JA     Joystick an IOE-Port A, Atari-Belegung (H R L R F)
 *   -I      Entwickler-Info oben rechts einblenden (Farbe/SW, CPU, Bildrate, Eingabe);
 *           ohne -I ist sie aus. -D (früher: ohne Info) wird noch angenommen, wirkt nicht.
 *   -A[n]   Autopilot (springt über Krater, schießt auf Felsen), mit n nur für die
 *           ersten n Logiktakte – für Tests und Vorführungen
 *   -F<n>   nach n Logiktakten (1/50 s) beenden (für automatische Tests)
 *   -T      mit Titelbild beginnen, auch zusammen mit -A/-F (die sonst das Spiel
 *           direkt starten) – Test von Titelbild und Vorführung
 *   -P      Zeitmessung je Bildabschnitt mit dem FPGA-Timer (nur Tang Nano),
 *           Ausgabe am Ende auf der Konsole
 *   -B      Messlauf: Kosten von Linien, Zeichen, Löschen (nur Tang Nano), dann Ende
 *   -H<n>   Bildrate n (50/60) vorgeben statt messen – Test des 60-Hz-Wegs im Emulator
 *   -R      Gegner verdecken die Berge (Radierer) erzwingen, auch ohne Eichung
 *   -O      Gegner durchsichtig (Radierer aus), auch auf schnellen Maschinen
 *   -V      VSync nicht nutzen: Ersatztakt testen (Tang Nano: FPGA-Timer, 50 Bilder/s;
 *           ohne Timer eine Warteschleife, deren Tempo von der CPU abhängt)
 *   -L<n>   Spiel in Abschnitt n beginnen (am Schild mit der Nummer n; 2 Kreisel, 3 Jäger,
 *           4 Mutterschiff) – zum Ausprobieren der Gegner späterer Abschnitte; solche
 *           Spiele kommen nicht in die Bestenliste
 *   -U      unverwundbar: Krater, Felsen, Bomben, Raketen und feindlicher Buggy bleiben
 *           folgenlos (Test, z. B. die Runden von Abschnitt 1 an); nicht in die Bestenliste
 *   Zahlen dürfen auch getrennt folgen (-F 1500). Groß-/Kleinschreibung egal.
 * Steuerung (Tastatur):  Cursor rechts/D schneller, Cursor links/A langsamer,
 *   Cursor hoch/W/Leertaste Sprung, Return/F Feuer, P Pause, M Musik, ESC Ende.
 * Joystick: rechts/links Tempo, hoch Sprung, Feuerknopf Feuer.
 * Ohne -C/-M wird die Farb-GDP gesucht und das Ergebnis als Vorschlag abgefragt.
 */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include "nkc/nkc.h"     /* Grundprogramm-Traps: gp_ci, gp_clearscreen */

#include "gfx.h"
#include "shapes.h"
#include "gdp.h"
#include "sound.h"
#include "input.h"
#include "game.h"
#include "nkc_io.h"
#include "prof.h"
#include "hiscore.h"
#include "timer.h"

typedef struct {
    int  mode;          /* -1 = fragen, 0 = SW, 1 = Farbe */
    bool silent;        /* ohne Musik starten */
    joy_layout_t joy;   /* Joystick an der IOE */
    bool autopilot;
    long autopilot_frames;  /* 0 = immer */
    bool dev_info;      /* -I: Entwickler-Info einblenden */
    long max_frames;    /* 0 = unbegrenzt */
    bool profile;       /* -P */
    bool bench;         /* -B */
    long force_hz;      /* -H<n>: Bildrate vorgeben statt messen (0 = messen) */
    bool no_vsync;      /* -V: Ersatztakt statt VSync */
    int  opaque;        /* Radierer: 1 erzwingen (-R), -1 aus (-O), 0 nach Eichung */
    int  erase;         /* Seite radieren statt löschen: 1 (-W), -1 (-K), 0 automatisch */
    bool title;         /* -T */
    long start_sec;     /* -L<n>: in Abschnitt n beginnen (0/1 = vorn, 2 = Kreisel, …) */
    bool invulnerable;  /* -U */
    int  vsyncs;        /* -N<n>: fester Bildtakt mit n VSyncs je Bild (0 = automatisch,
                           -1 = nicht angegeben: VSYNCS_DEFAULT) */
    bool trace;         /* -X: Startschritte melden (Fehlersuche) */
} options_t;

/*
 * Fester Bildtakt ohne -N: Auf dem 68008 (originale GDP) ging die Automatik auf N = 4
 * (11 Bilder/s); N = 3 fühlte sich beim Spielen am besten an, auch mit gelegentlich
 * zu späten Bildern (Nutzer, 6.12.2026). -N0 schaltet die Automatik wieder ein.
 */
#if CPU == 1
#define VSYNCS_DEFAULT 3
#else
#define VSYNCS_DEFAULT 0
#endif

/* Zahl direkt hinter der Option (-F1500) oder als nächstes Argument (-F 1500) */
static long num_arg(const char *a, int argc, char **argv, int *i)
{
    if (a[2])
        return atol(a + 2);
    if (*i + 1 < argc && argv[*i + 1] && isdigit((unsigned char)argv[*i + 1][0]))
        return atol(argv[++*i]);
    return 0;
}

/*
 * JADOS liefert über crt0 höchstens 4 Parameter (argv[1..4]); argv[0] ist die ganze
 * Befehlszeile (Trap 25). Deshalb argv[0] selbst in Wörter zerlegen, sonst ginge z. B.
 * bei „BUGGY -C -A -P -F 1500“ die 1500 verloren.
 */
#define MAX_WORDS 16
static char  line_buf[128];
static char *words[MAX_WORDS];

static int split_cmdline(int argc, char **argv, char ***out)
{
    if (argc < 1 || !argv[0]) {
        *out = argv;
        return argc;
    }
    strncpy(line_buf, argv[0], sizeof(line_buf) - 1);
    int n = 0;
    char *p = line_buf;
    while (*p && n < MAX_WORDS) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        words[n++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
        if (*p)
            *p++ = 0;
    }
    *out = words;
    return n;
}

static options_t parse_args(int argc, char **argv)
{
    argc = split_cmdline(argc, argv, &argv);
    options_t o = { .mode = -1, .vsyncs = -1 };   /* übrige Felder 0 bzw. false */
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!a || a[0] != '-')
            continue;
        switch (toupper((unsigned char)a[1])) {
        case 'C': o.mode = 1; break;
        case 'M': o.mode = 0; break;
        case 'S': o.silent = true; break;
        case 'J':
            switch (toupper((unsigned char)a[2])) {
            case 'A': o.joy = JOY_ATARI; break;
            case 'N': o.joy = JOY_BOOK;  break;
            default:  o.joy = JOY_IOE;   break;
            }
            break;
        case 'F': o.max_frames = num_arg(a, argc, argv, &i); break;
        case 'P': o.profile = true; break;
        case 'B': o.bench = true; break;
        case 'H': o.force_hz = num_arg(a, argc, argv, &i); break;
        case 'A': o.autopilot = true; o.autopilot_frames = num_arg(a, argc, argv, &i); break;
        case 'I': o.dev_info = true; break;
        case 'D': break;                    /* früher: ohne Entwickler-Info (jetzt Standard) */
        case 'T': o.title = true; break;
        case 'L': o.start_sec = num_arg(a, argc, argv, &i); break;
        case 'U': o.invulnerable = true; break;
        case 'V': o.no_vsync = true; break;
        case 'R': o.opaque = 1; break;
        case 'O': o.opaque = -1; break;
        case 'W': o.erase = 1; break;
        case 'K': o.erase = -1; break;
        case 'N': o.vsyncs = num_arg(a, argc, argv, &i); break;
        case 'X': o.trace = true; break;
        default: break;
        }
    }
    return o;
}

/* ------------------------------------------------------------------------- */
/* Ablauf: Titelbild, Vorführung, Spiel                                      */
/* ------------------------------------------------------------------------- */

/* S_INTRO: schwarz mit „LOS GEHT'S“ vor Vorführung oder Spiel, S_CREDITS: Seite mit
 * Spielangaben (später auch Grüße) nach der Vorführung – beide auf schwarzem Grund, sie
 * verdecken den Schnitt zwischen den Berglandschaften. S_ENTRY: Namen für die
 * Bestenliste eingeben, S_HISCORE: Bestenliste zeigen (ebenfalls schwarz). */
typedef enum { S_TITLE, S_INTRO, S_DEMO, S_CREDITS, S_PLAY, S_ENTRY, S_HISCORE } state_t;
/* für -P: Zeitmessung je Zustand (Reihenfolge wie state_t) */
static const char *const state_names[] = {
    "Titel", "LOS GEHT'S", "Demo", "Spielangaben", "Spiel", "Namenseingabe", "Bestenliste",
    /* Spiel aufgeteilt (-P): hinter "Spiel" die Lage laut game_prof_tag() */
    "Spiel: Untertassen", "Spiel: Kreisel", "Spiel: Jaeger", "Spiel: Mutterschiff",
    "Spiel: Feind-Buggy", "Spiel: Einblendung",
};

#define TITLE_TICKS 500         /* Titelbild 10 s, dann Vorführung */
#define DEMO_TICKS 2000         /* Vorführung höchstens 40 s */
#define OVER_TICKS  500         /* SPIEL VORBEI: nach 10 s zurück zum Titelbild */
#define LOCK_TICKS   25         /* so lange nach einem Wechsel nicht starten (Knopf noch gedrückt) */
#define INTRO_TICKS  75         /* „LOS GEHT'S“ 1,5 s */
#define CREDITS_TICKS 250       /* Seite mit Spielangaben 5 s */
#define ENTRY_DELAY  100        /* SPIEL VORBEI 2 s, dann Eingabe des Namens */
#define ENTRY_IDLE  1500        /* 30 s ohne Eingabe: Namen so übernehmen */
#define HISCORE_TICKS 400       /* Bestenliste 8 s */

static state_t  state;
static long     state_t0;
static uint8_t  start_sec;      /* -L: Spiele beginnen in diesem Abschnitt (Test, > 1) */
static bool     invul;          /* -U: echte Spiele unverwundbar (Vorführung nicht) */       /* Takt beim Eintritt */
static long     over_t0 = -1;   /* Takt bei SPIEL VORBEI */
static uint16_t demo_no;        /* jede Vorführung eine andere Strecke */
static state_t  intro_next;     /* nach S_INTRO: S_DEMO oder S_PLAY */
static uint32_t best;           /* beste Punktzahl (Bestenliste und Sitzung) */

/* Bestenliste und Eingabe des Namens */
static state_t  hs_next;        /* nach S_HISCORE: S_CREDITS (Vorführung) oder S_TITLE */
static int      hs_mark = -1;   /* hervorgehobener Platz in S_HISCORE, -1 = keiner */
static int      entry_rank;     /* Platz des neuen Eintrags */
static uint8_t  entry_pos;      /* Zeichen, das gerade bearbeitet wird (0..HS_NAME-1) */
static bool     entry_typed;    /* schon getippt: der Vorschlag ist ersetzt */
static bool     entry_confirm;  /* Joystick: Feuer am Ende, noch einmal Feuer = fertig */
static bool     entry_edited;   /* Vorschlag schon bearbeitet (Joystick oder Cursor) */
static bool     entry_joy;      /* letzte Eingabe kam vom Joystick */
static long     entry_idle;     /* Takt der letzten Eingabe */
static char     entry_name[HS_NAME + 1];
static char     last_name[HS_NAME + 1];   /* Vorschlag: zuletzt eingegeben */
/* Zeichenvorrat für den Joystick: das Leerzeichen liegt direkt unter „A“ */
static const char entry_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

/* Endmeldung: Statistik des letzten echten Spiels (Titel/Vorführung setzen sie zurück) */
static game_stats_t rep_stats;
static uint32_t     rep_score;
static bool         rep_valid;
static uint8_t      rep_section;

static void snapshot(void)
{
    rep_stats = *game_stats();
    rep_score = game_score();
    rep_section = game_section();
    rep_valid = true;
}

/* Gegner im Titelbild: Bildzähler, Drehstufe des Kreisels, Flugzeit des Jägers */
static int16_t title_f;
static uint8_t title_spin, title_spin_sub;
static int16_t title_hunter;    /* 1/300 s seit Einflug, negativ = wartet */

#define HUNTER_WAIT   300       /* erster Einflug nach 1 s */
#define HUNTER_PERIOD 1800      /* dann alle 6 s */
#define HUNTER_Y      122       /* Flughöhe: zwischen Startzeile und „auf NDR-…“ */

static void enter(state_t s, long ticks)
{
    if (state == S_PLAY)
        snapshot();
    if (state == S_ENTRY && s != S_ENTRY)
        input_text_mode(false);
    else if (s == S_ENTRY && state != S_ENTRY)
        input_text_mode(true);
    state = s;
    state_t0 = ticks;
    over_t0 = -1;
    if (s == S_TITLE) {
        game_start(GAME_SEED, true);
        title_f = 0;
        title_hunter = -HUNTER_WAIT;
    }
    else if (s == S_DEMO) {
        game_start((uint16_t)(0x2000u + 7919u * demo_no++), false);
        game_set_invulnerable(false);
    } else if (s == S_PLAY) {
        game_init();
        game_set_invulnerable(invul);
        if (start_sec > 1)
            game_skip_to(start_sec);                    /* am Schild n */
    }
}

static void enter_intro(state_t next, long ticks)
{
    enter(S_INTRO, ticks);
    intro_next = next;
}

static void enter_hiscore(state_t next, int mark, long ticks)
{
    enter(S_HISCORE, ticks);
    hs_next = next;
    hs_mark = mark;
}

/* Punkte reichen für die Bestenliste: Eintrag mit dem Vorschlag anlegen, Namen abfragen */
static void entry_start(long ticks)
{
    memset(entry_name, ' ', HS_NAME);
    entry_name[HS_NAME] = 0;
    memcpy(entry_name, last_name, strlen(last_name));
    entry_rank = hs_add(game_score(), game_section(), entry_name);
    entry_pos = 0;
    entry_typed = false;
    entry_confirm = false;
    entry_edited = false;
    entry_joy = false;
    entry_idle = ticks;
    enter(S_ENTRY, ticks);
}

static void entry_finish(long ticks)
{
    int n = HS_NAME;                    /* Leerzeichen am Ende abschneiden */
    while (n > 0 && entry_name[n - 1] == ' ')
        n--;
    if (!n)
        entry_name[n++] = '-';          /* leerer Name */
    memset(entry_name + n, ' ', HS_NAME - n);
    hs_set_name(entry_rank, entry_name);
    memcpy(last_name, entry_name, n);
    last_name[n] = 0;
    snd_hush();         /* Schreiben dauert: sonst hängt der letzte Ton */
    hs_save();          /* schlägt es fehl, bleibt die Liste nur im Speicher */
    enter_hiscore(S_TITLE, entry_rank, ticks);
}

/* Zeichen an der Eingabeposition um d im Zeichenvorrat weiterdrehen */
static void entry_turn(int d)
{
    const int n = (int)sizeof(entry_chars) - 1;
    const char *p = strchr(entry_chars, entry_name[entry_pos]);
    int i = p ? (int)(p - entry_chars) : 0;
    entry_name[entry_pos] = entry_chars[(i + d + n) % n];
}

/* Eingaben eines Takts verarbeiten; true = fertig */
static bool entry_input(long st, long ticks)
{
    bool done = false;
    int k;
    while ((k = input_text_key()) != 0) {
        if (st < LOCK_TICKS)
            continue;           /* Tasten vom Spielende (Feuer, Sprung) verwerfen */
        entry_idle = ticks;
        bool joy = k >= NAV_UP && (k & NAV_FROM_JOY);
        k &= ~(joy ? NAV_FROM_JOY : 0);
        if (k != NAV_NEXT)
            entry_confirm = false;      /* jede andere Eingabe: weiter bearbeiten */
        if (k >= NAV_UP) {
            entry_edited = true;
            entry_joy = joy;
        }
        switch (k) {
        case NAV_UP:    entry_turn(1); break;
        case NAV_DOWN:  entry_turn(-1); break;
        case NAV_LEFT:  if (entry_pos > 0) entry_pos--; break;
        case NAV_RIGHT: if (entry_pos < HS_NAME - 1) entry_pos++; break;
        case NAV_NEXT:
            /* Feuer: zur nächsten Stelle. Auf einer Leerstelle (oder auf der letzten
             * Stelle) wird nur der Rest gelöscht und nachgefragt; erst das zweite Feuer
             * beendet die Eingabe. Bei leerem Namen tut Feuer auf einer Leerstelle nichts. */
            if (entry_confirm) {
                done = true;
            } else if (entry_name[entry_pos] == ' ') {
                if (strspn(entry_name, " ") < HS_NAME) {
                    memset(entry_name + entry_pos, ' ', HS_NAME - entry_pos);
                    entry_confirm = true;
                }
            } else if (entry_pos < HS_NAME - 1) {
                entry_pos++;
            } else {
                entry_confirm = true;
            }
            break;
        case NAV_BACK:                  /* Rückschritt: Zeichen davor löschen */
            if (entry_pos > 0 && (entry_pos < HS_NAME - 1 || entry_name[entry_pos] == ' '))
                entry_pos--;
            entry_name[entry_pos] = ' ';
            break;
        case NAV_DONE:                  /* Return: fertig, aber nicht mit leerem Namen */
            if (strspn(entry_name, " ") < HS_NAME)
                done = true;
            break;
        default:                        /* getipptes Zeichen */
            if (!entry_typed && !entry_edited) {
                memset(entry_name, ' ', HS_NAME);   /* Tippen ersetzt den Vorschlag ganz */
                entry_pos = 0;
            } else if (entry_joy) {
                /* vom Joystick zur Tastatur: hinter dem schon Erfassten weiter */
                int n = HS_NAME;
                while (n > 0 && entry_name[n - 1] == ' ')
                    n--;
                entry_pos = (uint8_t)(n < HS_NAME ? n : HS_NAME - 1);
            }
            entry_typed = true;
            entry_joy = false;
            entry_name[entry_pos] = (char)k;
            if (entry_pos < HS_NAME - 1)
                entry_pos++;
            break;
        }
        hs_set_name(entry_rank, entry_name);
    }
    return done || ticks - entry_idle >= ENTRY_IDLE;
}

#define HELP_LINE "Cursor/WASD: Tempo+Sprung  Ret/F Feuer  P Pause  M Musik  ESC"

/* Text waagerecht mittig: ein Zeichen ist 6 Punkte je X-Faktor breit */
static void text_center(int16_t y, uint8_t size, const char *s)
{
    int16_t w = (int16_t)(strlen(s) * 6 * (size >> 4));
    gfx_text((int16_t)((GDP_WIDTH - w) / 2), y, size, s);
}

/* dasselbe mit echten Umlauten (UTF-8) */
static void text_center_de(int16_t y, uint8_t size, const char *s)
{
    int16_t w = (int16_t)(gfx_text_len(s) * 6 * (size >> 4));
    gfx_text_de((int16_t)((GDP_WIDTH - w) / 2), y, size, s);
}

/* Seite mit Spielangaben nach der Vorführung (Grüße folgen später) */
static void draw_credits(void)
{
    gfx_role(ROLE_TITLE);
    text_center(156, 0x43, "Mondbuggy");
    gfx_role(ROLE_HUD);
    text_center_de(112, 0x22, "(C) 2026 Torsten Bülck und Claude");
    text_center(84, 0x22, "tuti im nkcforum.de");
}

/* schwarze Seite nach einem Absturz, bevor es am letzten Checkpoint weitergeht */
static void draw_restart(void)
{
    /* Nummer wie auf dem Schild, an dem es weitergeht (und wie bei -L) */
    static char sec[] = "ABSCHNITT 000";
    static char left[] = "Noch 0 Leben";
    uint8_t n = game_section();
    char *p = sec + 10;
    if (n >= 100)
        *p++ = (char)('0' + n / 100);
    if (n >= 10)
        *p++ = (char)('0' + n / 10 % 10);
    *p++ = (char)('0' + n % 10);
    *p = 0;
    left[5] = (char)('0' + (game_lives() > 9 ? 9 : game_lives()));
    gfx_role(ROLE_TITLE);
    text_center(136, 0x22, sec);
    gfx_role(ROLE_HUD);
    text_center(112, 0x11, game_lives() == 1 ? "Letztes Leben" : left);
}

/*
 * Eichung (seit 27.11.2026): Reicht die Rechenzeit, damit Gegner die Berge verdecken
 * (Radierer, shapes_set_opaque)? Auf dem 68000 @ 10 MHz nicht (Commit 87275ef, 2025
 * verworfen: bis 110 Bilder über dem Budget), auf Andis schnelleren Tang-Nano-Fassungen
 * (68000 FAST, 68020, mit Cache) vermutlich schon. Gemessen wird echte Arbeit statt den
 * CPU-Typ zu prüfen: eine Einheit = Flaggschiff, Mutterschiff, Jäger, Untertasse auf
 * die unsichtbare Seite, so oft wie in 100 ms passen (FPGA-Timer). Den Timer gibt es
 * nur mit FPGA-GDP (gp_system: GDP_FPGA); sonst bleibt der Radierer aus (-R erzwingt).
 * VSync taugt nicht als Uhr: Das Bit ist je Bild nur ~0,1 ms gesetzt und würde
 * zwischen zwei Formen verpasst.
 */
#define PERF_REF    50      /* Einheiten je 100 ms auf dem 68000 @ 10 MHz (Tang Nano,
                             * gemessen 27.11.2026; geschätzt waren 70) */
#define PERF_OPAQUE 150     /* Radierer ab 150 % davon */
/*
 * Oder: Die GDP löscht eine Seite so schnell, dass die CPU kaum auf sie wartet. Andis
 * ältere GDP-FPGA-Karte (SRAM) an einem 68000 @ 10 MHz (Forum #56, 30.11.2026, mit -R):
 * Löschen-Warten 0,5 statt ~2,7 ms je Bild wie am Tang Nano (SDRAM, Löschen 4,2 ms),
 * mit Radierer 0 Bilder über dem Budget. Das gesparte Warten deckt den Radierer
 * (~1 ms im Mittel, ~1,5 ms Spitze). Grenze zwischen geschätzt ~2,2 und 4,2 ms.
 */
#define PERF_FAST_CLS 90    /* ab 90 % Leistung … */
#define CLS_FAST_US   3200  /* … und Löschdauer bis 3,2 ms */
#define CLS_PROBES    4     /* Löschen so oft messen (Mittelwert) */

static uint16_t perf_units;         /* gemessen, 0 = nicht gemessen */
static uint16_t perf_pct;           /* in % von PERF_REF */
static uint16_t cls_us;             /* Dauer „Seite löschen“ in µs, 0 = nicht gemessen */

static void speed_probe(void)
{
    if (!(gp_system() & GDP_FPGA))
        return;
    bool was_running = timer_running();     /* Ersatztakt (ohne VSync) nutzt ihn schon */
    if (!timer_detect())
        return;
    shapes_build();                         /* nicht mitmessen */
    gfx_role(ROLE_ENEMY);
    gdp_wait();                             /* Löschen der Seite aus gfx_init abwarten */
    uint32_t el = 0;
    uint16_t n = 0, t = timer_read();
    while (el < 100000UL && n < 10000) {
        draw_mother_big(200, 100, n, false, 0);
        draw_mother(320, 60, n, false, 0);
        draw_hunter(100, 60, n, false, HUNTER_LEFT);
        draw_saucer(60, 160, n);
        gdp_wait();                         /* auch die GDP muss fertig sein */
        uint16_t now = timer_read();
        el += (uint16_t)(t - now);          /* zählt abwärts, eine Einheit < 65 ms */
        t = now;
        n++;
    }
    /* Löschdauer; das erste Löschen räumt zugleich die Probe von der Seite */
    uint32_t cls = 0;
    for (uint8_t i = 0; i < CLS_PROBES; i++) {
        t = timer_read();
        gdp_clear();
        gdp_wait();
        cls += (uint16_t)(t - timer_read());
    }
    if (!was_running)
        timer_halt();                       /* -P startet ihn bei Bedarf neu */
    cls_us = (uint16_t)(cls / CLS_PROBES);
    perf_units = (uint16_t)((uint32_t)n * 100000UL / el);
    perf_pct = (uint16_t)((uint32_t)perf_units * 100UL / PERF_REF);
}

/* Radierer ohne -R/-O: schnelle CPU oder schnell löschende GDP */
static bool opaque_auto(void)
{
    return perf_pct >= PERF_OPAQUE ||
           (perf_pct >= PERF_FAST_CLS && cls_us && cls_us <= CLS_FAST_US);
}

static void draw_title(long st)
{
    static char best_line[] = "BESTE 000000";
    static uint32_t shown = 0xFFFFFFFFUL;
    if (best != shown) {
        shown = best;
        uint32_t b = best;
        for (int k = 11; k >= 6; k--) {
            best_line[k] = (char)('0' + b % 10);
            b /= 10;
        }
    }
    /* Gegner: Untertasse links und Kreisel rechts vom Schriftzug (x 148..364, Zeile
     * 168..192), ein Jäger fliegt von rechts nach links durchs Bild. Mutterschiff und
     * feindlicher Buggy bleiben eine Überraschung fürs Spiel. Bewegung je Bild (mit
     * der Bilddauer), damit der Jäger bei 50 und 60 Hz gleich schnell und ruckelfrei
     * fliegt. */
    title_f++;
    if (++title_spin_sub == 2) {                /* Kreisel: Stufe je 2 Bilder */
        title_spin_sub = 0;
        if (++title_spin == SPINNER_STAGES)
            title_spin = 0;
    }
    gfx_role(ROLE_ENEMY);
    draw_saucer(100, 178, title_f);
    gfx_role(ROLE_SPINNER);
    draw_spinner(414, 180, title_spin);
    title_hunter += gfx_frame_dt() * gfx_frame_steps();
    if (title_hunter >= HUNTER_PERIOD)
        title_hunter -= HUNTER_PERIOD;
    if (title_hunter >= 0) {
        /* 250 Punkte/s = 5/6 Punkt je 1/300 s, als 213/256 (249,6) ohne Division */
        int16_t hx = (int16_t)(GDP_WIDTH - ((title_hunter * 213) >> 8));
        if (hx > -44) {                         /* Flamme rechts, Licht links */
            gfx_role(ROLE_HUNTER);
            draw_hunter(hx, HUNTER_Y, title_f, false, HUNTER_LEFT);
        }
    }
    gfx_role(ROLE_TITLE);
    text_center(168, 0x43, "MONDBUGGY");
    gfx_role(ROLE_HUD);
    text_center(146, 0x11, "auf NDR-Klein-Computer");
    text_center(228, 0x11, best_line);
    if ((st >> 4) & 1)              /* blinkt (0,6 s) */
        text_center(110, 0x11, "Feuer oder Sprung: Start");
    text_center(4, 0x11, HELP_LINE);
}

/* Bestenliste: 10 Zeilen, Platz mark hervorgehoben (Rolle und Pfeile – auch in SW
 * erkennbar), cursor >= 0: Eingabeposition im Namen unterstreichen. Rechts neben den
 * Punkten der erreichte Abschnitt als Schild wie im Boden und in der
 * Fortschrittsanzeige (Kasten 24 × 12, Nummer 0x11; unbekannt: „-“). */
#define HS_ROW_Y0   186
#define HS_ROW_DY    18
#define HS_SIGN_W    24
#define HS_SIGN_H    12
#define HS_SIGN_DX  (HS_LINE_LEN * 12 + 12)                 /* Schild hinter den Punkten */
#define HS_ROW_W    (HS_SIGN_DX + HS_SIGN_W)
#define HS_ROW_X    ((GDP_WIDTH - HS_ROW_W) / 2)

/* Schild mit dem Abschnitt neben der Zeile y (Text 0x22: Ziffern in y+2..y+15) */
static void draw_hs_sign(int16_t y, uint8_t section)
{
    int16_t x = HS_ROW_X + HS_SIGN_DX, b = (int16_t)(y + 3);
    gfx_move(x, b);
    gfx_to(x + HS_SIGN_W, b);
    gfx_to(x + HS_SIGN_W, b + HS_SIGN_H);
    gfx_to(x, b + HS_SIGN_H);
    gfx_to(x, b);
    char t[4];
    int n = 0;
    if (!section)
        t[n++] = '-';
    if (section >= 100)
        t[n++] = (char)('0' + section / 100);
    if (section >= 10)
        t[n++] = (char)('0' + section / 10 % 10);
    if (section)
        t[n++] = (char)('0' + section % 10);
    t[n] = 0;
    gfx_text((int16_t)(x + HS_SIGN_W / 2 - n * 3), (int16_t)(b + 2), 0x11, t);
}

static void draw_list(const char *title, int mark, int cursor, long st)
{
    gfx_role(ROLE_TITLE);
    text_center(206, 0x33, title);
    for (int i = 0; i < HS_COUNT; i++) {
        int16_t y = (int16_t)(HS_ROW_Y0 - i * HS_ROW_DY);
        gfx_role(i == mark ? ROLE_TITLE : ROLE_HUD);
        gfx_text(HS_ROW_X, y, 0x22, hs_line(i));
        if (i < hs_count())
            draw_hs_sign(y, hs_get(i)->section);
        if (i == mark) {
            gfx_text(HS_ROW_X - 30, y, 0x22, ">");
            gfx_text(HS_ROW_X + HS_ROW_W + 18, y, 0x22, "<");
            if (cursor >= 0 && ((st >> 3) & 1)) {      /* blinkt (0,3 s) */
                int16_t x = (int16_t)(HS_ROW_X + (HS_LINE_NAME + cursor) * 12);
                /* in der Unterlängenzeile (Zeichenzeile 0 = y, y+1): darunter folgt
                 * mit 2 Punkten Abstand schon die nächste Zeile der Liste */
                gfx_move(x, y);
                gfx_to((int16_t)(x + 9), y);
                gfx_move(x, (int16_t)(y + 1));
                gfx_to((int16_t)(x + 9), (int16_t)(y + 1));
            }
        }
    }
    gfx_role(ROLE_HUD);
    if (hs_ram_only())
        text_center_de(246, 0x11, "Nur für diese Sitzung - BUGGY.HS nicht schreibbar");
}

static void draw_demo(long st)
{
    (void)st;
    gfx_role(ROLE_TITLE);
    text_center(200, 0x22, "DEMO");
    /* Keine Hinweiszeile: Sie kostete ~0,5 ms und ließ die Demo bei Bombeneinschlägen
     * über die Bilddauer kommen (Tang Nano, 24.11.2026). Feuer/Sprung startet trotzdem. */
}

/* Bildlauf und Sprungkurve um dt (1/300 s) weiter – nicht in der Pause, nach Spielende
 * und auf schwarzen Seiten */
static void scroll_step(bool paused, uint8_t dt)
{
    bool black = state == S_INTRO || state == S_CREDITS || state == S_ENTRY ||
                 state == S_HISCORE || (state == S_PLAY && game_blank());
    if (!paused && !game_over() && !black)
        game_frame(dt);
}

static bool ask_mode(bool suggest_color)
{
    iprintf("\r\nGrafik: Farb-GDP %s.\r\n", suggest_color ? "erkannt" : "nicht erkannt");
    iprintf("[F] Farbe   [S] Schwarzweiss   [Return] Vorschlag: %s\r\n",
            suggest_color ? "Farbe" : "Schwarzweiss");
    for (;;) {
        char k = (char)toupper((unsigned char)gp_ci());
        if (k == 'F') return true;
        if (k == 'S') return false;
        if (k == '\r' || k == '\n') return suggest_color;
    }
}

int main(int argc, char **argv)
{
    setbuf(stdout, NULL);
    options_t opt = parse_args(argc, argv);
    start_sec = (uint8_t)(opt.start_sec > 255 ? 255 : opt.start_sec < 2 ? 0 : opt.start_sec);
    invul = opt.invulnerable;
    gp_clearscreen();
    gfx_trace = opt.trace;
    if (opt.trace) {
        iprintf("Startspur (-X), CPU=%d, gp_system %08lx\r\n", CPU,
                (unsigned long)gp_system());
        iprintf("Uhr roh lesen (_GETUHR) ...\r\n");
        volatile ndrtimebuf tb;
        memset((void *)&tb, 0xEE, sizeof(tb));
        gp_getuhr(&tb);
        const volatile uint8_t *b = (const volatile uint8_t *)&tb;
        iprintf("  Uhr roh:");
        for (unsigned k = 0; k < sizeof(tb); k++)
            iprintf(" %02x", b[k]);
        iprintf("\r\n");
        iprintf("_gettime ...\r\n");
        iprintf("  _gettime = %ld\r\n", (long)_gettime());
    }

    /* -P/-B messen mit dem FPGA-Timer (0xF4–0xF6). Ohne FPGA-GDP gibt es ihn nicht, und
     * an diesen Ports darf nichts geschrieben werden (dort kann eine andere Karte liegen) */
    bool no_timer = false;
    if (opt.profile || opt.bench) {
        if ((gp_system() & GDP_FPGA) && timer_detect()) {
            timer_halt();               /* gfx_init/prof_start starten ihn bei Bedarf */
        } else {
            no_timer = true;
            if (opt.bench) {
                iprintf("Messlauf (-B) nicht moeglich: kein FPGA-Timer\r\n");
                return 0;
            }
            opt.profile = false;
        }
    }

    bool color;
    if (opt.mode >= 0)
        color = opt.mode == 1;
    else
    {
        gfx_trace_step("Farberkennung");
        color = ask_mode(gfx_detect_color());
    }

    gfx_trace_step("Bestenliste laden");
    hs_init(argv[0]);           /* Bestenliste laden, bevor die Grafik übernimmt */
    gfx_trace_step("Grafik einrichten");
    best = hs_best();

    if (opt.no_vsync)
        gfx_ignore_vsync();
    gfx_erase_mode((int8_t)opt.erase);
    gfx_force_vsyncs((uint8_t)(opt.vsyncs < 0 ? VSYNCS_DEFAULT
                               : opt.vsyncs > 9 ? 9 : opt.vsyncs));
    gfx_init(color);
    if (opt.force_hz)
        gfx_force_rate((uint8_t)opt.force_hz);
    if (opt.bench) {
        prof_bench();
        gfx_shutdown();
        gp_clearscreen();
        iprintf("Mondbuggy Messlauf, %s, CPU=%d\r\n", color ? "Farbe" : "SW", CPU);
        prof_bench_report();
        return 0;
    }
    /* vor prof_start: die Eichung benutzt den Timer selbst */
    speed_probe();
    shapes_set_opaque(opt.opaque > 0 || (opt.opaque == 0 && opaque_auto()));
    snd_init();
    /* Originale GDP: Musik zunächst aus – mit mehreren Takten je Bild klingt sie
     * unsauber (Nutzer am 68000, 1.12.2026); M schaltet sie ein */
    snd_music(!opt.silent && !gdp_clear_dark());
    input_init(opt.joy, PORT_IOE_A);

    long frame = 0;         /* angezeigte Bilder */
    long ticks = 0;         /* Logiktakte (50 Hz); -F und -A zählen Takte */
    bool quit = false, paused = false;
    const uint8_t dt = gfx_frame_dt();
    uint8_t acc = 0;        /* Zeit seit dem letzten Takt in 1/300 s */
    uint8_t pend = 0;       /* Aktionen bis zum nächsten Takt sammeln (Sprung, Schuss) */
    /* Laufzeitmessung über die Echtzeituhr (Sekunden): Bildrate für die Endmeldung */
    time_t t_start = _gettime();
    if (opt.profile) {
        prof_set_tags(state_names, (int)(sizeof(state_names) / sizeof(state_names[0])));
        prof_start();
    }

    char perf_line[28];
    if (perf_units)
        siprintf(perf_line, "LEISTUNG %u%% L%u.%u%s", perf_pct, cls_us / 1000,
                 (cls_us % 1000) / 100, shapes_opaque() ? " R" : "");
    else
        strcpy(perf_line, shapes_opaque() ? "RADIERER" : "");

    char hz[] = "00HZ/0";
    if (!gfx_fixed_rate())
        hz[4] = 0;
    hz[0] = (char)('0' + gfx_frame_rate() / 10);
    hz[1] = (char)('0' + gfx_frame_rate() % 10);

    /* Tests (-A/-F) starten das Spiel direkt, sonst und mit -T erst das Titelbild */
    state = S_TITLE;
    enter((opt.autopilot || opt.max_frames) && !opt.title ? S_PLAY : S_TITLE, 0);

    while (!quit) {
        input_set_steps(gfx_frame_steps());
        uint8_t act = input_poll();
        /* Löschen der Schreibseite (~4,2 ms in der GDP) läuft, während die CPU rechnet */
        gfx_begin_frame();
        if (act & ACT_QUIT)  quit = true;
        if (act & ACT_MUSIC) snd_music(!snd_music_on());
        if ((act & ACT_PAUSE) && state == S_PLAY && !game_over())
            paused = !paused;
        pend |= act;

        /* Logik im festen 50-Hz-Takt: bei 60 Hz fällt jedes 6. Bild ohne Takt aus.
         * Fester Bildtakt (originale GDP): das letzte Bild stand nv VSyncs (N, nach
         * einem zu späten N+1), also nv Takte. */
        const uint8_t nv = gfx_frame_steps();
        uint8_t keep = 0;       /* gehaltene Tempotasten gelten für alle Takte des Bilds */
        uint8_t steps = 0;      /* Bildlauf-Schritte (je VSync einer) in diesem Bild */
        acc += (uint8_t)(dt * nv);
        while (acc >= GAME_TICK && !quit) {   /* -F: genau n Takte */
            acc -= GAME_TICK;
            uint8_t a = pend | keep;
            keep = a & (ACT_FASTER | ACT_SLOWER);
            pend = 0;
            long st = ticks - state_t0;
            bool start = (a & (ACT_FIRE | ACT_JUMP)) != 0;
            switch (state) {
            case S_TITLE:
                if (start && st >= LOCK_TICKS) {
                    enter_intro(S_PLAY, ticks);
                    break;
                }
                game_update(0);                     /* Kulisse: Buggy fährt */
                if (st >= TITLE_TICKS)
                    enter_intro(S_DEMO, ticks);
                break;
            case S_INTRO:
                if (start && intro_next == S_DEMO)
                    intro_next = S_PLAY;            /* doch selbst spielen */
                if (st >= INTRO_TICKS)
                    enter(intro_next, ticks);
                break;
            case S_DEMO:
                if (start) {
                    enter_intro(S_PLAY, ticks);
                    break;
                }
                prof_mark(P_LOGIC);
                {
                    uint8_t ap = game_autopilot();
                    prof_mark(P_AUTO);
                    game_update(ap);
                }
                if (st >= DEMO_TICKS || game_over() ||
                    (game_stats()->crashes && !game_crashing()))
                    enter_hiscore(S_CREDITS, -1, ticks);
                break;
            case S_HISCORE:
                if (start && st >= LOCK_TICKS)
                    enter_intro(S_PLAY, ticks);
                else if (st >= HISCORE_TICKS)
                    enter(hs_next, ticks);
                break;
            case S_ENTRY:
                if (entry_input(st, ticks))
                    entry_finish(ticks);
                break;
            case S_CREDITS:
                if (start)
                    enter_intro(S_PLAY, ticks);
                else if (st >= CREDITS_TICKS)
                    enter(S_TITLE, ticks);
                break;
            case S_PLAY:
                if (opt.autopilot && (!opt.autopilot_frames || ticks < opt.autopilot_frames))
                {
                    prof_mark(P_LOGIC);
                    uint8_t ap = game_autopilot();
                    /* Tempotaste von Hand ersetzt das Tempo des Autopiloten (Tests:
                     * z. B. mit Gas springen lassen und danach selbst bremsen) */
                    if (a & (ACT_FASTER | ACT_SLOWER))
                        ap &= (uint8_t)~(ACT_FASTER | ACT_SLOWER);
                    a |= ap;
                    prof_mark(P_AUTO);
                }
                if (game_over()) {
                    if (over_t0 < 0) {
                        over_t0 = ticks;
                        if (game_score() > best)
                            best = game_score();
                    }
                    long ot = ticks - over_t0;
                    /* reiner Autopilot (-A ohne Zahl) kommt nicht in die Bestenliste */
                    bool entry = !(opt.autopilot && !opt.autopilot_frames) &&
                                 start_sec == 0 && !opt.invulnerable &&
                                 hs_rank(game_score(), game_section()) >= 0;
                    if (entry) {
                        if (ot >= ENTRY_DELAY || (start && ot >= LOCK_TICKS))
                            entry_start(ticks);
                    } else if (start && ot >= LOCK_TICKS)
                        enter_intro(S_PLAY, ticks);
                    else if (ot >= OVER_TICKS)
                        enter(S_TITLE, ticks);
                } else if (!paused) {
                    game_update(a);
                }
                break;
            }
            snd_frame();
            ticks++;
            /* mehrere Takte je Bild: Bildlauf nach jedem Takt weiter, wie bei einem
             * Takt je Bild – die Logik sieht so dieselbe Lage (Statistik gleich) */
            if (nv > 1 && steps < nv) {
                scroll_step(paused, dt);
                steps++;
            }
            if (opt.max_frames && ticks >= opt.max_frames)
                quit = true;
        }
        /* Was man als Bewegung sieht, rechnet je Bild mit der echten Bilddauer */
        bool black = state == S_INTRO || state == S_CREDITS || state == S_ENTRY ||
                     state == S_HISCORE || (state == S_PLAY && game_blank());
        for (; steps < nv; steps++)
            scroll_step(paused, dt);    /* je VSync ein Schritt (dt * nv liefe über) */
        prof_mark(P_LOGIC);
        prof_mark(P_CLEAR);     /* Rest der Löschzeit */
        if (!black)
            game_draw();
        long st = ticks - state_t0;
        if (state == S_INTRO) {
            gfx_role(ROLE_TITLE);
            text_center(128, 0x22, "LOS GEHT'S");
        } else if (state == S_PLAY && game_blank()) {
            draw_restart();
        } else if (state == S_CREDITS) {
            draw_credits();
        } else if (state == S_ENTRY) {
            draw_list(entry_rank == 0 ? "NEUER REKORD!" : "BESTENLISTE", entry_rank,
                      entry_pos, st);
            gfx_role(ROLE_HUD);
            if (entry_confirm) {
                gfx_role(ROLE_TITLE);
                text_center(14, 0x11, "Nochmal Feuer: fertig   Hoch/Runter/Links: weiter bearbeiten");
                gfx_role(ROLE_HUD);
            } else {
                text_center_de(14, 0x11, "Joystick: Hoch/Runter wählt, Feuer weiter, auf Leerstelle fertig");
            }
            text_center(4, 0x11, "Tastatur: Namen tippen, Return");
        } else if (state == S_HISCORE) {
            draw_list("BESTENLISTE", hs_mark, -1, st);
            gfx_role(ROLE_HUD);
            if ((st >> 4) & 1)
                text_center(4, 0x11, "Feuer oder Sprung: Start");
        }
        if (state == S_TITLE)
            draw_title(st);
        else if (state == S_DEMO)
            draw_demo(st);
        /* Rolle nur setzen, wenn noch etwas kommt: jeder Wechsel kostet ~60 µs */
        if (paused) {
            gfx_role(ROLE_HUD);
            text_center(128, 0x22, "PAUSE");
            /* Tastenhilfe nur in der Pause: ~60 Zeichen kosten ~0,9 ms je Bild */
            text_center(4, 0x11, HELP_LINE);
        }
        if (state == S_PLAY && game_over()) {
            gfx_role(ROLE_HUD);
            text_center(140, 0x22, "SPIEL VORBEI");
            bool test = (opt.autopilot && !opt.autopilot_frames) || start_sec != 0 ||
                        opt.invulnerable;
            if (test) {
                /* -L bzw. reiner Autopilot: kommt nie in die Liste (Nutzer wunderte sich) */
                text_center(120, 0x11, "Testspiel: Nicht in der Bestenliste");
                text_center(106, 0x11, "Feuer oder Sprung: neues Spiel");
            } else if (hs_rank(game_score(), game_section()) >= 0) {
                text_center(120, 0x11, "Ein Platz in der Bestenliste!");
            } else {
                text_center(120, 0x11, "Feuer oder Sprung: neues Spiel");
            }
        }
        if (opt.dev_info && !black) {
            /* Entwickler-Statuszeile */
            gfx_role(ROLE_HUD);
            gfx_text(300, 244, 0x11, gfx_is_color() ? "FARBE" : "SW");
            gfx_text(340, 244, 0x11, CPU == 1 ? "68008" : CPU == 2 ? "68000" : "68020");
            if (gfx_fixed_rate())
                hz[5] = (char)('0' + gfx_frame_vsyncs());
            gfx_text(380, 244, 0x11, gfx_has_vsync() ? hz : gfx_has_timer() ? "TIMER" : "SCHLEIFE");
            gfx_text(440, 244, 0x11, input_joy_name());
            gfx_text(380, 232, 0x11, perf_line);
            if (gfx_vsync_glitches()) {
                /* verworfene VSyncs (gfx.c): nur bei Änderung neu formatieren */
                static uint32_t vs_shown = 0;
                static char vs_line[20];
                if (gfx_vsync_glitches() != vs_shown) {
                    vs_shown = gfx_vsync_glitches();
                    siprintf(vs_line, "VS-FEHL %lu", (unsigned long)vs_shown);
                }
                gfx_text(380, 220, 0x11, vs_line);
            }
        }
        prof_mark(P_DEVTEXT);
        gfx_end_frame();
        prof_mark(P_VSYNC);
        prof_mark(P_SOUND);     /* Sound läuft jetzt im Takt (in P_LOGIC enthalten) */
        prof_frame_end(state == S_PLAY && game_prof_tag() != GT_PLAIN
                       ? (int)S_HISCORE + game_prof_tag() : (int)state);
        frame++;
    }

    if (state == S_ENTRY)
        entry_finish(ticks);    /* ESC während der Eingabe: Eintrag trotzdem behalten */
    long secs = (long)(_gettime() - t_start);
    prof_stop();
    snd_shutdown();
    gfx_shutdown();
    gp_clearscreen();   /* Grundprogramm übernimmt den Bildschirm wieder */
    if (state == S_PLAY)
        snapshot();
    bool played = rep_valid;    /* ein echtes Spiel (nicht nur Vorführung) */
    if (!rep_valid)
        snapshot();     /* nie gespielt: Werte der letzten Vorführung bzw. null */

    /* Spieler bekommen eine kurze Zeile; die ganze Meldung (Statistik, Laufzeit,
     * Bildtakt, Leistung) nur mit -I/-P und bei Testläufen (-A, -F, -X) – Wunsch des
     * Nutzers vor der Veröffentlichung */
    if (!(opt.dev_info || opt.profile || opt.autopilot || opt.max_frames || opt.trace)) {
        if (played)
            iprintf("Mondbuggy: %lu Punkte, Abschnitt %u erreicht.\r\n",
                    (unsigned long)rep_score, rep_section);
        else
            iprintf("Mondbuggy beendet.\r\n");
        if (hs_ram_only())
            iprintf("Bestenliste %s nicht gespeichert (nur im Speicher)\r\n", hs_path());
        return 0;
    }
    const game_stats_t *st = &rep_stats;
    iprintf("Mondbuggy beendet: %ld Takte, %ld Bilder, %lu Punkte, %s, CPU=%d\r\n",
            ticks, frame, (unsigned long)rep_score, color ? "Farbe" : "SW", CPU);
    iprintf("Krater %u, Felsen zerstoert %u, Felsen uebersprungen %u, Abstuerze %u "
            "(Bombe %u, Rakete %u, Feind-Buggy %u)\r\n", st->craters, st->rocks, st->passed,
            st->crashes, st->bomb_hits, st->rocket_hits, st->rammer_hits);
    iprintf("UFOs %u, Bomben abgeschossen %u, Bombenkrater %u neu, %u vergroessert, "
            "%u aus Felsen, Bombenteppiche %u\r\n", st->ufos, st->bombs, st->bomb_craters,
            st->bomb_grown, st->rock_cratered, st->carpets);
    iprintf("Raketen %u, abgeschossen %u, Extraleben %u\r\n", st->rockets_fired, st->rockets,
            st->extra_lives);
    iprintf("Feind-Buggys %u, abgeschossen %u, zerschellt %u, gerammt %u\r\n", st->rammers,
            st->rammers_shot, st->rammers_lost, st->rammer_hits);
    if (opt.invulnerable)
        iprintf("Unverwundbar: %u Treffer ohne Folgen\r\n", st->shielded);
    iprintf("Checkpoints %u, zuletzt in Abschnitt %u\r\n", st->sections, game_section());
    iprintf("Bestenliste %s: %s, %d Eintraege%s\r\n", hs_path(),
            hs_loaded() ? "geladen" : "neu", hs_count(),
            hs_ram_only() ? ", nicht gespeichert (nur im Speicher)" : "");
    if (secs > 0) {
        long fps10 = frame * 10 / secs;
        iprintf("Laufzeit %ld s, %ld.%ld Bilder/s (Soll %u, Bildtakt %s)\r\n", secs,
                fps10 / 10, fps10 % 10, (unsigned)(gfx_frame_rate() / gfx_frame_vsyncs()),
                gfx_has_vsync() ? "VSync" : gfx_has_timer() ? "Timer" : "Schleife");
    } else {
        iprintf("Laufzeit unbekannt (Echtzeituhr steht?), %ld Bilder, Soll %u/s, "
                "Bildtakt %s\r\n", frame, (unsigned)(gfx_frame_rate() / gfx_frame_vsyncs()),
                gfx_has_vsync() ? "VSync" : gfx_has_timer() ? "Timer" : "Schleife");
    }
    if (gfx_vsync_period() || gfx_vsync_rejected())
        iprintf("VSync ueber Timer: Bilddauer %u us, kuerzester Abstand %u us, "
                "verworfen %lu%s\r\n", gfx_vsync_period(), gfx_vsync_raw_min(),
                (unsigned long)gfx_vsync_glitches(),
                gfx_vsync_rejected() ? " - VSync unbrauchbar, Ersatztakt" : "");
    else if (gfx_has_vsync())
        iprintf("VSync: Bildrate ueber die Echtzeituhr gemessen (kein FPGA-Timer)\r\n");
    if (gfx_clut_9bit())
        iprintf("CLUT: nur 9 Bit (aelterer Bitstream), Grundfarben mit 9 Bit gesetzt\r\n");
    if (perf_units)
        iprintf("Leistung %u %% (%u Einheiten je 100 ms, 68000 ~%u), Radierer %s\r\n"
                "Loeschdauer je Seite %u us (schnell bis %u us)\r\n", perf_pct,
                perf_units, PERF_REF, shapes_opaque() ? "an" : "aus", cls_us,
                CLS_FAST_US);
    else
        iprintf("Leistung nicht gemessen (kein FPGA-Timer), Radierer %s\r\n",
                shapes_opaque() ? "an" : "aus");
    if (gfx_fixed_rate())
        iprintf("Fester Bildtakt: %u VSyncs je Bild (%s), zu spaet (aufgeholt) %lu\r\n"
                "Bilder mit 1/2/3/4/mehr VSyncs: %lu %lu %lu %lu %lu\r\n",
                gfx_frame_vsyncs(), !gfx_frame_vsyncs_forced() ? "automatisch"
                                    : opt.vsyncs > 0 ? "vorgegeben" : "Standard 68008",
                (unsigned long)gfx_frames_late(),
                (unsigned long)gfx_frames_with(1), (unsigned long)gfx_frames_with(2),
                (unsigned long)gfx_frames_with(3), (unsigned long)gfx_frames_with(4),
                (unsigned long)gfx_frames_with(5));
    else if (opt.vsyncs > 0)
        iprintf("-N wirkungslos: fester Bildtakt nur mit originaler GDP (REC-Fassung)\r\n");
    if (gfx_erasing())
        iprintf("Seite radieren statt loeschen: Protokoll bis %u Byte, %lu mal geloescht\r\n",
                gfx_erase_log_max(), (unsigned long)gfx_erase_clears());
    else
        iprintf("Seite loeschen%s%s\r\n", gdp_clear_dark() ? " mit Bild aus" : "",
                GDP_REC ? "" : " (Radieren nicht eingebaut: make REC=1)");
    if (no_timer)
        iprintf("Zeitmessung (-P) nicht moeglich: kein FPGA-Timer\r\n");
    prof_report();
    return 0;
}
