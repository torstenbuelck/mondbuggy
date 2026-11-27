// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * game.c – Spiellogik: Landschaft mit Parallax, Buggy (Tempo, Sprung), Hindernisse
 * (Krater, Felsen), Schüsse, Trümmer, Punkte und Leben.
 *
 * Koordinaten: Bildschirm 512 × 256, y=0 unten. Die Strecke hat Weltkoordinaten in
 * Punkten entlang des Bodens; pos ist die Weltkoordinate des linken Bildrands.
 */
#include <stdio.h>
#include "game.h"
#include "gfx.h"
#include "shapes.h"
#include "prof.h"
#include "gdp.h"
#include "input.h"
#include "sound.h"

/* ------------------------------------------------------------------------- */
/* Landschaft                                                                */
/* ------------------------------------------------------------------------- */

typedef struct {
    const int8_t *h;    /* Höhen relativ zu base */
    uint8_t n;          /* Anzahl Stützpunkte (Periode = n * seg) */
    uint8_t seg;        /* Abstand der Stützpunkte in Punkten */
    int16_t base;       /* Grundhöhe */
    uint8_t speed;      /* Anteil am Bodentempo in Vierteln (Boden = 4) */
    gfx_role_t role;
} layer_t;

static const int8_t far_h[16]  = { 10, 55, 30, 70, 40, 20, 62, 35, 8, 45, 66, 28, 50, 15, 58, 25 };
static const int8_t near_h[16] = { 5, 18, 30, 22, 12, 25, 38, 20, 8, 15, 28, 35, 18, 10, 24, 14 };
static const int8_t ground_h[32] = {
    0, 1, 2, 1, 0, 0, 3, 2, 1, 0, 0, 1, 0, 2, 4, 2,
    0, 0, 1, 1, 0, 3, 1, 0, 0, 2, 1, 0, 1, 0, 2, 0
};

static const layer_t layers[] = {
    { far_h,    16, 48, 150, 1, ROLE_MOUNTAIN_FAR  },
    { near_h,   16, 32, 100, 2, ROLE_MOUNTAIN_NEAR },
    { ground_h, 32, 16,  40, 4, ROLE_GROUND        },   /* Periode 512 */
};
#define N_LAYERS (sizeof(layers) / sizeof(layers[0]))
#define GROUND   (&layers[2])
#define GROUND_BOTTOM 20        /* untere Bodenkante */

/*
 * Höhe einer Ebene an Bildschirm-x (x darf negativ sein); off = Bildlauf modulo Periode.
 * Nur 16-Bit-Rechnung: Der 68000 dividiert 32 Bit in Software (__divsi3 & Co.), das
 * kostete auf dem Tang Nano rund 200 µs je Aufruf.
 */
static int16_t layer_y_off(const layer_t *l, uint16_t off, int16_t x)
{
    int16_t period = (int16_t)(l->n * l->seg);
    int16_t p = (int16_t)off + x;
    while (p < 0)
        p += period;
    while (p >= period)
        p -= period;
    uint16_t seg = l->seg;
    uint8_t i = (uint8_t)((uint16_t)p / seg);
    uint16_t f = (uint16_t)p % seg;
    uint8_t i1 = (uint8_t)(i + 1 < l->n ? i + 1 : 0);
    int16_t y0 = l->h[i], d = (int16_t)(l->h[i1] - y0);
    uint16_t q = (uint16_t)((uint16_t)(d < 0 ? -d : d) * f) / seg;
    return (int16_t)(l->base + y0 + (d < 0 ? -(int16_t)q : (int16_t)q));
}

static inline uint32_t divu_w(uint32_t a, uint16_t b);

/* a % m ohne libgcc: zwei divu.w (erst die oberen 16 Bit, dann der Rest mit den
 * unteren); beide Quotienten passen in 16 Bit. __umodsi3 kostete ~100 µs je Ebene. */
static uint16_t umod32_16(uint32_t a, uint16_t m)
{
    uint16_t r = (uint16_t)(divu_w(a >> 16, m) >> 16);
    return (uint16_t)(divu_w(((uint32_t)r << 16) | (uint16_t)a, m) >> 16);
}

/* Bildlauf modulo Periode */
static uint16_t layer_off(const layer_t *l, uint32_t scroll)
{
    return umod32_16(scroll, (uint16_t)(l->n * l->seg));
}

/*
 * Vektortabelle der beiden Bergebenen: für Abschnitt i (Stützpunkt i -> i+1) der
 * GDP-Befehl und |dy|; dx ist immer seg. Die Abschnitte ändern sich beim Bildlauf nie,
 * nur Anfang und Ende. Einmal berechnet, je Abschnitt dann nur drei Registerzugriffe
 * statt der Rechnung in gfx_to (Tang Nano: ~40 µs je Abschnitt).
 */
#define LAYER_MAX_N 32
typedef struct { uint8_t cmd, ady; } layer_vec_t;
static layer_vec_t layer_vec[3][LAYER_MAX_N];       /* ferne/nahe Berge, Boden */
static bool layer_vec_ok;

static void layer_vec_init(void)
{
    for (int k = 0; k < 3; k++) {
        const layer_t *l = &layers[k];
        for (int i = 0; i < l->n; i++) {
            int i1 = i + 1 < l->n ? i + 1 : 0;
            int16_t dy = (int16_t)(l->h[i1] - l->h[i]);
            layer_vec[k][i].cmd = dy > 0 ? 0x11 : dy < 0 ? 0x15 : 0x10;   /* +x+y, +x-y, +x */
            layer_vec[k][i].ady = (uint8_t)(dy < 0 ? -dy : dy);
        }
    }
    layer_vec_ok = true;
}

/* Bergebene (layers[0] oder [1]): vom linken bis zum rechten Bildrand, ohne Abschneiden –
 * Anfang und Ende liegen genau am Rand (früher außerhalb: zwei geclippte Striche je
 * Ebene, ~200 µs je Strich). Die Randhöhen rechnet layer_y_off wie das Abschneiden. */
static void draw_layer(uint8_t k, uint32_t scroll)
{
    if (!layer_vec_ok)
        layer_vec_init();
    /* Nummer statt Zeigerdifferenz: l - layers teilt durch sizeof(layer_t) = 14, das
     * rechnete gcc als 32-Bit-Multiplikation in libgcc (__mulsi3, je Ebene und Bild) */
    const layer_t *l = &layers[k];
    const layer_vec_t *v = layer_vec[k];
    uint16_t s = layer_off(l, scroll);
    uint16_t seg = l->seg;
    uint8_t i = (uint8_t)(s / seg);
    int16_t x = (int16_t)(seg - s % seg);           /* erster Stützpunkt im Bild */

    gfx_role(l->role);
    if (gfx_hidden)
        return;
    gfx_move(0, layer_y_off(l, s, 0));
    if (++i >= l->n)
        i = 0;
    int16_t y = l->base + l->h[i];
    gfx_to(x, y);
    while (x + (int16_t)seg < GDP_WIDTH) {          /* volle Abschnitte aus der Tabelle */
        gdp_vec(x, y, (uint8_t)seg, v[i].ady, v[i].cmd);
        x += seg;
        if (++i >= l->n)
            i = 0;
        y = l->base + l->h[i];
    }
    gfx_px = x;                                     /* Stift steht dort (gfx_fast bleibt) */
    gfx_py = y;
    if (x < GDP_WIDTH - 1)
        gfx_to(GDP_WIDTH - 1, layer_y_off(l, s, GDP_WIDTH - 1));
}

/* ------------------------------------------------------------------------- */
/* Tempo und Buggy                                                           */
/* ------------------------------------------------------------------------- */

/*
 * Tempo in 1/256 Punkt je Bild (Boden). Zieltempo: schneller gehalten -> V_MAX,
 * langsamer gehalten -> V_MIN, sonst V_NORMAL. Weiches Gleiten zum Ziel.
 * Die Lage des Buggys folgt dem Tempo: normal x=96, schnell Bildmitte, langsam x=48.
 */
#define V_NORMAL  1024          /* 4 Punkte je Bild */
#define V_MIN      768          /* 0,75 x */
#define V_MAX     1536          /* 1,5 x */
#define V_EASE      16          /* Zeitkonstante in Bildern */
#define V_EASE_COAST 32         /* Gasgeben und Ausrollen oberhalb Normaltempo */
#define X_NORMAL    96
#define X_SLOW      48
#define X_FAST     (GDP_WIDTH / 2 - 22)

#define JUMP_FRAMES 32          /* Dauer eines Sprungs in 50-Hz-Takten */
#define JUMP_TIME  (JUMP_FRAMES * GAME_TICK)     /* in 1/300 s */
#define BUGGY_LEN   48          /* von x-2 bis x+46 */
static const int16_t wheel_x[3] = { 6, 22, 38 };

static int16_t buggy_base_x(int32_t v);

/* Solange ein feindlicher Buggy da ist, rückt der Buggy im Bild nach rechts (1 Punkt je
 * Takt), damit hinter ihm Platz zum Lauern ist (siehe RAM_VIEW) */
static int16_t view_shift;

static int16_t buggy_x_for(int32_t v)
{
    return buggy_base_x(v) + view_shift;
}

static int16_t buggy_base_x(int32_t v)
{
    /* 16 × 16 -> 32 Bit (muls.w) und Teilen durch Zweierpotenz: keine Bibliotheksaufrufe */
    _Static_assert(V_MAX - V_NORMAL == 512 && V_NORMAL - V_MIN == 256, "Shift anpassen");
    int16_t vv = (int16_t)v;
    if (vv >= V_NORMAL)
        return (int16_t)(X_NORMAL + (((int32_t)(X_FAST - X_NORMAL) * (int16_t)(vv - V_NORMAL)) >> 9));
    return (int16_t)(X_SLOW + (((int32_t)(X_NORMAL - X_SLOW) * (int16_t)(vv - V_MIN)) >> 8));
}

static inline int32_t muls_w(int16_t a, int16_t b);

static int32_t ease(int32_t v, int32_t target)
{
    /* Gasgeben (-> V_MAX) und Ausrollen von über 100 % gleiten halb so schnell */
    _Static_assert(V_EASE == 16 && V_EASE_COAST == 32, "Shift anpassen");
    int k = (target == V_MAX || (target == V_NORMAL && v > V_NORMAL)) ? 5 : 4;
    /* (target - v) / 2^k, zur Null hin gerundet wie die Division (kein __divsi3) */
    int16_t diff = (int16_t)(target - v);
    int32_t d = diff >= 0 ? (diff >> k) : -((int16_t)-diff >> k);
    if (d == 0 && v != target)
        d = target > v ? 1 : -1;
    /*
     * Bremsen: Der Buggy rückt im Bild nach links (buggy_x_for). Aus hohem Tempo ging
     * das schneller, als der Boden läuft – er fuhr gegenüber dem Boden rückwärts, z. B.
     * nach einem Sprung zurück in den Krater (Nutzer, 25.11.2026). Deshalb bleibt er
     * gegenüber dem Boden mit mindestens 1 Punkt je Takt vorwärts:
     * v/256 + Δx ≥ 1, Δx = dv · 160/512 (über 100 %) bzw. dv · 48/256 (darunter)
     * -> dv ≥ -(v - 256)/80 bzw. -(v - 256)/48. Mit 2 wich der Autopilot Raketen
     * schlechter aus (Simulation -L6: 28 statt 16 Abstürze). Ausrollen ohne Taste
     * bleibt ohnehin bei ≥ 1.
     */
    if (target == V_MIN && d < 0) {
        int16_t vv = (int16_t)(v - 256);
        int16_t lim = (int16_t)(muls_w(vv, v > V_NORMAL ? 205 : 341) >> 14);  /* /80, /48 */
        if (lim < 1)
            lim = 1;
        if (d < -lim)
            d = -lim;
    }
    return v + d;
}

/* Sprunghöhe nach t Bildern: Parabel, Scheitel 32 Punkte */
static int16_t jump_lift(int16_t t)
{
    /* t in 1/300 s: (t/6) * (32 - t/6) / 8 = t * (192 - t) / 288; Produkt <= 9216 */
    return (int16_t)((uint16_t)(t * (JUMP_TIME - t)) / 288u);   /* muls.w, divu.w */
}

/* ------------------------------------------------------------------------- */
/* Hindernisse                                                               */
/* ------------------------------------------------------------------------- */

typedef enum { OB_FREE, OB_CRATER, OB_ROCK_S, OB_ROCK_L } ob_type_t;

typedef struct {
    int32_t x;          /* Weltkoordinate linker Rand */
    uint8_t type;
    uint8_t w;          /* Breite */
    bool    passed;     /* schon hinter dem Buggy (Punkte vergeben) */
} obstacle_t;

#define MAX_OBS      8
#define CRATER_DEPTH 12
#define ROCK_S_W     16
#define ROCK_S_H     10
#define ROCK_L_W     24
#define ROCK_L_H     16
#define OB_MAX_W     40         /* breitestes neues Hindernis (Krater) */
#define GAP_MIN     140         /* Mindestabstand zwischen Hindernissen */
#define GAP_MAX     300
#define START_EASY  800         /* freie Strecke am Spielanfang (Neulinge) */

static obstacle_t obs[MAX_OBS];     /* nach x aufsteigend belegt */

/*
 * Ramm-Strecken (ab Abschnitt RAM_SECTION+1): Statt einer gewöhnlichen Lücke
 * entsteht mit Wahrscheinlichkeit 1/8 eine freie Strecke von RAM_ZONE Punkten. Ist
 * das Hindernis davor links aus dem Bild, kommt der feindliche Buggy von hinten.
 * Ohne solche Strecken zerschellte er fast immer am nächsten übersprungenen Krater,
 * bevor er den Buggy erreicht. Aus dem Abschnittszufall: nach dem Neustart gleich.
 */
#define RAM_SECTION  4          /* Abschnitt 5 (intern ab 0) */
#define RAM_ZONE  1250          /* reicht auch bei 150 % für Warnung, Sprung, Landung */
#define RAM_ZONES    4
static int32_t ram_zone[RAM_ZONES];   /* Weltkoordinate: Ende des Hindernisses davor */
static uint8_t n_zones;

/*
 * Feindlicher Buggy (Bildkoordinaten wie die UFOs; Form von x-2 bis x+36): schleicht
 * von links heran (RM_SNEAK) bis RAM_LURK hinter das Heck, folgt dort dem Buggy und
 * warnt RAM_WARN Takte (Licht blinkt), dann rammt er mit RAM_CHARGE Punkten je Takt
 * schneller (folgt weiter Tempoänderungen: Gasgeben/Bremsen hilft nicht, nur der
 * Sprung). Sprung: Höhe >= RAM_H von Takt 3 bis 27 -> 24 Takte; er muss in der Zeit
 * 38 + 48 = 86 Punkte vorbei: mit 6 Punkten je Takt bleiben ~10 Takte Spielraum,
 * Absprung, wenn der Sporn 82..24 hinter dem Heck ist – aus RAM_LURK 130 also 8..17
 * Takte nach Beginn des Rammens. Zu früh = Landen auf ihm, zu spät = gerammt (beides
 * zerstört beide). Damit er beim Lauern im Bild ist, rückt der Buggy dann nach rechts
 * (view_shift bis RAM_VIEW); bei hohem Tempo ist ohnehin Platz. Vorbei (RM_AHEAD), fährt er davon: Schuss
 * nach vorn 400 Punkte, sonst zerschellt er am nächsten Krater (bleibt) oder Felsen
 * (beide kaputt) – auch an denen, die der Buggy hinter sich gelassen hat.
 * Fairness (ram_room): Die Vorwarnung beginnt nur, wenn vor dem Buggy Platz für
 * Vorwarnung, Sprung und Landung ist (jetziges Tempo); sonst lauert er ohne Licht.
 * In der Simulation landete der Autopilot sonst oft im Krater am Ende der Strecke.
 */
enum { RM_OFF, RM_SNEAK, RM_WARN, RM_CHARGE, RM_AHEAD };
#define RAM_SNEAK    2          /* Punkte je Takt schneller beim Heranschleichen (mindestens;
                                 * weit hinten holt er mit 1/8 des Abstands auf) */
#define RAM_CHARGE   6          /* ... beim Rammen (ab Tempostufe 2: 7, ram_charge) */
#define RAM_LURK   130          /* Abstand Sporn -> Heck beim Lauern (Nutzer: mit 70 zu
                                 * dicht; Sprungfenster jetzt 8..17 Takte nach Beginn des
                                 * Rammens statt 0..8 – Zeit zum Reagieren) */
#define RAM_VIEW   (RAM_LURK + 42)  /* so weit rechts muss das Heck sein, damit er beim
                                     * Lauern ganz im Bild ist (x >= 2) */
#define RAM_WARN    50          /* Vorwarnung 1 s */
#define RAM_H       14          /* Sprunghöhe, ab der er unten durchpasst */
#define RAM_POINTS 400
typedef struct {
    int16_t x;                  /* wie draw_rammer */
    uint8_t state, t;
    int16_t bx;                 /* Lage des Buggys im vorigen Takt (folgen) */
} rammer_t;
static rammer_t rammer;
static int32_t    next_spawn;
static uint8_t    n_spawned;        /* Hindernisse seit Spielbeginn (sanfter Anfang) */

/*
 * Einblendung beim ersten Krater, kleinen und großen Felsen eines Spiels: „SPRINGEN!“,
 * „FEUER!“, „2x FEUER!“ über dem Hindernis. Gemerkt wird dessen Mitte in Weltkoordinaten
 * (Felsen verschieben sich beim Zerfall, Krater wachsen) – passt dort kein Hindernis
 * mehr oder ist es überwunden, endet die Einblendung.
 */
static int32_t    hint_c = -1;      /* Mitte des Hindernisses, -1 = keine Einblendung */
static uint8_t    hint_done;        /* Bit je Typ (1 << type): schon gezeigt */
#define HINT_RAMMER 0x80            /* feindlicher Buggy einmal überwunden */
static uint16_t   rng;

static uint16_t rnd(void)
{
    rng = (uint16_t)(rng * 25173u + 13849u);
    return rng;
}

/*
 * Zufallszahl lo..hi. Der Rest kommt direkt aus divu.w (32/16 Bit): In C erzeugte gcc
 * hier einen Aufruf von __modsi3 (~100 µs), und burst() braucht zwei je Trümmerstück –
 * beim UFO-Abschuss hing das Bild sichtbar. Quotient <= 4095 passt in 16 Bit.
 */
static inline uint32_t divu_w(uint32_t a, uint16_t b)   /* -> Rest << 16 | Quotient */
{
    /* Quotient muss in 16 Bit passen, sonst bleibt a unverändert (Überlauf) */
#ifdef __m68k__
    __asm__("divu.w %1,%0" : "+d"(a) : "dm"(b) : "cc");
    return a;
#else
    return ((a % b) << 16) | (uint16_t)(a / b);     /* Simulation auf dem Pi (tools/sim) */
#endif
}

static inline int32_t muls_w(int16_t a, int16_t b)          /* 16 × 16 -> 32 Bit */
{
#ifdef __m68k__
    int32_t r = a;                  /* gcc rief für int16 * int16 teils __mulsi3 auf */
    __asm__("muls.w %1,%0" : "+d"(r) : "dmi"(b) : "cc");
    return r;
#else
    return (int32_t)a * b;
#endif
}

static int16_t range_of(uint16_t r, int16_t lo, int16_t hi)
{
    uint32_t q = divu_w((uint16_t)(r >> 4), (uint16_t)(hi - lo + 1));
    return (int16_t)(lo + (int16_t)(q >> 16));
}

static int16_t rnd_range(int16_t lo, int16_t hi)
{
    return range_of(rnd(), lo, hi);
}

/*
 * Abschnitte: Die Strecke ist in Abschnitte zu SECTION_LEN Punkten geteilt (60 s bei
 * normalem Tempo). Am Ende jedes Abschnitts steht ein Checkpoint-Schild im Boden mit
 * der Nummer des bewältigten Abschnitts. Nach einem Absturz geht es am letzten
 * Checkpoint weiter. Die Hindernisse eines Abschnitts kommen aus einem eigenen
 * Zufallsgenerator (trng), der zu Beginn des Abschnitts aus Startwert und Nummer neu
 * gesetzt wird: Ein Abschnitt sieht nach dem Neustart genauso aus wie beim ersten Mal,
 * egal wie viele Zufallszahlen UFOs und Trümmer inzwischen verbraucht haben.
 */
#define SECTION_LEN  12000L
#define SIGN_W          24      /* Schild 24 × 12 zwischen Bodenlinie und unterer Kante */
#define SIGN_Y          22
#define SIGN_H          12
#define CP_FREE_BEFORE  60      /* hindernisfrei vor dem Schild ... */
#define CP_FREE_AFTER  400      /* ... und dahinter (Neustart) */
#define CP_BACK        160      /* Neustart: Schild bei x = CP_BACK, knapp vor dem Buggy –
                                 * man fährt sichtbar am Checkpoint los */
#define SIGN_GAP         4      /* so weit bleiben Bombenkrater vom Schild weg */
#define BONUS_SECTION 1000      /* Abschnitt geschafft */
#define BONUS_CLEAN   1000      /* ... ohne Absturz */
#define MSG_TICKS      150      /* Einblendung „Abschnitt n erledigt“ 3 s */
#define BLANK_TICKS     75      /* schwarze Seite vor dem Neustart 1,5 s */

static uint16_t game_seed;      /* Startwert der Strecke */
static uint16_t trng;           /* Zufall der Hindernisse (je Abschnitt neu gesetzt) */
static uint8_t  spawn_sec;      /* Abschnitt, dessen Hindernisse gerade entstehen */
static int32_t  spawn_cp;       /* dessen Ende (Weltkoordinate des Schilds) */

static uint16_t trnd(void)
{
    trng = (uint16_t)(trng * 25173u + 13849u);
    return trng;
}

static int16_t trnd_range(int16_t lo, int16_t hi)
{
    return range_of(trnd(), lo, hi);
}

static uint8_t rock_h(uint8_t type)
{
    return type == OB_ROCK_L ? ROCK_L_H : ROCK_S_H;
}

static void obs_compact(void)
{
    int j = 0;
    for (int i = 0; i < MAX_OBS; i++)
        if (obs[i].type != OB_FREE)
            obs[j++] = obs[i];
    for (; j < MAX_OBS; j++)
        obs[j].type = OB_FREE;
}

/* Hindernisse des Abschnitts sec ab Checkpoint cp erzeugen lassen (Abschnitt 0: ab dem
 * Start mit sanftem Anfang) */
static void track_section(uint8_t sec, int32_t cp)
{
    spawn_sec = sec;
    spawn_cp = cp + SECTION_LEN;
    trng = (uint16_t)(game_seed ^ (uint16_t)muls_w((int16_t)sec, (int16_t)0x9E37));
    trnd();
    trnd();
    next_spawn = sec ? cp + CP_FREE_AFTER : START_EASY;
    n_spawned = 0;
}

static void obs_spawn(int32_t pos)
{
    while (next_spawn < pos + GDP_WIDTH + 64) {
        /* passt das breiteste Hindernis nicht mehr vor das Schild: nächster Abschnitt */
        if (next_spawn + OB_MAX_W > spawn_cp - CP_FREE_BEFORE) {
            track_section((uint8_t)(spawn_sec + 1), spawn_cp);
            continue;
        }
        int slot = -1;
        for (int i = 0; i < MAX_OBS; i++)
            if (obs[i].type == OB_FREE) { slot = i; break; }
        if (slot < 0)
            return;
        obstacle_t *o = &obs[slot];
        uint16_t r = trnd() % 10;
        o->x = next_spawn;
        o->passed = false;
        /* sanfter Anfang: zuerst ein kleiner Krater, dann ein kleiner Felsen (ein Schuss
         * genügt) – danach Zufall ohne Gnade */
        if (n_spawned < 2 && spawn_sec == 0) {
            r = n_spawned ? 5 : 0;
            n_spawned++;
        }
        if (r < 5) {
            o->type = OB_CRATER;
            o->w = (uint8_t)trnd_range(20, 40);
            if (n_spawned == 1 && o->x == START_EASY)
                o->w = 20;                          /* erster Krater: klein */
        } else if (r < 8) {
            o->type = OB_ROCK_S;
            o->w = ROCK_S_W;
        } else {
            o->type = OB_ROCK_L;
            o->w = ROCK_L_W;
        }
        next_spawn = o->x + o->w + trnd_range(GAP_MIN, GAP_MAX);
        if (spawn_sec >= RAM_SECTION && (trnd() & 7) == 0 && n_zones < RAM_ZONES) {
            ram_zone[n_zones++] = o->x + o->w;
            next_spawn = o->x + o->w + RAM_ZONE;
        }
        obs_compact();
    }
}

/* ------------------------------------------------------------------------- */
/* Schüsse und Trümmer                                                       */
/* ------------------------------------------------------------------------- */

#define MAX_SHOTS  6
#define MAX_DEBRIS 16

typedef struct {
    int16_t x, y, dx, dy;
    bool active;
    int16_t x0;                 /* Abschussstelle (Reichweite gegen Bomben) */
} shot_t;

typedef struct {
    int16_t x4, y4, dx4, dy4;   /* in 1/4 Punkt */
    uint8_t life;
    uint8_t role;
} debris_t;

static shot_t   shots[MAX_SHOTS];
static debris_t debris[MAX_DEBRIS];

static void fire(int16_t x, int16_t y, int16_t dx, int16_t dy)
{
    for (int i = 0; i < MAX_SHOTS; i++) {
        if (!shots[i].active) {
            shots[i] = (shot_t){ x, y, dx, dy, true, x };
            return;
        }
    }
}

static void burst(int16_t x, int16_t y, uint8_t n, gfx_role_t role)
{
    for (int i = 0; i < MAX_DEBRIS && n; i++) {
        if (debris[i].life)
            continue;
        debris[i] = (debris_t){ (int16_t)(x * 4), (int16_t)(y * 4),
                                rnd_range(-10, 10), rnd_range(4, 16), 22, (uint8_t)role };
        n--;
    }
}

/* ------------------------------------------------------------------------- */
/* UFOs und Bomben (Daten; Bewegung weiter unten)                            */
/* ------------------------------------------------------------------------- */

/*
 * UFOs fliegen in Bildschirmkoordinaten, sie begleiten also den Buggy. Sie kommen in
 * Wellen von rechts oben, steuern mit Trägheit zufällige Punkte im oberen Bildteil an
 * und werfen Bomben. Die ersten UFO_AHEAD Takte bleiben sie vor dem Buggy: Dort trifft
 * sie der senkrechte Schuss nicht, und sie bombardieren die Strecke voraus. Danach
 * kommen sie über den Buggy. Eine Bombe, die weit genug vor dem Buggy aufschlägt, reißt
 * einen kleinen Krater. Schüsse nach oben treffen UFOs und Bomben. Nach UFO_STAY Takten
 * oder bei einem Absturz ziehen die UFOs nach oben ab.
 */
#define MAX_UFOS       3
#define MAX_BOMBS      4
#define UFO_VX        10        /* Höchsttempo waagerecht in 1/4 Punkt je Takt */
#define UFO_VY         6        /* senkrecht (Punkte sind höher als breit) */
#define UFO_STAY    1000        /* Takte bis zum Abflug (20 s; Mutterschiff: MOTHER_STAY) */
#define MOTHER_STAY 2000        /* 40 s (Nutzer: länger da, bevor es abhaut) */
#define UFO_AHEAD    300        /* Takte vor dem Buggy (6 s), unerreichbar */
#define AHEAD_MIN     90        /* so weit bleiben sie dann vor dem Buggy */
#define UFO_Y_MIN    130        /* Flugband */
#define UFO_Y_MAX    205
#define WAVE_FIRST  1200        /* Strecke bis zur ersten Welle */
#define WAVE_GAP_MIN 1500       /* Strecke zwischen zwei Wellen */
#define WAVE_GAP_MAX 3000
#define WAVE_BIG    6000        /* ab hier drei UFOs je Welle */
#define BOMB_CRATER_W 18
#define BOMB_NEAR      6        /* so dicht neben einem Hindernis zählt als Treffer */
#define BOMB_SPACE   100        /* Bombe nur, wenn der Krater so weit von Hindernissen liegt */
#define CRATER_GAP     4        /* ein wachsender Krater bleibt so weit vom Nachbarn weg */
/* Größter Krater: Ein Sprung reicht bei 75 % Tempo 32 × 3 = 96 Punkte; die Räder (6..38)
 * brauchen davon 32 plus je 3 Randzugabe -> bis 70 springbar, 56 lässt etwas Spielraum. */
#define CRATER_MAX    56

/*
 * Sorten (Abschnitt 1 Untertassen, 2 Kreisel, 3 Jäger, 4 Mutterschiff, 5–7 wieder 2–4,
 * ab 8 zwei Sorten gemischt). In SW unterscheiden sie sich durch die Form.
 *   Untertasse: wirft Bomben senkrecht (sie driften mit 1/4 des UFO-Tempos)
 *   Kreisel:    wirft Bomben schräg dem Buggy entgegen
 *   Jäger:      schießt nach ~1 s Vorwarnung (Licht blinkt schnell) eine Rakete
 *               geradlinig auf die Stelle, an der der Buggy beim Abschuss steht
 *   Mutterschiff: groß und langsam, 5 Treffer, bleibt 40 s; im Wechsel 2 Bomben (senkrecht aus
 *               den Kanonen) und 1 Rakete (Vorwarnung: Kanonen blinken)
 *   Flaggschiff: großes Mutterschiff (seit 25.11.2026, Wunsch des Nutzers: eines statt
 *               zwei kleiner), 16 Treffer (je 2 eine Beule), im Wechsel ein Bombenteppich (3 Bomben aus
 *               allen Kanonen zugleich, sie verschmelzen zu einem Großkrater bis
 *               CRATER_MAX, mit einem Sprung zu nehmen) und 2 Raketen; wirft doppelt so
 *               oft (Nutzer: sonst „zu harmlos“, „ein bisschen mehr Wumms“). Im Mutterschiff-Abschnitt kommt zuerst ein kleines, danach je
 *               Welle ein Flaggschiff – nie zwei Mutterschiffe zugleich.
 */
enum { UK_SAUCER, UK_SPINNER, UK_HUNTER, UK_MOTHER, UK_FLAG, UK_COUNT };
enum { ARM_BOMB, ARM_ROCKET, ARM_MIXED };
#define MOTHER_GUN 14           /* Kanonen ± so weit neben der Mitte */
#define FLAG_GUN   24           /* Flaggschiff: Kanonen bei -24, 0, +24 */
#define FLAG_SPAN  33           /* Bombenteppich: halbe Breite (3 Krater, 24 auseinander) */

typedef struct {
    uint8_t hw, hy0, hy1;       /* Trefferbereich: halbe Breite, unter/über y */
    uint8_t vmax;               /* Höchsttempo waagerecht in 1/4 Punkt je Takt */
    int8_t  throw_dx4;          /* Wurf zum Buggy hin in 1/4 Punkt je Takt */
    uint16_t points;
    uint8_t role;
    uint8_t arms;               /* ARM_* */
    uint8_t hits;               /* Treffer bis zum Absturz */
    uint8_t guns;               /* ARM_MIXED: Bomben je Salve (= Kanonen) vor der Rakete */
    uint8_t drop;               /* Bombe startet so weit unter der Mitte */
    uint8_t rockets;            /* ARM_MIXED: Raketen je Durchgang */
} ufo_kind_t;

static const ufo_kind_t ufo_kinds[UK_COUNT] = {
    [UK_SAUCER]  = { 12, 3, 4, 10, 0, 200, ROLE_ENEMY,   ARM_BOMB,   1, 0, 4, 0 },
    [UK_SPINNER] = { 13, 9, 9, 12, 14, 250, ROLE_SPINNER, ARM_BOMB,   1, 0, 4, 0 },
    [UK_HUNTER]  = { 17, 4, 4, 14, 0, 300, ROLE_HUNTER,  ARM_ROCKET, 1, 0, 4, 0 },
    [UK_MOTHER]  = { 28, 6, 6,  8, 0, 500, ROLE_MOTHER,  ARM_MIXED,  5, 2, 10, 1 },  /* zäh */
    [UK_FLAG]    = { 42, 9, 11, 7, 0, 1000, ROLE_MOTHER, ARM_MIXED, 16, 3, 15, 2 },  /* 16: Nutzer, sonst zu schnell kaputt */
};

typedef struct {
    int16_t x4, y4;             /* Mitte in 1/4 Punkt */
    int16_t tx4, ty4;           /* Ziel */
    int8_t  vx, vy;             /* in 1/4 Punkt je Takt */
    int16_t t;                  /* Takte seit dem Einflug; < 0: wartet noch */
    uint8_t bomb_wait;
    uint8_t kind;               /* UK_* */
    uint8_t warn;               /* > 0: Vorwarnung, bei 0 startet die Rakete */
    uint8_t hp;                 /* verbleibende Treffer */
    uint8_t salvo;              /* Mutterschiff: Würfe seit der letzten Rakete */
    bool    right;              /* Jäger: will nach rechts schauen */
    int8_t  dir;                /* Jäger: Ansicht -2 links … 0 vorn … 2 rechts (Wenden) */
    bool    active;
} ufo_t;

typedef struct {
    int16_t x4, y4, dx4, dy4;   /* in 1/4 Punkt */
    bool    active;
    int32_t aim;                /* vorhergesagter Einschlag (Welt), für bomb_target_ok */
} bomb_t;

/*
 * Raketen (Jäger): fliegen geradlinig mit ROCKET_SPEED, in 1/16 Punkt. Kein Krater beim
 * Einschlag; mit beiden Schüssen abschießbar (100 Punkte). Zur Form: r = Schwanz und
 * Flossen relativ zur Spitze, beim Abschuss einmal aus der Richtung gerechnet.
 */
#define MAX_ROCKETS     2
#define ROCKET_SPEED   56       /* 3,5 Punkte je Takt (175/s; Nutzer: „ein bisschen schneller“ als 3);
                                 * je Tempostufe +4 (rocket_speed) */
#define ROCKET_WARN    50       /* Vorwarnung 1 s */
#define ROCKET_DIST   100       /* Mindestabstand zum Ziel (Flugzeit >= 33 Takte) */

typedef struct {
    int16_t x16, y16, vx16, vy16;   /* Spitze */
    int8_t  r[6];
    bool    active;
} rocket_t;

static ufo_t    ufos[MAX_UFOS];
static bomb_t   bombs[MAX_BOMBS];
static rocket_t rockets[MAX_ROCKETS];
static bool    wave;            /* eine Welle ist unterwegs */
static bool    ufo_leaving;     /* Welle zieht ab (Absturz, Checkpoint) */
static int32_t next_wave;       /* Weltkoordinate der nächsten Welle */
static uint8_t section;         /* aktueller Abschnitt, 0 = erster */

/*
 * Tempostufe der Runde (Wunsch des Nutzers, 25.11.2026): Abschnitt 1–7 Stufe 0, ab 8
 * wiederholen sich 5–7 und jede Runde wird etwas schneller (8–10 Stufe 1, 11–13 Stufe
 * 2, ab 14 Stufe 3 und dann gleich). Je Stufe: UFOs +1/4 Punkt je Takt Höchsttempo,
 * Bomben +0,5 Punkte je Takt Falltempo, Raketen +0,25, feindlicher Buggy ab Stufe 2
 * 7 statt 6 Punkte je Takt beim Rammen. Die Fairnessregeln rechnen damit.
 */
#define SPEED_LVLS 4
static uint8_t lvl_now;         /* Tempostufe des aktuellen Abschnitts (lvl_update) */

/* nach jeder Änderung von section aufrufen: speed_lvl() wird je Takt dutzendfach
 * gebraucht (UFOs, Bomben, feindlicher Buggy), die Division nur hier */
static void lvl_update(void)
{
    uint16_t r = section < 7 ? 0 : (uint16_t)divu_w((uint16_t)(section - 4), 3);   /* Runde - 1 */
    lvl_now = r >= SPEED_LVLS ? SPEED_LVLS - 1 : (uint8_t)r;
}

static inline uint8_t speed_lvl(void)
{
    return lvl_now;
}

/* Bomben: Endtempo (1/4 Punkt je Takt), Strecke bis dahin (Punkte, vt·(vt+1)/8) und
 * 1024/vt (Fallzeit je Punkt in 1/256 Takt; 85 = /3 wie bisher) */
static const int8_t  bomb_vt_tab[SPEED_LVLS]  = { 12, 14, 16, 18 };
static const int8_t  bomb_acc_tab[SPEED_LVLS] = { 19, 26, 34, 42 };
static const uint8_t bomb_rcp_tab[SPEED_LVLS] = { 85, 73, 64, 57 };

static int16_t rocket_speed(void)                   /* 1/16 Punkt je Takt */
{
    return (int16_t)(ROCKET_SPEED + 4 * speed_lvl());
}

static int16_t ram_charge(void)                     /* Punkte je Takt schneller beim Rammen */
{
    return (int16_t)(RAM_CHARGE + (speed_lvl() >= 2));
}
static int32_t cp_cur, cp_next; /* Weltkoordinate: letzter und nächster Checkpoint */
static uint8_t sec_waves;       /* Wellen seit Beginn des Abschnitts (erstes Mutterschiff klein) */

static void ufos_reset(int32_t pos, int16_t gap)
{
    for (int i = 0; i < MAX_UFOS; i++)
        ufos[i].active = false;
    for (int i = 0; i < MAX_BOMBS; i++)
        bombs[i].active = false;
    for (int i = 0; i < MAX_ROCKETS; i++)
        rockets[i].active = false;
    wave = ufo_leaving = false;
    next_wave = pos + gap;
    sec_waves = 0;
    rammer.state = RM_OFF;      /* Spielbeginn bzw. Neustart am Checkpoint */
    n_zones = 0;
    view_shift = 0;
}

/* ------------------------------------------------------------------------- */
/* Spielzustand                                                              */
/* ------------------------------------------------------------------------- */

#define LIVES       3
#define LIVES_MAX   9           /* HUD zeigt eine Ziffer */
#define EXTRA_LIFE  10000       /* alle so viele Punkte ein Extraleben (Wunsch des Nutzers) */
#define EXTRA_TICKS 100         /* Einblendung „Extraleben!“ 2 s */
#define CRASH_TIME 120          /* Bilder Explosion bis zum Neustart */

static uint32_t scroll[N_LAYERS];   /* in 1/256 Punkt */
static int32_t  v;
static int16_t  jump_t;             /* Zeit seit Absprung in 1/300 s, 0 = am Boden */
static int16_t  crash_t;            /* > 0: Buggy explodiert */
static uint32_t score;
static uint8_t  lives;
static bool     over;
static game_stats_t stats;
static bool     sec_crashed;        /* Absturz im aktuellen Abschnitt (kein Zusatzbonus) */
static int16_t  msg_t;              /* > 0: „Abschnitt n erledigt“ wird angezeigt */
static uint32_t extra_at;           /* Punktestand für das nächste Extraleben */
static int16_t  extra_t;            /* > 0: „Extraleben!“ wird angezeigt */
static char     msg_l1[24], msg_l2[16];   /* Einblendung, einmal am Schild gebaut */
static char     msg_l3[36];               /* „Runde n - alles etwas schneller!“ oder leer */
static int16_t  msg_x3;
static int16_t  msg_x1, msg_x2;
static int16_t  blank_t;            /* > 0: schwarze Seite vor dem Neustart */

static int32_t ground_pos(void)
{
    return (int32_t)(scroll[2] >> 8);
}

static bool backdrop;                /* Kulisse fürs Titelbild: nur Landschaft und Buggy */

void game_init(void)
{
    game_start(GAME_SEED, false);
}

void game_start(uint16_t seed, bool scenery)
{
    backdrop = scenery;
    for (unsigned k = 0; k < N_LAYERS; k++)
        scroll[k] = 0;
    v = V_NORMAL;
    jump_t = crash_t = 0;
    score = 0;
    lives = LIVES;
    over = false;
    stats = (game_stats_t){ 0 };
    ufos_reset(0, WAVE_FIRST);
    rng = seed;                     /* GAME_SEED: feste Strecke, Tests sind wiederholbar */
    game_seed = seed;
    section = 0;
    lvl_update();
    cp_cur = 0;
    cp_next = SECTION_LEN;
    sec_crashed = false;
    msg_t = blank_t = extra_t = 0;
    extra_at = EXTRA_LIFE;
    for (int i = 0; i < MAX_OBS; i++)
        obs[i].type = OB_FREE;
    for (int i = 0; i < MAX_SHOTS; i++)
        shots[i].active = false;
    for (int i = 0; i < MAX_DEBRIS; i++)
        debris[i].life = 0;
    track_section(0, 0);
    hint_c = -1;
    hint_done = 0;
}

bool game_over(void)
{
    return over;
}

bool game_crashing(void)
{
    return crash_t != 0;
}

bool game_blank(void)
{
    return blank_t != 0;
}

uint8_t game_section(void)
{
    return (uint8_t)(section + 1);
}

/* Zuordnung für die Zeitmessung -P: was gerade los ist (siehe game.h) */
uint8_t game_prof_tag(void)
{
    if (msg_t || extra_t)
        return GT_MSG;
    uint8_t t = rammer.state != RM_OFF ? GT_RAMMER : GT_PLAIN;
    for (int i = 0; i < MAX_UFOS; i++)
        if (ufos[i].active) {
            uint8_t k = ufos[i].kind;
            uint8_t g = k >= UK_MOTHER ? GT_MOTHER : k == UK_HUNTER ? GT_HUNTER
                      : k == UK_SPINNER ? GT_SPINNER : GT_SAUCER;
            if (g > t && t != GT_RAMMER)
                t = g;
        }
    return t;
}

uint8_t game_lives(void)
{
    return lives;
}

uint32_t game_score(void)
{
    return score;
}

const game_stats_t *game_stats(void)
{
    return &stats;
}

/*
 * Wrack nach einem Absturz: die drei Räder springen einzeln davon und rollen nach dem
 * Aufkommen zur Seite weg; drei Trümmerstücke (Kabine, Heck, Front) fliegen auf,
 * prallen kurz ab und bleiben liegen.
 */
typedef struct {
    int16_t x4, y4, dx4, dy4;   /* in 1/4 Punkt */
    uint8_t kind;               /* 0 = Rad, 1..3 = Trümmerform */
    bool    rest;               /* liegt (Trümmer) bzw. rollt am Boden (Rad) */
} part_t;

#define MAX_PARTS 6
static part_t parts[MAX_PARTS];

static int16_t gy(int16_t x);

/* Trümmerformen: Anzahl Punkte, dann x/y-Paare relativ zur Mitte (Unterkante bei y=-4) */
static const int8_t frag_cabin[] = { 5, -10,-4, -6,3, 6,3, 10,-4, -10,-4 };
static const int8_t frag_rear[]  = { 6, -12,-4, 10,-4, 7,0, 10,4, -12,4, -12,-4 };
static const int8_t frag_front[] = { 6, -10,-4, 12,-4, 6,4, -8,4, -10,0, -10,-4 };
static const int8_t *const frag_shapes[4] = { 0, frag_cabin, frag_rear, frag_front };

/* Unverwundbar (-U, Test): Treffer und Zusammenstöße bleiben folgenlos; gezählt wird
 * nur der Beginn einer Berührung (ein Krater dauert sonst viele Takte) */
static bool invulnerable;
static bool shield_now, shield_prev;    /* in diesem / im vorigen Takt abgewehrt */

void game_set_invulnerable(bool on)
{
    invulnerable = on;
}

/* Absturz; false, wenn der Buggy unverwundbar ist (dann nur gezählt) */
static bool crash(int16_t bx)
{
    if (invulnerable) {
        if (!shield_now && !shield_prev)
            stats.shielded++;
        shield_now = true;
        return false;
    }
    /* Startlagen und -geschwindigkeiten: Räder 0..2, Kabine, Heck, Front */
    static const int8_t px[MAX_PARTS]  = { 6, 22, 38, 18, 8, 34 };
    static const int8_t py[MAX_PARTS]  = { 0, 0, 0, 17, 10, 10 };
    static const int8_t pdx[MAX_PARTS] = { -6, 3, 7, -2, -5, 5 };
    static const int8_t pdy[MAX_PARTS] = { 14, 19, 12, 17, 10, 12 };
    int16_t wy = GROUND->base + 4 + jump_lift(jump_t);

    for (int i = 0; i < MAX_PARTS; i++)
        parts[i] = (part_t){ (int16_t)((bx + px[i]) * 4), (int16_t)((wy + py[i]) * 4),
                             pdx[i], pdy[i], (uint8_t)(i < 3 ? 0 : i - 2), false };
    crash_t = CRASH_TIME;
    jump_t = 0;
    ufo_leaving = true;
    sec_crashed = true;
    msg_t = 0;
    stats.crashes++;
    snd_play(SFX_EXPLOSION);
    burst(bx + 22, wy + 8, 8, ROLE_PLAYER);        /* Funken */
    return true;
}

static void update_parts(void)
{
    for (int i = 0; i < MAX_PARTS; i++) {
        part_t *p = &parts[i];
        p->x4 += p->dx4;
        if (p->rest && p->kind)
            continue;                               /* Trümmer liegt still */
        int16_t floor4 = (int16_t)((gy(p->x4 / 4) + 4) * 4);
        if (p->rest) {                              /* Rad rollt über den Boden */
            p->y4 = floor4;
            continue;
        }
        p->y4 += p->dy4;
        p->dy4 -= 1;                                /* Mondschwerkraft */
        if (p->y4 < floor4) {
            p->y4 = floor4;
            if (p->dy4 < -6) {                      /* abprallen */
                /* -dy4 / 3 als 16-Bit-Rechnung: int / 3 rief __divsi3 (~100 µs) */
                p->dy4 = (int16_t)(muls_w((int16_t)-p->dy4, 86) >> 8);   /* exakt bis 127 */
                if (p->kind)
                    p->dx4 /= 2;
            } else {
                p->dy4 = 0;
                p->rest = true;
                if (p->kind)
                    p->dx4 = 0;
            }
        }
    }
}

/*
 * Nach der Explosion: zurück zum letzten Checkpoint (Wunsch des Nutzers), davor eine
 * schwarze Seite, die den Sprung der Landschaft verdeckt. Der Abschnitt entsteht neu
 * und sieht aus wie beim ersten Mal (Bombenkrater sind weg).
 */
static void goto_checkpoint(void)
{
    int32_t pos = cp_cur ? cp_cur - CP_BACK : 0;
    scroll[2] = (uint32_t)pos << 8;
    scroll[1] = scroll[2] >> 1;                     /* Berge: halbes bzw. Viertel-Tempo */
    scroll[0] = scroll[2] >> 2;
    for (int i = 0; i < MAX_OBS; i++)
        obs[i].type = OB_FREE;
    for (int i = 0; i < MAX_SHOTS; i++)
        shots[i].active = false;
    for (int i = 0; i < MAX_DEBRIS; i++)
        debris[i].life = 0;
    track_section(section, cp_cur);
    hint_c = -1;
    ufos_reset(pos, WAVE_FIRST);
    v = V_NORMAL;
}

static void respawn(void)
{
    if (--lives == 0) {
        over = true;
        return;
    }
    goto_checkpoint();
    blank_t = BLANK_TICKS;
}

void game_skip_to(uint8_t sec)
{
    section = 0;
    cp_cur = 0;
    while (section + 1 < sec) {
        section++;
        cp_cur += SECTION_LEN;
    }
    lvl_update();
    cp_next = cp_cur + SECTION_LEN;
    goto_checkpoint();
}

static int16_t utoa16(char *p, uint16_t n);

/* „Abschnitt n erledigt“ / „Bonus n“ einmal zusammensetzen und zentrieren (früher in
 * jedem Bild – zusammen mit einer einfliegenden Welle ruckelte es am Tang Nano) */
static void msg_build(uint16_t bonus)
{
    static const char a[] = "Abschnitt ", e[] = " erledigt", b[] = "Bonus ";
    int16_t n = 0;
    for (const char *p = a; *p; p++)
        msg_l1[n++] = *p;
    n += utoa16(msg_l1 + n, section);
    for (const char *p = e; *p; p++)
        msg_l1[n++] = *p;
    msg_l1[n] = 0;
    msg_x1 = (int16_t)(GDP_WIDTH / 2 - n * 6);     /* 0x22: 12 Punkte je Zeichen */
    n = 0;
    for (const char *p = b; *p; p++)
        msg_l2[n++] = *p;
    n += utoa16(msg_l2 + n, bonus);
    msg_l2[n] = 0;
    msg_x2 = (int16_t)(GDP_WIDTH / 2 - n * 3);
}

/* Buggy hat das Schild des nächsten Checkpoints erreicht: Abschnitt geschafft */
static void checkpoint(void)
{
    uint8_t lvl = speed_lvl();
    section++;
    lvl_update();
    msg_l3[0] = 0;
    if (speed_lvl() > lvl) {                        /* nächste Runde (Abschnitt 8, 11, 14) */
        static const char a[] = "Runde ", e[] = " - alles etwas schneller!";
        int16_t n = 0;
        for (const char *p = a; *p; p++)
            msg_l3[n++] = *p;
        n += utoa16(msg_l3 + n, (uint16_t)(speed_lvl() + 1));
        for (const char *p = e; *p; p++)
            msg_l3[n++] = *p;
        msg_l3[n] = 0;
        msg_x3 = (int16_t)(GDP_WIDTH / 2 - n * 3);
    }
    cp_cur = cp_next;
    cp_next += SECTION_LEN;
    uint16_t bonus = sec_crashed ? BONUS_SECTION : BONUS_SECTION + BONUS_CLEAN;
    score += bonus;
    msg_build(bonus);
    sec_crashed = false;
    msg_t = MSG_TICKS;
    stats.sections++;
    sec_waves = 0;
    /* die Welle des geschafften Abschnitts zieht ab: Sonst flogen z. B. Jäger noch in den
     * Mutterschiff-Abschnitt hinein, und ein Absturz durch sie wirkte, als ginge es im
     * falschen Abschnitt weiter (Rückmeldung des Nutzers, Tang Nano 25.11.2026) */
    if (wave)
        ufo_leaving = true;
}

/* Schuss nach oben gegen UFOs und Bomben. Er steht bei (x, y) und kam in diesem Takt
 * von y - dy: geprüft wird die ganze Strecke, sonst flöge er durch flache Ziele. */
/*
 * Bombe im Bereich [xa, xb] × [ya, yb] (Bombenmitte ± 3) abschießen: 50 Punkte, 3
 * Trümmer. Für den Schuss nach oben und seit 24.11.2026 auch für den waagerechten
 * (Wunsch des Nutzers: logisch, dass der vordere Schuss auch Bomben trifft).
 */
#define SHOT_BOMB_UP 4      /* waagerechter Schuss trifft Bomben bis so hoch darüber */
#define SHOT_BOMB_RANGE 150 /* ... und nur bis so weit vor der Abschussstelle */

static bool shot_bomb(int16_t xa, int16_t xb, int16_t ya, int16_t yb)
{
    for (int i = 0; i < MAX_BOMBS; i++) {
        bomb_t *b = &bombs[i];
        if (!b->active)
            continue;
        int16_t bxp = b->x4 >> 2, byp = b->y4 >> 2;
        if (bxp >= xa - 3 && bxp <= xb + 3 && byp >= ya - 3 && byp <= yb + 3) {
            b->active = false;
            score += 50;
            stats.bombs++;
            burst(bxp, byp, 3, ROLE_BOMB);
            snd_play(SFX_SHOT);
            return true;
        }
    }
    return false;
}

/* Rakete im Bereich [xa, xb] × [ya, yb] (Mitte der Rakete ± 4) abschießen: 100 Punkte */
static bool shot_rocket(int16_t xa, int16_t xb, int16_t ya, int16_t yb)
{
    for (int i = 0; i < MAX_ROCKETS; i++) {
        rocket_t *r = &rockets[i];
        if (!r->active)
            continue;
        int16_t x = (r->x16 >> 4) + (r->r[0] >> 1), y = (r->y16 >> 4) + (r->r[1] >> 1);
        if (x >= xa - 4 && x <= xb + 4 && y >= ya - 4 && y <= yb + 4) {
            r->active = false;
            score += 100;
            stats.rockets++;
            burst(x, y, 3, ROLE_ROCKET);
            snd_play(SFX_SHOT);
            return true;
        }
    }
    return false;
}

static void shot_air(shot_t *s)
{
    int16_t lo = s->y - s->dy, hi = s->y + s->dy;
    for (int i = 0; i < MAX_UFOS; i++) {
        ufo_t *u = &ufos[i];
        if (!u->active || u->t < 0)
            continue;
        int16_t ux = u->x4 >> 2, uy = u->y4 >> 2;
        const ufo_kind_t *k = &ufo_kinds[u->kind];
        if (s->x >= ux - k->hw && s->x <= ux + k->hw && hi >= uy - k->hy0 && lo <= uy + k->hy1) {
            s->active = false;
            if (--u->hp) {                          /* Mutterschiff: erster Treffer */
                burst(s->x, uy - k->hy0, 3, (gfx_role_t)k->role);
                snd_play(SFX_SHOT);
                return;
            }
            u->active = false;
            score += k->points;
            stats.ufos++;
            burst(ux, uy, 8, (gfx_role_t)k->role);
            snd_play(SFX_EXPLOSION);
            return;
        }
    }
    if (shot_rocket(s->x, s->x, lo, hi) || shot_bomb(s->x, s->x, lo, hi))
        s->active = false;
}

static bool shot_rammer(int16_t xa, int16_t xb, int16_t y);

static void update_shots(int32_t pos)
{
    for (int i = 0; i < MAX_SHOTS; i++) {
        shot_t *s = &shots[i];
        if (!s->active)
            continue;
        s->x += s->dx;
        s->y += s->dy;
        if (s->x > GDP_WIDTH || s->y > 236) {
            s->active = false;
            continue;
        }
        if (s->dx == 0) {                   /* nach oben: UFOs und Bomben */
            shot_air(s);
            continue;
        }
        /* nach vorn: Bomben kurz vor dem Einschlag. Bereich von der vorigen Lage bis zum
         * Ende des Strichs (12 Punkte je Takt), damit keine Bombe durchrutscht, und bis
         * SHOT_BOMB_UP über die Schusshöhe: Nur auf Schusshöhe (±3) war eine Bombe 2–3
         * Takte treffbar, praktisch nie zu schaffen (Nutzer, 24.11.2026). Erprobt mit 20,
         * 10, 5 (jeweils zu leicht: gut zwei Drittel abgefangen) -> 4 und dazu nur bis
         * SHOT_BOMB_RANGE vor der Abschussstelle: weiter vorn einschlagende Bomben (z. B.
         * der Vorhut) reißen weiter Krater */
        /* Raketen: auf ganzer Schussweite (flache kommen von vorn auf Schusshöhe) */
        if (shot_rocket(s->x - s->dx, s->x + s->dx, s->y, s->y + SHOT_BOMB_UP)) {
            s->active = false;
            continue;
        }
        int16_t xb = s->x + s->dx, lim = s->x0 + SHOT_BOMB_RANGE;
        if (xb > lim)
            xb = lim;
        if (s->x - s->dx <= xb &&
            shot_bomb(s->x - s->dx, xb, s->y, s->y + SHOT_BOMB_UP)) {
            s->active = false;
            continue;
        }
        if (shot_rammer(s->x - s->dx, s->x + s->dx, s->y)) {
            s->active = false;
            continue;
        }
        for (int k = 0; k < MAX_OBS; k++) {
            obstacle_t *o = &obs[k];
            if (o->type != OB_ROCK_S && o->type != OB_ROCK_L)
                continue;
            int16_t sx = (int16_t)(o->x - pos);
            int16_t top = gy(sx + o->w / 2) + rock_h(o->type);
            if (s->x + s->dx >= sx && s->x - s->dx <= sx + o->w && s->y <= top) {
                s->active = false;
                if (o->type == OB_ROCK_L) {
                    o->type = OB_ROCK_S;         /* großer Fels zerfällt zu kleinem */
                    o->x += (ROCK_L_W - ROCK_S_W) / 2;
                    o->w = ROCK_S_W;
                    score += 100;
                    burst(sx + o->w / 2, top, 3, ROLE_ROCK);
                    snd_play(SFX_SHOT);
                } else {
                    o->type = OB_FREE;
                    score += 100;
                    stats.rocks++;
                    burst(sx + ROCK_S_W / 2, top - 4, 6, ROLE_ROCK);
                    snd_play(SFX_EXPLOSION);
                }
                break;
            }
        }
    }
    obs_compact();
}

static void update_debris(void)
{
    for (int i = 0; i < MAX_DEBRIS; i++) {
        debris_t *d = &debris[i];
        if (!d->life)
            continue;
        d->x4 += d->dx4;
        d->y4 += d->dy4;
        d->dy4 -= 1;                        /* Mondschwerkraft */
        d->life--;
    }
}

static int32_t bomb_impact(const ufo_t *u, int32_t pos, int16_t dx4, int16_t *ticks);
static bool throw_ok(int32_t aim, int16_t fall, int32_t pos, int16_t bx);
static bool throw_span_ok(int32_t aim, int16_t half, int16_t fall, int32_t pos, int16_t bx);
static bool bomb_target_ok(int32_t wx);
static bool bomb_target_span(int32_t wx, int16_t half);

/* Geschwindigkeit um höchstens 1 je Takt zum Wunschwert ändern: Trägheit */
static int8_t steer(int8_t vel, int16_t p4, int16_t t4, int8_t vmax)
{
    int16_t want = (int16_t)(t4 - p4) >> 3;
    if (want > vmax)
        want = vmax;
    else if (want < -vmax)
        want = (int16_t)-vmax;
    if (vel < want)
        vel++;
    else if (vel > want)
        vel--;
    return vel;
}

static bool ufo_ahead(const ufo_t *u)
{
    return u->t < UFO_AHEAD;
}

static void ufo_target(ufo_t *u, int16_t bx)
{
    /* vorn: rechts vor dem Buggy (außer Schussweite), sonst bevorzugt über und vor ihm */
    int16_t lo = bx - 40, hi = bx + 260;
    if (ufo_ahead(u))
        lo = bx + BUGGY_LEN + AHEAD_MIN;
    int16_t m = ufo_kinds[u->kind].hw < 24 ? 24 : ufo_kinds[u->kind].hw;   /* ganz im Bild */
    if (lo < m)
        lo = m;
    if (hi > GDP_WIDTH - m)
        hi = GDP_WIDTH - m;
    if (lo > hi - 40)
        lo = hi - 40;                               /* Buggy ganz rechts: schmaler Streifen */
    u->tx4 = (int16_t)(rnd_range(lo, hi) * 4);
    u->ty4 = (int16_t)(rnd_range(UFO_Y_MIN, UFO_Y_MAX) * 4);
}

/* Ziel einer Rakete: Mitte des Buggys am Boden; Start unter der Mitte des Jägers */
#define ROCKET_AIM_Y 14

/*
 * Darf der Jäger jetzt schießen? Nur aus dem Bild heraus, aus ROCKET_DIST Abstand, und
 * (wie throw_ok bei den Kreiseln) nur, wenn der Buggy beim Eintreffen der Rakete
 * nicht gerade über ein Hindernis muss: Sprung und Ausweichen zugleich war in der
 * Simulation oft nicht zu schaffen. Lage beim Eintreffen: jetziges Tempo.
 */
#define ROCKET_CLEAR 60     /* so weit vor der Front frei */

static bool rocket_aim_ok(const ufo_t *u, int32_t pos, int16_t bx)
{
    int16_t ux = u->x4 >> 2;
    if (ux < 16 || ux > GDP_WIDTH - 16)
        return false;                               /* nur aus dem Bild heraus */
    /* nicht, während der feindliche Buggy warnt oder rammt: Sprung über ihn und
     * Ausweichen zugleich ist kaum zu schaffen */
    if ((rammer.state == RM_WARN && rammer.t) || rammer.state == RM_CHARGE)
        return false;
    int16_t dx = bx + BUGGY_LEN / 2 - 2 - ux, dy = (u->y4 >> 2) - 4 - (GROUND->base + ROCKET_AIM_Y);
    if (dx < 0)
        dx = (int16_t)-dx;
    if (dx < ROCKET_DIST && dy < ROCKET_DIST)
        return false;
    uint16_t d = dx > dy ? dx + ((dy * 3) >> 3) : dy + ((dx * 3) >> 3);
    int16_t t = (int16_t)(uint16_t)divu_w((uint32_t)d << 4, rocket_speed());  /* Flugzeit */
    int32_t rear = pos + (muls_w(t, (int16_t)v) >> 8) + bx - 2 - 20;
    int32_t front = rear + 20 + BUGGY_LEN + ROCKET_CLEAR;
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type != OB_FREE && o->x < front && o->x + o->w > rear)
            return false;
    }
    return true;
}

static void rocket_launch(const ufo_t *u, int16_t bx)
{
    rocket_t *r = 0;
    for (int i = 0; i < MAX_ROCKETS; i++)
        if (!rockets[i].active)
            r = &rockets[i];
    if (!r)
        return;
    int16_t ux = u->x4 >> 2, uy = (u->y4 >> 2) - ufo_kinds[u->kind].hy0;
    int16_t dx = bx + BUGGY_LEN / 2 - 2 - ux, dy = GROUND->base + ROCKET_AIM_Y - uy;
    uint16_t ax = (uint16_t)(dx < 0 ? -dx : dx), ay = (uint16_t)(dy < 0 ? -dy : dy);
    /* Länge genähert: max + 3/8 min (-3..+7 %), dann Richtung · Tempo / Länge */
    int16_t sp = rocket_speed();
    uint16_t d = ax > ay ? ax + ((ay * 3) >> 3) : ay + ((ax * 3) >> 3);
    int16_t vx = (int16_t)(uint16_t)divu_w((uint32_t)muls_w((int16_t)ax, sp), d);
    int16_t vy = (int16_t)(uint16_t)divu_w((uint32_t)muls_w((int16_t)ay, sp), d);
    r->vx16 = dx < 0 ? (int16_t)-vx : vx;
    r->vy16 = dy < 0 ? (int16_t)-vy : vy;
    r->x16 = (int16_t)(ux << 4);
    r->y16 = (int16_t)(uy << 4);
    /* Form: Schwanz 14 Punkte entgegen der Flugrichtung, Flossen 5 davor, 3 seitlich;
     * Faktoren in 1/256 bezogen auf die Länge sp des Richtungsvektors */
#define RK_F(n) ((int16_t)(uint16_t)divu_w((uint32_t)(n) * 256 + (uint16_t)(sp / 2), (uint16_t)sp))
    int16_t f14 = RK_F(14), f5 = RK_F(5), f3 = RK_F(3);
#undef RK_F
    int16_t bx16 = (int16_t)-r->vx16, by16 = (int16_t)-r->vy16;  /* rückwärts */
    int16_t tx = (int16_t)((muls_w(bx16, f14) + 128) >> 8), ty = (int16_t)((muls_w(by16, f14) + 128) >> 8);
    int16_t ax5 = (int16_t)((muls_w(bx16, f5) + 128) >> 8), ay5 = (int16_t)((muls_w(by16, f5) + 128) >> 8);
    int16_t px = (int16_t)((muls_w(by16, f3) + 128) >> 8), py = (int16_t)((muls_w((int16_t)-bx16, f3) + 128) >> 8);
    r->r[0] = (int8_t)tx;
    r->r[1] = (int8_t)ty;
    r->r[2] = (int8_t)(tx + ax5 + px);
    r->r[3] = (int8_t)(ty + ay5 + py);
    r->r[4] = (int8_t)(tx + ax5 - px);
    r->r[5] = (int8_t)(ty + ay5 - py);
    r->active = true;
    stats.rockets_fired++;
    snd_play(SFX_SHOT);
}

/* Jäger: Vorwarnung beginnen, herunterzählen, Rakete starten. ok: Buggy fährt und der
 * Jäger zieht nicht ab (sonst wird die Vorwarnung abgebrochen). */
static void hunter_fire(ufo_t *u, int32_t pos, int16_t bx, bool ok)
{
    if (u->warn) {
        if (!ok) {
            u->warn = 0;
        } else if (--u->warn == 0) {
            const ufo_kind_t *kd = &ufo_kinds[u->kind];
            if (rocket_aim_ok(u, pos, bx)) {
                rocket_launch(u, bx);
                /* Mutterschiff: danach wieder Bomben; Flaggschiff erst nach der 2. Rakete */
                if (kd->arms == ARM_MIXED && u->salvo - kd->guns + 1 < kd->rockets) {
                    u->salvo++;
                    u->bomb_wait = (uint8_t)rnd_range(10, 25);
                    return;
                }
                u->salvo = 0;
            }
            u->bomb_wait = (uint8_t)(kd->rockets > 1 ? rnd_range(30, 50) : rnd_range(50, 100));
        }
        return;
    }
    if (!ok || u->bomb_wait || (rnd() & 0x0F0) || !rocket_aim_ok(u, pos, bx))
        return;
    int n = 0;                                      /* unterwegs oder angekündigt */
    for (int i = 0; i < MAX_ROCKETS; i++)
        n += rockets[i].active;
    for (int i = 0; i < MAX_UFOS; i++)
        n += ufos[i].active && ufos[i].warn;
    if (n < MAX_ROCKETS)
        u->warn = ROCKET_WARN;
}

/*
 * Sorte des i-ten UFOs einer Welle im aktuellen Abschnitt: 1 Untertassen, 2 Kreisel,
 * 3 Jäger, 4 Mutterschiff; ab 5 Kreisel/Jäger/Mutterschiff mit feindlichem Buggy, und
 * ab 8 wiederholen sich 5–7 in Runden, jede etwas schneller (speed_lvl; Wunsch des
 * Nutzers 25.11.2026 statt der früher geplanten Mischung zweier Sorten).
 */
static uint8_t wave_kind(int i)
{
    static const uint8_t first[4] = { UK_SAUCER, UK_SPINNER, UK_HUNTER, UK_MOTHER };
    static const uint8_t cycle[3] = { UK_SPINNER, UK_HUNTER, UK_MOTHER };
    (void)i;
    if (section < 4)
        return first[section];
    return cycle[divu_w((uint16_t)(section - 4), 3) >> 16];     /* 5–7, 8–10, … */
}

static void wave_start(int32_t pos, int16_t bx)
{
    int n = pos - cp_cur < WAVE_BIG ? 2 : 3;
    uint8_t kind = wave_kind(0);
    if (kind == UK_MOTHER) {                        /* nur eines: erst klein, dann Flaggschiff */
        n = 1;
        if (sec_waves)
            kind = UK_FLAG;
    }
    sec_waves++;
    for (int i = 0; i < n; i++) {
        ufo_t *u = &ufos[i];
        u->active = true;
        u->kind = kind;
        u->t = (int16_t)(-45 * i);                  /* nacheinander einfliegen */
        u->x4 = (GDP_WIDTH + 16) * 4;               /* von rechts */
        u->y4 = (int16_t)(rnd_range(185, 215) * 4);
        u->vx = -UFO_VX;
        u->vy = 0;
        u->bomb_wait = 40;
        u->warn = 0;
        u->right = false;
        u->dir = HUNTER_LEFT;
        u->hp = ufo_kinds[u->kind].hits;
        u->salvo = 0;
        ufo_target(u, bx);
    }
    wave = true;
}

/* alive: Buggy fährt (sonst nur abziehen, keine neuen Wellen, keine Bomben) */
static void update_ufos(int32_t pos, int16_t bx, bool alive)
{
    bool any = false;
    for (int i = 0; i < MAX_UFOS; i++) {
        ufo_t *u = &ufos[i];
        if (!u->active)
            continue;
        any = true;
        if (++u->t <= 0)
            continue;                               /* noch nicht eingeflogen */
        bool leaving = ufo_leaving || u->t > (u->kind >= UK_MOTHER ? MOTHER_STAY : UFO_STAY);
        bool ahead = ufo_ahead(u);
        if (leaving) {
            u->tx4 = u->x4;
            u->ty4 = 300 * 4;
        } else {
            int16_t dx = u->tx4 - u->x4, dy = u->ty4 - u->y4;
            /* neues Ziel: erreicht, Phasenwechsel, oder der Buggy rückt dem Ziel eines
             * UFOs der Vorhut zu nahe (Gasgeben) */
            if ((dx > -32 && dx < 32 && dy > -24 && dy < 24) || u->t == UFO_AHEAD ||
                (ahead && (u->tx4 >> 2) < bx + BUGGY_LEN + AHEAD_MIN - 20))
                ufo_target(u, bx);
        }
        const ufo_kind_t *kd = &ufo_kinds[u->kind];
        u->vx = steer(u->vx, u->x4, u->tx4, (int8_t)(kd->vmax + speed_lvl()));
        u->vy = steer(u->vy, u->y4, u->ty4, UFO_VY);
        u->x4 += u->vx;
        u->y4 += u->vy;
        if (u->vx > 3)
            u->right = true;                        /* Spitze in Flugrichtung (Jäger) */
        else if (u->vx < -3)
            u->right = false;
        if ((u->t & 3) == 0 && u->dir != (u->right ? HUNTER_RIGHT : HUNTER_LEFT))
            u->dir += u->right ? 1 : -1;            /* Wenden: eine Ansicht je 4 Takte */
        if (u->y4 > 270 * 4) {
            u->active = false;                      /* abgezogen */
            continue;
        }
        if (u->bomb_wait)
            u->bomb_wait--;
        if (kd->arms == ARM_ROCKET || (kd->arms == ARM_MIXED && u->salvo >= kd->guns)) {
            hunter_fire(u, pos, bx, alive && !leaving);
            continue;
        }
        int16_t ux = u->x4 >> 2;
        /* vorn: häufiger und nur, solange es weit genug vor dem Buggy ist */
        /* Werfer (Kreisel) aus dem ganzen Bereich rechts vom Buggy: ob es passt, sagt
         * throw_ok() */
        bool drop = ahead ? ux >= bx + BUGGY_LEN + 40 && (rnd() & 0x0F0) == 0
                          : ux >= bx && (kd->throw_dx4 || kd->guns > 2 || ux <= bx + 200) &&
                            (rnd() & (kd->guns > 2 ? 0x070
                                      : kd->throw_dx4 || kd->arms == ARM_MIXED ? 0x0F0 : 0x1F0)) == 0;
        int32_t aim = 0;
        int16_t fall = 0;
        /* Wurf: Drift mit dem UFO, Kreisel zusätzlich zum Buggy hin */
        int16_t dx4 = (int16_t)(u->vx >> 2);
        if (kd->throw_dx4)
            dx4 += ux > bx + BUGGY_LEN / 2 ? -kd->throw_dx4 : kd->throw_dx4;
        if (kd->guns > 2) {
            /* Flaggschiff: Bombenteppich aus allen drei Kanonen zugleich, senkrecht; die
             * Krater verschmelzen zu einem großen (bis CRATER_MAX, ein Sprung). Nette
             * Regeln für die ganze Breite und Abstand vor dem Buggy wie bei Würfen; passt
             * er nicht, eine einzelne Bombe aus der Mitte wie beim kleinen. */
            if (!alive || leaving || u->bomb_wait || !drop)
                continue;
            int32_t a = bomb_impact(u, pos, dx4, &fall);
            int free = 0;
            for (int k = 0; k < MAX_BOMBS; k++)
                free += !bombs[k].active;
            int g0 = 0, g1 = -1;
            if (free >= 3 && bomb_target_span(a, FLAG_SPAN) &&
                throw_span_ok(a, FLAG_SPAN, fall, pos, bx))
                g0 = -1, g1 = 1;
            else if (bomb_target_ok(a))
                g1 = 0;
            for (int g = g0; g <= g1; g++)
                for (int k = 0; k < MAX_BOMBS; k++) {
                    bomb_t *b = &bombs[k];
                    if (b->active)
                        continue;
                    *b = (bomb_t){ (int16_t)(u->x4 + g * FLAG_GUN * 4),
                                   (int16_t)(u->y4 - kd->drop * 4), dx4, 0, true,
                                   a + g * FLAG_GUN };
                    break;
                }
            if (g1 >= g0) {
                if (g1 > g0)
                    stats.carpets++;
                u->salvo = kd->guns;
                u->bomb_wait = (uint8_t)rnd_range(20, 40);
            }
            continue;
        }
        /* Mutterschiff: abwechselnd aus der linken und der rechten Kanone; Flaggschiff
         * links, Mitte, rechts */
        int16_t gun = kd->arms != ARM_MIXED ? 0 : u->salvo ? MOTHER_GUN : -MOTHER_GUN;
        if (alive && !leaving && !u->bomb_wait && drop &&
            bomb_target_ok(aim = bomb_impact(u, pos, dx4, &fall) + gun) &&
            (!kd->throw_dx4 || throw_ok(aim, fall, pos, bx))) {
            for (int k = 0; k < MAX_BOMBS; k++) {
                bomb_t *b = &bombs[k];
                if (b->active)
                    continue;
                /* unter dem Rumpf; Mutterschiffe an der Kanonenspitze */
                *b = (bomb_t){ (int16_t)(u->x4 + gun * 4), (int16_t)(u->y4 - kd->drop * 4),
                               dx4, 0, true, aim };
                u->salvo++;
                if (kd->arms == ARM_MIXED)          /* Salve: nächste Bombe gleich danach */
                    u->bomb_wait = (uint8_t)(u->salvo < kd->guns ? rnd_range(15, 25)
                                                                 : rnd_range(30, 60));
                else
                    u->bomb_wait = (uint8_t)(ahead || kd->throw_dx4 ? rnd_range(45, 90)
                                                                    : rnd_range(60, 120));
                break;
            }
        }
    }
    if (!any && wave) {                             /* Welle vorbei */
        wave = ufo_leaving = false;
        next_wave = pos + rnd_range(WAVE_GAP_MIN, WAVE_GAP_MAX);
    }
    if (alive && !wave && pos >= next_wave && !msg_t)   /* nicht unter der Einblendung */
        wave_start(pos, bx);
}

/*
 * Wo schlüge eine jetzt geworfene Bombe auf (Weltkoordinate)? Fallzeit: 12 Takte
 * Beschleunigung (~19 Punkte), dann 3 Punkte je Takt (schnellere Runden: Tabellen
 * bomb_*_tab); dazu Drift und Bildlauf.
 */
static int32_t bomb_impact(const ufo_t *u, int32_t pos, int16_t dx4, int16_t *ticks)
{
    uint8_t l = speed_lvl();
    /* Start an der Abwurfstelle (Kanonen der Mutterschiffe tiefer als der Rumpf) */
    int16_t h = (int16_t)((u->y4 >> 2) - ufo_kinds[u->kind].drop) - GROUND->base, acc = bomb_acc_tab[l];
    int16_t n = h <= acc ? 8
              : (int16_t)(bomb_vt_tab[l] + (muls_w((int16_t)(h - acc), bomb_rcp_tab[l]) >> 8));
    *ticks = n;
    int16_t drift = (int16_t)(muls_w(dx4, n) >> 2);
    return pos + (u->x4 >> 2) + drift + (muls_w(n, (int16_t)v) >> 8);
}

/*
 * Geworfene Bomben (Kreisel) fliegen dem Buggy entgegen und landeten in der Simulation
 * oft genau dort, wo er gerade aufsetzt – der Krater entstand, während er in der Luft
 * war: unlösbar. Deshalb nur werfen, wenn der Krater beim Einschlag mindestens
 * THROW_SAFE vor der Front des Buggys liegt (Zeit zum Reagieren) oder ganz hinter ihm.
 * Die Lage des Buggys beim Einschlag: jetziges Tempo, Fallzeit fall Takte.
 */
#define THROW_SAFE  80

static bool throw_span_ok(int32_t aim, int16_t half, int16_t fall, int32_t pos, int16_t bx)
{
    int32_t rear = pos + (muls_w(fall, (int16_t)v) >> 8) + bx - 2;
    int32_t a = aim - half, b = aim + half;
    return a >= rear + BUGGY_LEN + THROW_SAFE || b < rear - 8;
}

static bool throw_ok(int32_t aim, int16_t fall, int32_t pos, int16_t bx)
{
    return throw_span_ok(aim, BOMB_CRATER_W / 2, fall, pos, bx);
}

/*
 * Netter Bombenwurf: nur, wenn der neue Krater mindestens BOMB_SPACE von jedem Hindernis
 * entfernt läge – dazwischen kann man immer landen und neu abspringen. Einen Felsen
 * direkt zu treffen ist erlaubt (er wird zum gleich großen Krater).
 */
static bool bomb_target_ok(int32_t wx)
{
    return bomb_target_span(wx, BOMB_CRATER_W / 2);
}

/* dasselbe für einen Einschlag der halben Breite half (Bombenteppich: kein Felsentreffer) */
static bool bomb_target_span(int32_t wx, int16_t half)
{
    int32_t a = wx - half, b = wx + half;
    bool ok = true;
    /* Feindlicher Buggy: kein Krater vor ihm (Nutzer: die Kreisel nahmen ihn einem
     * sonst ab), nur hinter ihm; auch nicht in eine Ramm-Strecke, aus der er noch kommt
     * (sonst springt der Buggy über den Krater, und er zerschellt dahinter) */
    if (rammer.state != RM_OFF && b > ground_pos() + rammer.x - 16)
        return false;
    for (int k = 0; k < n_zones; k++)
        if (b > ram_zone[k] && a < ram_zone[k] + RAM_ZONE)
            return false;
    /* das Checkpoint-Schild bleibt heil (Krater reichen bis unter seine Oberkante) */
    if ((cp_cur && a < cp_cur + SIGN_W + 16 && b > cp_cur - 16) ||
        (a < cp_next + SIGN_W + 16 && b > cp_next - 16))
        return false;
    for (int k = 0; k < MAX_BOMBS; k++) {           /* Krater, die gerade fallen */
        int32_t d = bombs[k].aim - wx;
        if (bombs[k].active && d < half + BOMB_CRATER_W / 2 + BOMB_SPACE &&
            d > -(half + BOMB_CRATER_W / 2 + BOMB_SPACE))
            return false;
    }
    /* Bombenteppich darf genau ein Hindernis treffen (Krater oder Felsen), wenn es ganz
     * unter ihm liegt: es wird zum Großkrater (bis CRATER_MAX) */
    int hit = -1;
    if (half > BOMB_CRATER_W / 2)
        for (int k = 0; k < MAX_OBS; k++) {
            const obstacle_t *o = &obs[k];
            if (o->type == OB_FREE || o->x >= b || o->x + o->w <= a)
                continue;
            /* nur eines, und ganz innerhalb: sonst entstünden Krater über mehr als
             * 2·FLAG_SPAN, nicht mehr mit einem Sprung zu nehmen (Simulation) */
            if (hit >= 0 || o->x < a || o->x + o->w > b)
                return false;
            hit = k;
        }
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_FREE || k == hit)
            continue;
        if (half == BOMB_CRATER_W / 2 && o->type != OB_CRATER &&
            wx >= o->x - BOMB_NEAR && wx <= o->x + o->w + BOMB_NEAR)
            return true;
        if (o->x < b + BOMB_SPACE && o->x + o->w + BOMB_SPACE > a)
            ok = false;
    }
    return ok && b + BOMB_SPACE < next_spawn;
}

/* obs kompakt und nach x sortiert (wenige Einträge: Einfügesortieren) */
static void obs_sort(void)
{
    obs_compact();
    for (int i = 1; i < MAX_OBS && obs[i].type != OB_FREE; i++)
        for (int j = i; j > 0 && obs[j - 1].x > obs[j].x; j--) {
            obstacle_t t = obs[j - 1];
            obs[j - 1] = obs[j];
            obs[j] = t;
        }
}

/*
 * Bombe schlägt an Weltkoordinate wx ein. Felsen auf oder dicht neben dem Einschlag
 * zerbrechen und werden Teil des Kraters. Liegt ein Krater dort, wächst er um den
 * Einschlag (höchstens CRATER_MAX), sonst entsteht ein neuer. Nachbarn werden nicht
 * überlappt. rear = Weltkoordinate des Buggy-Hecks: Ein Krater ganz dahinter gilt als
 * überwunden (sonst gäbe es geschenkte Punkte).
 * Rückgabe: true, wenn ein Felsen getroffen wurde (dann keine eigenen Bombentrümmer).
 */
static bool bomb_crater(int32_t wx, int32_t pos, int32_t rear)
{
    int32_t a = wx - BOMB_CRATER_W / 2, b = a + BOMB_CRATER_W;
    int prim = -1;                                  /* nächster Krater am Einschlag */
    int32_t best = 0x7FFFFFFFL;

    /* Felsen getroffen: zerbricht, an seiner Stelle ein Krater gleicher Breite –
     * das Hindernis wird anders, aber nicht größer (Wunsch des Nutzers) */
    for (int k = 0; k < MAX_OBS; k++) {
        obstacle_t *o = &obs[k];
        if ((o->type == OB_ROCK_S || o->type == OB_ROCK_L) &&
            wx >= o->x - BOMB_NEAR && wx <= o->x + o->w + BOMB_NEAR) {
            int16_t sx = (int16_t)(o->x - pos) + o->w / 2;
            burst(sx, gy(sx) + rock_h(o->type) / 2, 5, ROLE_ROCK);
            o->type = OB_CRATER;
            o->passed = o->passed || o->x + o->w < rear;
            stats.rock_cratered++;
            return true;
        }
    }

    for (int k = 0; k < MAX_OBS; k++) {
        obstacle_t *o = &obs[k];
        if (o->type == OB_FREE || o->x > b + BOMB_NEAR || o->x + o->w < a - BOMB_NEAR)
            continue;
        if (o->type == OB_CRATER) {
            int32_t d = o->x + o->w / 2 - wx;
            if (d < 0)
                d = -d;
            if (d < best) {
                best = d;
                prim = k;
            }
        }
    }

    if (prim >= 0) {                                /* Krater wächst */
        const obstacle_t *o = &obs[prim];
        if (o->x < a)
            a = o->x;
        if (o->x + o->w > b)
            b = o->x + o->w;
        if (b - a > CRATER_MAX) {                   /* nur zur Einschlagseite hin */
            if (wx >= o->x + o->w / 2)
                b = a + CRATER_MAX;
            else
                a = b - CRATER_MAX;
        }
    } else if (b - a > CRATER_MAX) {
        a = wx - CRATER_MAX / 2;
        b = a + CRATER_MAX;
    }

    /* nicht in Nachbarn und nicht in die noch nicht erzeugte Strecke hineinwachsen */
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (k == prim || o->type == OB_FREE)
            continue;
        if (o->x + o->w / 2 < wx) {
            if (o->x + o->w + CRATER_GAP > a)
                a = o->x + o->w + CRATER_GAP;
        } else if (o->x - CRATER_GAP < b) {
            b = o->x - CRATER_GAP;
        }
    }
    if (b > next_spawn - CRATER_GAP)
        b = next_spawn - CRATER_GAP;
    /* ... und nicht ins Schild (falls eine Bombe doch dort landet) */
    for (int c = 0; c < 2; c++) {
        int32_t cp = c ? cp_next : cp_cur;
        if (!cp)
            continue;
        if (cp + SIGN_W / 2 < wx) {
            if (cp + SIGN_W + SIGN_GAP > a)
                a = cp + SIGN_W + SIGN_GAP;
        } else if (cp - SIGN_GAP < b) {
            b = cp - SIGN_GAP;
        }
    }

    if (prim >= 0) {
        obstacle_t *o = &obs[prim];
        if (b - a > o->w) {
            o->passed = o->passed && b < rear;
            o->x = a;
            o->w = (uint8_t)(b - a);
            stats.bomb_grown++;
        }
    } else if (b - a >= 10) {
        obs_compact();
        if (obs[MAX_OBS - 1].type == OB_FREE) {
            obs[MAX_OBS - 1] = (obstacle_t){ a, OB_CRATER, (uint8_t)(b - a), b < rear };
            stats.bomb_craters++;
        }
    }
    obs_sort();
    return false;
}

/* Höhe der Oberfläche bei x (Weltkoordinate wx): Boden, auf Felsen in der Mitte volle
 * Felshöhe, an den Flanken die halbe */
static int16_t surface(int16_t x, int32_t wx)
{
    int16_t g = gy(x);
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if ((o->type != OB_ROCK_S && o->type != OB_ROCK_L) || wx < o->x || wx > o->x + o->w)
            continue;
        int16_t d = (int16_t)(wx - o->x) - o->w / 2;
        if (d < 0)
            d = -d;
        g += d < o->w / 4 ? rock_h(o->type) : rock_h(o->type) / 2;
        break;
    }
    return g;
}

/* Raketen fliegen; true, wenn eine den Buggy getroffen hat. Am Boden: kein Krater. */
static bool update_rockets(int32_t pos, int16_t bx, int16_t lift, bool alive)
{
    bool hit = false;
    int16_t bot = GROUND->base + lift - 2, top = GROUND->base + lift + 26;
    for (int i = 0; i < MAX_ROCKETS; i++) {
        rocket_t *r = &rockets[i];
        if (!r->active)
            continue;
        r->x16 += r->vx16;
        r->y16 += r->vy16;
        int16_t x = r->x16 >> 4, y = r->y16 >> 4;
        if (x < -16 || x > GDP_WIDTH + 16 || y > 270) {
            r->active = false;
            continue;
        }
        if (alive && x >= bx - 2 && x <= bx + BUGGY_LEN - 2 && y >= bot && y <= top) {
            r->active = false;
            hit = true;
            continue;
        }
        if (x >= 0 && x < GDP_WIDTH && y <= surface(x, pos + x)) {
            r->active = false;
            snd_play(SFX_EXPLOSION);
            burst(x, y + 2, 3, ROLE_ROCKET);
        }
    }
    return hit;
}

/* Feindlicher Buggy zerstört (Schuss, Hindernis, Zusammenstoß) */
static void rammer_explode(void)
{
    rammer.state = RM_OFF;
    burst(rammer.x + 17, gy(rammer.x + 17) + 10, 6, ROLE_RAMMER);
    snd_play(SFX_EXPLOSION);
}

/* Schuss nach vorn: Strich von xa bis xb auf Höhe y */
static bool shot_rammer(int16_t xa, int16_t xb, int16_t y)
{
    if (rammer.state == RM_OFF)
        return false;
    int16_t g = gy(rammer.x + 17);
    if (xb < rammer.x - 2 || xa > rammer.x + 36 || y < g || y > g + 16)
        return false;
    score += RAM_POINTS;
    stats.rammers_shot++;
    rammer_explode();
    return true;
}

/* Ist vor dem Buggy Platz für Vorwarnung, Sprung und Landung (jetziges Tempo)? */
static bool ram_room(int32_t pos, int16_t bx)
{
    /* Takte bis zur Landung · Tempo (1/256 Punkt je Takt): Warnung, bis zu 18 Takte bis
     * zum Absprung, Sprung mit Reserve -> (50 + 18 + 34) · v / 256 */
    int16_t need = (int16_t)(muls_w((int16_t)(RAM_WARN + 52), (int16_t)(v >> 2)) >> 6);
    int16_t lo = bx - 2, hi = bx + BUGGY_LEN + need + 8;
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_FREE)
            continue;
        int16_t sx = (int16_t)(o->x - pos);
        if (sx + o->w > lo && sx < hi)
            return false;
    }
    return true;
}

/*
 * Feindlicher Buggy: erscheinen (Ramm-Strecke), fahren, an Hindernissen zerschellen,
 * rammen. true = Zusammenstoß mit dem Buggy (Absturz; er ist dann auch kaputt).
 */
static bool update_rammer(int32_t pos, int16_t bx, int16_t lift)
{
    rammer_t *r = &rammer;
    if (r->state == RM_OFF) {
        /* Ramm-Strecke: erscheinen, sobald das Hindernis davor links aus dem Bild ist */
        while (n_zones && ram_zone[0] + RAM_ZONE < pos + bx) {
            for (int i = 1; i < n_zones; i++)          /* zu spät: verwerfen */
                ram_zone[i - 1] = ram_zone[i];
            n_zones--;
        }
        if (!n_zones || ram_zone[0] >= pos - 44)
            return false;
        for (int i = 1; i < n_zones; i++)
            ram_zone[i - 1] = ram_zone[i];
        n_zones--;
        r->x = -40;
        r->state = RM_SNEAK;
        r->t = 0;
        r->bx = bx;
        stats.rammers++;
    }
    int16_t follow = r->state == RM_AHEAD ? 0 : bx - r->bx;   /* Tempoänderung mitgehen */
    int16_t lurk = bx - 2 - RAM_LURK - 36;
    r->bx = bx;
    r->t++;
    switch (r->state) {
    case RM_SNEAK: {
        int16_t step = (lurk - r->x) >> 3;
        r->x += follow + (step < RAM_SNEAK ? RAM_SNEAK : step > 8 ? 8 : step);
        if (r->x >= lurk) {
            r->x = lurk;
            r->state = RM_WARN;
            r->t = 0;
        }
        break;
    }
    case RM_WARN:
        r->x = lurk;
        /* nicht ganz zu sehen oder kein Platz zum Landen: lauern (t = 0: Licht aus) */
        if (r->x < 2 || (r->t == 1 && !ram_room(pos, bx)))
            r->t = 0;
        else if (r->t >= RAM_WARN) {
            r->state = RM_CHARGE;
            r->t = 0;
        }
        break;
    case RM_CHARGE:
        r->x += follow + ram_charge();
        if (r->x - 2 > bx + 46) {
            r->state = RM_AHEAD;
            hint_done |= HINT_RAMMER;               /* „SPRINGEN!“ nicht mehr nötig */
        }
        break;
    default:                                        /* RM_AHEAD: fährt davon */
        r->x += ram_charge();
        if (r->x - 2 > GDP_WIDTH) {
            r->state = RM_OFF;
            return false;
        }
        break;
    }
    /* Hindernisse: Rad im Krater -> zerschellt (Krater bleibt); Felsen -> beide kaputt */
    for (int k = 0; k < MAX_OBS; k++) {
        obstacle_t *o = &obs[k];
        if (o->type == OB_FREE)
            continue;
        int16_t sx = (int16_t)(o->x - pos);
        if (o->type == OB_CRATER) {
            for (int w = 4; w <= 24; w += 20) {
                int16_t cx = r->x + w;
                if (cx > sx + 3 && cx < sx + o->w - 3) {
                    stats.rammers_lost++;
                    rammer_explode();
                    return false;
                }
            }
        } else if (r->x + 36 > sx && r->x - 2 < sx + o->w) {
            burst(sx + o->w / 2, gy(sx + o->w / 2) + rock_h(o->type) - 4, 5, ROLE_ROCK);
            o->type = OB_FREE;
            obs_compact();
            stats.rammers_lost++;
            rammer_explode();
            return false;
        }
    }
    /* Zusammenstoß: überlappt und der Buggy nicht hoch genug */
    if (r->x + 36 > bx - 2 && r->x - 2 < bx + 46 && lift < RAM_H) {
        stats.rammer_hits++;
        rammer_explode();
        return true;
    }
    return false;
}

/* Wunschverschiebung des Buggys im Bild: Platz zum Lauern hinter ihm, solange ein
 * feindlicher Buggy kommt oder lauert/rammt */
static int16_t view_target(void)
{
    if (rammer.state == RM_OFF || rammer.state == RM_AHEAD)
        return 0;
    int16_t d = RAM_VIEW - buggy_base_x(v);
    return d > 0 ? d : 0;
}

/* Wie weit rückt der Buggy durch view_shift in t Takten nach rechts (Punkte)? */
static int16_t view_drift(int16_t t)
{
    int16_t d = view_target() - view_shift;
    if (d > t) d = t;
    if (d < -t) d = (int16_t)-t;
    return d;
}

/* Bomben fallen; true, wenn eine den Buggy getroffen hat */
static bool update_bombs(int32_t pos, int16_t bx, int16_t lift, bool alive)
{
    bool hit = false;
    int16_t bot = GROUND->base + lift - 2, top = GROUND->base + lift + 26;
    int16_t vt = bomb_vt_tab[speed_lvl()];          /* Endtempo der Runde */
    for (int i = 0; i < MAX_BOMBS; i++) {
        bomb_t *b = &bombs[i];
        if (!b->active)
            continue;
        b->x4 += b->dx4;
        b->y4 += b->dy4;
        if (b->dy4 > -vt)
            b->dy4--;                               /* fällt schneller, bis 3 Punkte/Takt */
        int16_t x = b->x4 >> 2, y = b->y4 >> 2;
        if (x < -8 || x > GDP_WIDTH + 8) {
            b->active = false;
            continue;
        }
        if (alive && x >= bx - 2 && x <= bx + BUGGY_LEN - 2 && y >= bot && y <= top) {
            b->active = false;
            hit = true;
            continue;
        }
        /* Aufschlag am Boden oder schon auf einem Felsen */
        int32_t wx = pos + x;
        int16_t g = surface(x, wx);
        if (y <= g) {
            b->active = false;
            snd_play(SFX_EXPLOSION);
            bool rock = alive && x >= 0 && x < GDP_WIDTH && bomb_crater(wx, pos, pos + bx - 2);
            /* Felstreffer: nur die Felstrümmer – 9 Trümmerstriche (je ~80 µs) ließen die
             * Demo auf dem Tang Nano über die Bilddauer kommen (24.11.2026) */
            if (!rock)
                burst(x, g + 2, 4, ROLE_BOMB);
        }
    }
    return hit;
}

/* Hindernis unter der Einblendung (Mitte hint_c), sonst NULL */
static const obstacle_t *hint_obstacle(void)
{
    if (hint_c < 0)
        return 0;
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type != OB_FREE && o->x <= hint_c && hint_c <= o->x + o->w)
            return o;
    }
    return 0;
}

/* Einblendung beenden, wenn überwunden/zerstört; sonst die nächste wählen, sobald das
 * erste Hindernis eines noch nicht gezeigten Typs ins Bild kommt */
static void update_hint(int32_t pos)
{
    const obstacle_t *h = hint_obstacle();
    if (h && !h->passed)
        return;
    hint_c = -1;
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_FREE || o->passed)
            continue;
        if (o->x - pos > GDP_WIDTH - 24)
            break;                                  /* noch nicht im Bild (sortiert) */
        if (!(hint_done & (1 << o->type))) {
            hint_done |= (uint8_t)(1 << o->type);
            hint_c = o->x + o->w / 2;
            return;
        }
    }
}

void game_update(uint8_t act)
{
    if (over)
        return;
    shield_prev = shield_now;
    shield_now = false;
    if (blank_t) {
        blank_t--;
        return;
    }
    if (msg_t)
        msg_t--;
    if (extra_t)
        extra_t--;
    if (score >= extra_at && !backdrop) {           /* Extraleben */
        extra_at += EXTRA_LIFE;
        if (lives < LIVES_MAX) {                    /* bei 9 keins mehr, auch keine Einblendung */
            lives++;
            extra_t = EXTRA_TICKS;
            stats.extra_lives++;
        }
    }
    update_debris();

    int32_t pos = ground_pos();
    int16_t bx = buggy_x_for(v);

    if (crash_t) {
        update_parts();
        update_shots(pos);                  /* schon abgefeuerte Schüsse fliegen weiter */
        update_ufos(pos, bx, false);
        update_bombs(pos, bx, 0, false);
        update_rockets(pos, bx, 0, false);
        if (--crash_t == 0)
            respawn();
        return;                             /* Strecke steht während der Explosion */
    }

    /* Räder zu Beginn des Takts am Boden? Die Kraterprüfung muss diesen Zustand nehmen:
     * Sonst entkam man einem Krater, indem man beim Aufsetzen sofort wieder sprang. */
    bool grounded = jump_t == 0;

    /* Steuerung */
    int32_t v_target = (act & ACT_FASTER) ? V_MAX : (act & ACT_SLOWER) ? V_MIN : V_NORMAL;
    v = ease(v, v_target);
    if ((act & ACT_JUMP) && jump_t == 0) {
        jump_t = GAME_TICK;
        snd_play(SFX_JUMP);
    }
    int16_t lift = jump_lift(jump_t);
    if (act & ACT_FIRE) {
        fire(bx + 48, GROUND->base + 8 + lift, 12, 0);     /* nach vorn, flach */
        fire(bx + 18, GROUND->base + 30 + lift, 0, 8);     /* nach oben */
        snd_play(SFX_SHOT);
    }

    /* Bildlauf und Sprungzeit rechnet game_frame() je angezeigtem Bild */
    lift = jump_lift(jump_t);
    pos = ground_pos();
    {
        int16_t want = view_target();
        if (view_shift < want)
            view_shift++;
        else if (view_shift > want)
            view_shift--;
    }
    bx = buggy_x_for(v);

    if (!backdrop)
        obs_spawn(pos);
    update_shots(pos);
    update_ufos(pos, bx, !backdrop);                /* Kulisse: keine Wellen */
    if (update_bombs(pos, bx, lift, true) && crash(bx)) {
        stats.bomb_hits++;
        return;
    }
    if (update_rockets(pos, bx, lift, true) && crash(bx)) {
        stats.rocket_hits++;
        return;
    }
    if (!backdrop && update_rammer(pos, bx, lift) && crash(bx))
        return;

    /* Zusammenstöße und Punkte */
    for (int k = 0; k < MAX_OBS; k++) {
        obstacle_t *o = &obs[k];
        if (o->type == OB_FREE)
            continue;
        int16_t sx = (int16_t)(o->x - pos);
        if (o->type == OB_CRATER) {
            if (grounded) {
                for (int w = 0; w < 3; w++) {
                    int16_t cx = bx + wheel_x[w];
                    if (cx > sx + 3 && cx < sx + o->w - 3) {
                        if (crash(bx))
                            return;
                        break;                      /* unverwundbar: einmal je Takt */
                    }
                }
            }
        } else {
            bool overlap = bx + BUGGY_LEN - 2 > sx && bx - 2 < sx + o->w;
            if (overlap && lift < rock_h(o->type) - 2 && crash(bx))
                return;
        }
        if (!o->passed && sx + o->w < bx - 2) {
            o->passed = true;
            score += 50;                    /* überwunden */
            if (o->type == OB_CRATER)
                stats.craters++;
            else
                stats.passed++;
        }
        if (sx + o->w < -16)
            o->type = OB_FREE;
    }
    obs_compact();
    update_hint(pos);
    if (!backdrop && pos + bx + BUGGY_LEN / 2 >= cp_next + SIGN_W / 2)
        checkpoint();
}

void game_frame(uint8_t dt)
{
    if (over || crash_t || blank_t)
        return;                             /* Strecke steht während der Explosion */
    /* Bodentempo v gilt je 50-Hz-Takt: Anteil dt/6, Ebene speed/4 -> speed*v*dt/24.
     * speed*v <= 6144, mal dt <= 36864: passt in 16 Bit ohne Vorzeichen (mulu/divu). */
    for (unsigned k = 0; k < N_LAYERS; k++)
        scroll[k] += (uint16_t)((uint16_t)(layers[k].speed * (uint16_t)v) * dt) / 24u;
    if (jump_t) {
        jump_t += dt;
        if (jump_t >= JUMP_TIME)
            jump_t = 0;
    }
}

/*
 * Sprungplanung des Autopiloten. Für jedes Hindernis: Strecke (Punkte), bis seine Gefahr
 * beginnt (in) bzw. endet (out), und das nötige Luftfenster [a, e] in Takten nach dem
 * Absprung. Krater: kein Rad (6/22/38) am Boden zwischen Rand + 3; Felsen: Überlappung
 * mit dem Aufbau (-2..46), solange der Sprung niedriger als Felshöhe - 2 ist
 * (jump_lift: t·(32-t)/8 -> klein ab Takt 3, groß ab Takt 4). Spielraum: Im Takt des
 * Absprungs gelten die Räder noch als am Boden, in Takt 31 wieder; dazu je ein Takt
 * Reserve (Tempo ändert sich während des Sprungs leicht).
 */
static void ap_danger(const obstacle_t *o, int16_t r, int16_t *in, int16_t *out,
                      int8_t *a, int8_t *e)
{
    if (o->type == OB_CRATER) {
        *in = r - (wheel_x[2] - 3);
        *out = r + o->w - (wheel_x[0] + 3);
        *a = 2;
        *e = 28;
    } else {
        *in = r - (BUGGY_LEN - 2);
        *out = r + o->w + 2;
        *a = o->type == OB_ROCK_L ? 5 : 4;
        *e = (int8_t)(JUMP_FRAMES - *a);
    }
}

/*
 * Strecke (1/256 Punkt), um die ein Hindernis in T Takten relativ zum Buggy näher kommt,
 * wenn keine Tempotaste gedrückt ist. Der Buggy gleitet dann zu V_NORMAL zurück
 * (über 100 % je Takt 1/32 des Abstands, darunter 1/16) und wandert dabei im Bild
 * (buggy_x_for: 138/512 bzw. 48/256 Punkte je Tempoeinheit). Geschlossen gerechnet:
 *   über 100 %:  T·Vn + (v-Vn)·(1-q^T)·(32/256 - 138/512),   q = 31/32  -> Faktor -37/256
 *   unter 100 %: T·Vn + (Vn-v)·(1-q^T)·(48/256 - 16/256),    q = 15/16  -> Faktor  32/256
 * Ausrollen von hoher Fahrt bringt die Hindernisse also langsamer heran als 100 %.
 * Tabellen: 256·(1-q^T) für T = 0..32.
 */
static const uint8_t ease32[33] = { 0, 8, 16, 23, 31, 38, 44, 51, 57, 64, 70, 75, 81, 87, 92,
    97, 102, 107, 111, 116, 120, 125, 129, 133, 137, 140, 144, 147, 151, 154, 157, 160, 163 };
static const uint8_t ease16[33] = { 0, 16, 31, 45, 58, 71, 82, 93, 103, 113, 122, 130, 138,
    145, 152, 159, 165, 171, 176, 181, 186, 190, 194, 198, 202, 205, 208, 211, 214, 217, 219,
    221, 224 };

static int32_t ap_disp(int16_t t)
{
    if (t <= 0)
        return 0;
    int16_t ti = t > 32 ? 32 : t;
    int32_t d = (int32_t)t << 10;                   /* t · V_NORMAL */
    _Static_assert(V_NORMAL == 1024, "Shift anpassen");
    int16_t dv = (int16_t)v - V_NORMAL;
    if (dv > 0)
        d -= muls_w((int16_t)(dv * 37), ease32[ti]) >> 8;
    else if (dv < 0)
        d += muls_w((int16_t)(-dv * 32), ease16[ti]) >> 8;
    return d + ((int32_t)view_drift(t) << 8);      /* Buggy rückt im Bild (Feind-Buggy) */
}

/* Strecke dist kommt in weniger als t Takten heran (ohne Tempotaste) */
static bool ap_within(int16_t dist, int16_t t)
{
    return ((int32_t)dist << 8) < ap_disp(t);
}

/*
 * Springen? Spätestmöglich über das nächste Hindernis A. Landet dieser Sprung aber zu
 * knapp vor dem folgenden B, dann beide in einem Sprung (wenn die Reichweite genügt),
 * sonst so früh wie möglich über A, damit vor B Zeit für den nächsten Sprung bleibt.
 */
static bool ap_jump(int32_t pos, int16_t bx)
{
    int16_t in[2], out[2];
    int8_t a[2], e[2];
    int n = 0;
    for (int k = 0; k < MAX_OBS && n < 2; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_FREE)
            continue;
        ap_danger(o, (int16_t)(o->x - pos) - bx, &in[n], &out[n], &a[n], &e[n]);
        if (out[n] > 0)                             /* noch nicht vorbei */
            n++;
    }
    if (n == 0)
        return false;
    if (ap_within(in[0], a[0] + 1))
        return true;                                /* später geht es nicht */
    if (n < 2 || !ap_within(in[1] - in[0], JUMP_FRAMES + 1 - a[0] + a[1]))
        return false;                               /* B weit genug weg: warten */
    if (ap_within(out[1] - in[0], e[1] - a[0]))
        return ap_within(out[1], e[1]);         /* beide in einem Sprung */
    return ap_within(out[0], e[0]);             /* frühestmöglich über A */
}

/* Takte, bis eine Rakete (Geschwindigkeit v16 in 1/16 Punkt) die Strecke d (Punkte)
 * zurücklegt; -1, wenn sie sich nicht darauf zu bewegt oder es zu lange dauert */
static int16_t ap_ticks(int16_t d, int16_t v16)
{
    if (d == 0)
        return 0;
    if (v16 == 0 || (d > 0) != (v16 > 0))
        return -1;
    uint16_t ad = (uint16_t)(d < 0 ? -d : d), av = (uint16_t)(v16 < 0 ? -v16 : v16);
    if (ad > 200)
        return -1;
    return (int16_t)(uint16_t)divu_w((uint32_t)ad << 4, av);
}

/*
 * Autopilot gegen Raketen: true = jetzt schießen (einer der beiden Schüsse trifft sie
 * voraussichtlich). Ausweichen plant ap_rocket_safe().
 */
static bool ap_rockets(int16_t bx)
{
    int16_t lift = jump_lift(jump_t), base = GROUND->base;
    bool fire = false;
    for (int i = 0; i < MAX_ROCKETS; i++) {
        const rocket_t *r = &rockets[i];
        if (!r->active)
            continue;
        int16_t x = r->x16 >> 4, y = r->y16 >> 4;
        /* Schuss nach oben (Spalte bx + 18, ab base + 30, 8 Punkte je Takt) */
        int16_t y0 = base + 30 + lift, gun = bx + 18;
        int16_t t = ap_ticks(gun - x, r->vx16);
        if (y > y0) {
            if (t < 0 && x > gun - 4 && x < gun + 4)
                fire = true;                        /* steil von oben */
            else if (t >= 0) {
                int16_t yc = y + (int16_t)(muls_w(r->vy16, t) >> 4);
                int16_t d = yc - (y0 + 8 * t);
                if (yc > y0 && d > -10 && d < 10)
                    fire = true;
            }
        }
        /* Schuss nach vorn (ab bx + 48 auf base + 8, 12 Punkte je Takt) */
        int16_t xs = bx + 48, ys = base + 8 + lift;
        if (x > xs) {
            t = ap_ticks(x - xs, (int16_t)(192 - r->vx16));
            if (t >= 0) {
                int16_t yc = y + (int16_t)(muls_w(r->vy16, t) >> 4);
                if (yc >= ys - 3 && yc <= ys + SHOT_BOMB_UP + 3)
                    fire = true;
            }
        }
    }
    return fire;
}

/*
 * Trifft eine Rakete oder Bombe den Buggy in den nächsten AP_LOOK Takten, wenn er die
 * Tempotaste tempo hält und (jump) jetzt abspringt? Rechnet Tempo, Lage, Bildlauf und
 * Sprung wie game_update; Raketen fliegen geradeaus, Bomben wie update_bombs (schräg
 * geworfene des Kreisels: Bremsen hieß sonst oft, mit der Bombe mitzufahren). Während eines Sprungs und kurz nach der
 * Landung prüft sie auch Krater und Felsen (Ausweichen darf nicht in einen Krater
 * führen); spätere Sprünge plant ap_jump(). Nur im Autopiloten und nur, solange
 * Raketen fliegen.
 */
#define AP_LOOK 40

/* Nur schräg geworfene Bomben (Kreisel) kommen in die Vorausschau; senkrechte behandelt
 * die einfache Regel in game_autopilot. Sonst rechnete der Autopilot auch in der Demo
 * (Untertassen) bis ~120 Vorausschritte je Takt – auf dem 68000 >10 ms. */
static bool ap_thrown(const bomb_t *b)
{
    return b->active && (b->dx4 >= 6 || b->dx4 <= -6);
}

static bool ap_safe(uint8_t tempo, bool jump)
{
    int32_t vv = v, target = tempo == ACT_FASTER ? V_MAX : tempo == ACT_SLOWER ? V_MIN : V_NORMAL;
    int32_t p256 = (int32_t)scroll[2];
    int16_t jt = jump_t;
    int16_t x16[MAX_ROCKETS], y16[MAX_ROCKETS];
    bool live[MAX_ROCKETS];
    int16_t bx4[MAX_BOMBS], by4[MAX_BOMBS], bdy4[MAX_BOMBS];
    bool blive[MAX_BOMBS];
    int16_t base = GROUND->base;
    int8_t after = jt || jump ? 3 : 0;              /* Takte Prüfung nach der Landung */
    for (int i = 0; i < MAX_ROCKETS; i++) {
        live[i] = rockets[i].active;
        x16[i] = rockets[i].x16;
        y16[i] = rockets[i].y16;
    }
    for (int i = 0; i < MAX_BOMBS; i++) {
        blive[i] = ap_thrown(&bombs[i]);
        bx4[i] = bombs[i].x4;
        by4[i] = bombs[i].y4;
        bdy4[i] = bombs[i].dy4;
    }
    for (int k = 0; k < AP_LOOK; k++) {
        bool grounded = jt == 0;
        vv = ease(vv, target);
        if (k == 0 && jump && jt == 0)
            jt = GAME_TICK;
        int16_t bx = buggy_x_for(vv), lift = jump_lift(jt);
        bool any = false;
        for (int i = 0; i < MAX_ROCKETS; i++) {
            if (!live[i])
                continue;
            x16[i] += rockets[i].vx16;
            y16[i] += rockets[i].vy16;
            int16_t x = x16[i] >> 4, y = y16[i] >> 4;
            if (y < base - 4 || x < -16 || x > GDP_WIDTH + 16) {
                live[i] = false;
                continue;
            }
            any = true;
            if (x >= bx - 4 && x <= bx + BUGGY_LEN && y >= base + lift - 4 && y <= base + lift + 28)
                return false;
        }
        for (int i = 0; i < MAX_BOMBS; i++) {
            if (!blive[i])
                continue;
            bx4[i] += bombs[i].dx4;
            by4[i] += bdy4[i];
            if (bdy4[i] > -bomb_vt_tab[speed_lvl()])
                bdy4[i]--;
            int16_t x = bx4[i] >> 2, y = by4[i] >> 2;
            if (y < base - 4 || x < -8 || x > GDP_WIDTH + 8) {
                blive[i] = false;
                continue;
            }
            any = true;
            if (x >= bx - 4 && x <= bx + BUGGY_LEN && y >= base + lift - 4 && y <= base + lift + 28)
                return false;
        }
        if (after) {
            int32_t pos = p256 >> 8;
            for (int n = 0; n < MAX_OBS; n++) {
                const obstacle_t *o = &obs[n];
                if (o->type == OB_FREE)
                    continue;
                int16_t sx = (int16_t)(o->x - pos);
                if (sx > GDP_WIDTH)
                    break;
                if (o->type == OB_CRATER) {
                    if (grounded && bx + wheel_x[2] > sx + 2 && bx + wheel_x[0] < sx + o->w - 2)
                        return false;
                } else if (bx + BUGGY_LEN > sx && bx - 4 < sx + o->w && lift < rock_h(o->type)) {
                    return false;
                }
            }
            if (jt == 0)
                after--;
        }
        if (!any && !after)
            return true;
        p256 += vv;
        if (jt) {
            jt += GAME_TICK;
            if (jt >= JUMP_TIME)
                jt = 0;
        }
    }
    return true;
}

/* Tempo/Sprung so ändern, dass keine Rakete oder Bombe trifft: erst der Plan, dann andere
 * Tempotasten, dann zusätzlich ein Sprung (einen geplanten nie weglassen) */
static uint8_t ap_dodge(uint8_t act)
{
    bool live = false;
    for (int i = 0; i < MAX_ROCKETS; i++)
        live |= rockets[i].active;
    for (int i = 0; i < MAX_BOMBS; i++)
        live |= ap_thrown(&bombs[i]);
    uint8_t tempo = act & (ACT_FASTER | ACT_SLOWER);
    bool jump = (act & ACT_JUMP) != 0;
    if (!live || ap_safe(tempo, jump))
        return act;
    static const uint8_t alt[3] = { ACT_SLOWER, ACT_FASTER, 0 };
    for (int pass = 0; pass < 2; pass++) {
        bool j = pass == 0 ? jump : true;
        if (pass > 0 && (jump || jump_t))
            continue;
        for (int k = 0; k < 3; k++)
            if ((pass > 0 || alt[k] != tempo) && ap_safe(alt[k], j))
                return (uint8_t)((act & ~(ACT_FASTER | ACT_SLOWER | ACT_JUMP)) | alt[k] |
                                 (j ? ACT_JUMP : 0));
    }
    return act;
}

/*
 * Autopilot: springt vorausschauend (ap_jump), schießt auf Felsen in Reichweite und auf
 * UFOs/Bomben, weicht Bomben über das Tempo aus und gibt auf freier Strecke Gas.
 */
uint8_t game_autopilot(void)
{
    static uint8_t fire_wait;
    uint8_t act = 0;
    if (over || crash_t || blank_t)
        return 0;
    int32_t pos = ground_pos();
    int16_t bx = buggy_x_for(v);
    if (fire_wait)
        fire_wait--;
    int16_t nearest = 32767;
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_FREE)
            continue;
        int16_t ahead = (int16_t)(o->x - pos) - (bx + BUGGY_LEN - 2);   /* Abstand zur Front */
        if (ahead > 0 && ahead < nearest)
            nearest = ahead;
        if (o->type != OB_CRATER && ahead >= 16 && ahead < 160 && !fire_wait) {
            act |= ACT_FIRE;                        /* Felsen beschießen */
            fire_wait = 10;
        }
    }
    if (jump_t == 0 && ap_jump(pos, bx))
        act |= ACT_JUMP;
    /* UFOs mit Vorhalt (der Schuss braucht ~13 Takte nach oben), Bomben abschießen
     * oder ihnen über das Tempo ausweichen */
    int16_t gun = bx + 18;
    uint8_t dodge = 0;
    for (int i = 0; i < MAX_UFOS; i++) {
        const ufo_t *u = &ufos[i];
        if (!u->active || u->t <= 0)
            continue;
        int16_t ux = (int16_t)(u->x4 + u->vx * 13) >> 2;
        if (ux > gun - 8 && ux < gun + 8 && !fire_wait) {
            act |= ACT_FIRE;
            fire_wait = 10;
        }
    }
    bool no_gas = false;
    for (int i = 0; i < MAX_BOMBS; i++) {
        const bomb_t *b = &bombs[i];
        if (!b->active)
            continue;
        int16_t x = b->x4 >> 2, y = b->y4 >> 2;
        /* Lage, wenn sie auf Höhe des Buggys ist: geworfene Bomben (Kreisel) fliegen
         * schräg; Fallzeit grob mit 3 Punkten je Takt */
        int16_t h = y - (GROUND->base + 26);
        int16_t t = h > 0 ? (int16_t)(muls_w(h, bomb_rcp_tab[speed_lvl()]) >> 8) : 0;   /* /3 bzw. Runde */
        int16_t xl = x + (int16_t)(muls_w(b->dx4, t) >> 2);
        if (x > gun - 3 && x < gun + 3 && !fire_wait) {
            act |= ACT_FIRE;
            fire_wait = 10;
        } else if (xl > bx - 12 && xl < bx + BUGGY_LEN + 8 && y < GROUND->base + 110) {
            dodge = xl < bx + BUGGY_LEN / 2 ? ACT_FASTER : ACT_SLOWER;
        }
        if (xl >= bx && xl < bx + 260)
            no_gas = true;                          /* nicht unter eine Bombe fahren */
    }
    if (ap_rockets(bx) && !fire_wait) {
        act |= ACT_FIRE;
        fire_wait = 10;
    }
    /* feindlicher Buggy: abspringen, sobald er rammt (Sporn 30..76 hinter dem Heck);
     * ist er vorbei und vorn im Bild, abschießen (Schuss fliegt 12, er 6 je Takt) */
    if (rammer.state == RM_CHARGE) {
        int16_t f = rammer.x + 36 - (bx - 2);
        if (jump_t == 0 && f >= -76 && f <= -30)
            act |= ACT_JUMP;
    }
    if (rammer.state == RM_AHEAD && rammer.x < GDP_WIDTH - 40 && jump_lift(jump_t) < 6 &&
        !fire_wait) {
        act |= ACT_FIRE;
        fire_wait = 10;
    }
    if (dodge == ACT_SLOWER && jump_t)
        dodge = 0;                                  /* im Sprung nicht bremsen: zu kurz */
    if (dodge)
        act |= dodge;
    else if (nearest > 250 && !no_gas)
        act |= ACT_FASTER;                          /* freie Strecke: Gas geben */
    return ap_dodge(act);
}

/* ------------------------------------------------------------------------- */
/* Zeichnen                                                                  */
/* ------------------------------------------------------------------------- */

/* Bildlauf des Bodens modulo Periode; nur neu rechnen, wenn er sich geändert hat */
static uint16_t ground_off(void)
{
    static uint32_t cached = 0xFFFFFFFFUL;
    static uint16_t off;
    uint32_t s = scroll[2] >> 8;
    if (s != cached) {
        cached = s;
        off = layer_off(GROUND, s);
    }
    return off;
}

static int16_t gy(int16_t x)
{
    return layer_y_off(GROUND, ground_off(), x);
}

/*
 * Boden von xa bis xb (beide im Bild, xa < xb), den Stützpunkten folgend; endet mit dem
 * Stift bei (xb, yb) – yb = gy(xb) rechnet der Aufrufer, er braucht den Wert ohnehin.
 * pen: Der Stift steht schon bei (xa, gy(xa)) (Ende des vorigen Kraters), dann entfallen
 * gy(xa) und das Setzen des Stifts. Je Kraterrand spart das drei Divisionen und einen
 * Stiftbefehl – bei Bombenkratern sind oft mehrere Krater zugleich im Bild.
 */
static void ground_span(int16_t xa, int16_t xb, int16_t yb, bool pen)
{
    /* An den Stützpunkten ist die Höhe genau der Tabellenwert: nur die beiden Enden
     * werden interpoliert. */
    const layer_t *l = GROUND;
    uint16_t seg = l->seg;
    int16_t period = (int16_t)(l->n * seg);
    int16_t p = (int16_t)ground_off() + xa;           /* Lage von xa in der Periode */
    while (p >= period)
        p -= period;
    uint16_t f = (uint16_t)p % seg;
    int16_t pn = (int16_t)(p - f + seg);              /* nächster Stützpunkt */
    if (pn >= period)
        pn -= period;
    uint8_t i = (uint8_t)((uint16_t)pn / seg);
    int16_t nx = (int16_t)(xa + (int16_t)(seg - f));
    if (!pen)
        gfx_move(xa, gy(xa));
    if (nx < xb) {
        int16_t y = l->base + l->h[i];
        gfx_to(nx, y);                              /* erster Stützpunkt */
        /* volle Abschnitte aus der Vektortabelle wie bei den Bergen (Tang Nano
         * 25.11.2026: Boden war mit ~40 µs je gfx_to der größte Posten beim Zeichnen) */
        if (gfx_fast) {
            if (!layer_vec_ok)
                layer_vec_init();
            const layer_vec_t *v = layer_vec[2];
            while (nx + (int16_t)seg < xb) {
                gdp_vec(nx, y, (uint8_t)seg, v[i].ady, v[i].cmd);
                nx += seg;
                if (++i >= l->n)
                    i = 0;
                y = l->base + l->h[i];
            }
            gfx_px = nx;                            /* Stift steht dort */
            gfx_py = y;
        } else {                                    /* Stift nicht im Bild: wie früher */
            nx += seg;
            if (++i >= l->n)
                i = 0;
            while (nx < xb) {
                gfx_to(nx, l->base + l->h[i]);
                nx += seg;
                if (++i >= l->n)
                    i = 0;
            }
        }
    }
    gfx_to(xb, yb);
}

/* n ohne führende Nullen nach p, Rückgabe: Anzahl Zeichen (ohne 0-Byte) */
static int16_t utoa16(char *p, uint16_t n)
{
    char t[5];
    int16_t k = 0;
    do {
        uint32_t r = divu_w(n, 10);                 /* divu.w statt __udivsi3 */
        t[k++] = (char)('0' + (r >> 16));
        n = (uint16_t)r;
    } while (n);
    for (int16_t i = 0; i < k; i++)
        p[i] = t[k - 1 - i];
    p[k] = 0;
    return k;
}

/* Checkpoint-Schild: Rechteck im Bodenstreifen mit der Nummer des bewältigten Abschnitts.
 * Rolle des Bodens (gehört zur Strecke, kein Rollenwechsel). */
static void draw_sign(int32_t cp, uint16_t num, int32_t pos)
{
    int16_t sx = (int16_t)(cp - pos);
    if (cp == 0 || sx + SIGN_W < 0 || sx >= GDP_WIDTH)
        return;
    gfx_move(sx, SIGN_Y);
    gfx_to(sx + SIGN_W, SIGN_Y);
    gfx_to(sx + SIGN_W, SIGN_Y + SIGN_H);
    gfx_to(sx, SIGN_Y + SIGN_H);
    gfx_to(sx, SIGN_Y);
    char t[6];
    int16_t n = utoa16(t, num);
    int16_t tx = sx + SIGN_W / 2 - n * 3;           /* Ziffern 5 breit, Vorschub 6 */
    if (tx >= 0 && tx + n * 6 <= GDP_WIDTH)
        gfx_text(tx, SIGN_Y + 2, 0x11, t);          /* Ziffer in Zeile 1..7 der Zelle */
}

/*
 * Fortschrittsanzeige (seit 27.11.2026, Idee des Nutzers) im Streifen unter der
 * Bodenkante, weiß wie das HUD (Rolle ROLE_HUD, gezeichnet direkt nach dem HUD, ohne
 * Rollenwechsel). Wie eine Strecke mit Schildern:
 *   [gefüllt bis zum Rand]  [n]  [Fortschritt im Abschnitt]  [n+1]  [leer bis zum Rand]
 * Kästen 24 × 12 wie die Schilder im Boden, darin die Nummern (Abschnitt läuft /
 * nächstes Schild); gefüllter Balken links erst ab Abschnitt 2. Fortschritt bis zur
 * Buggy-Mitte, von Schildmitte zu Schildmitte wie der Checkpoint (1 Punkt = 50 Punkte
 * Strecke; nach Neustart am Checkpoint 0). Alles Feste als Vektorformen (x-Werte
 * relativ zu je einem Bezugspunkt, passen in int8), je Bild nur Füllung und Nummern.
 */
#define BAR_W   240
#define BAR_X   ((GDP_WIDTH - BAR_W) / 2)          /* 136..376 */
#define BAR_Y   7                                  /* Balken y 7..10, Füllung 8 und 9 */
#define BOX_W   24
#define BOX_Y   3                                  /* Kästen y 3..15 */
#define BOX_H   12
#define BOX_L   (BAR_X - BOX_W)                    /* linker Kasten 112..136 */
#define BOX_R   (BAR_X + BAR_W)                    /* rechter Kasten 376..400 */
#define REF_L   64                                 /* Bezugspunkte der Vektorformen */
#define REF_M   (GDP_WIDTH / 2)
#define REF_R   448
static gfx_vshape_t vs_bar_mid, vs_bar_left, vs_bar_done, vs_bar_right;

static void bar_build(void)
{
    /* Kasten (Rechteck) an x relativ zum Bezugspunkt */
    #define BOX(s, x) do { gfx_vs_move(s, x, BOX_Y);  gfx_vs_to(s, (x) + BOX_W, BOX_Y); \
        gfx_vs_to(s, (x) + BOX_W, BOX_Y + BOX_H); gfx_vs_to(s, x, BOX_Y + BOX_H); \
        gfx_vs_to(s, x, BOX_Y); } while (0)
    gfx_vs_clear(&vs_bar_mid);                      /* Rahmen des Fortschritts */
    gfx_vs_move(&vs_bar_mid, BAR_X - REF_M, BAR_Y);
    gfx_vs_to(&vs_bar_mid, BAR_X + BAR_W - REF_M, BAR_Y);
    gfx_vs_move(&vs_bar_mid, BAR_X + BAR_W - REF_M, BAR_Y + 3);
    gfx_vs_to(&vs_bar_mid, BAR_X - REF_M, BAR_Y + 3);
    gfx_vs_clear(&vs_bar_left);                     /* linker Kasten */
    BOX(&vs_bar_left, BOX_L - REF_L);
    gfx_vs_clear(&vs_bar_done);                     /* erledigte Abschnitte: gefüllt */
    gfx_vs_move(&vs_bar_done, -REF_L, BAR_Y);
    for (int r = 0; r < 4; r++) {
        int16_t a = (r & 1) ? BOX_L - REF_L : -REF_L, e = (r & 1) ? -REF_L : BOX_L - REF_L;
        if (r)
            gfx_vs_to(&vs_bar_done, a, BAR_Y + r);
        gfx_vs_to(&vs_bar_done, e, BAR_Y + r);
    }
    gfx_vs_clear(&vs_bar_right);                    /* rechter Kasten, leerer Balken */
    BOX(&vs_bar_right, BOX_R - REF_R);
    gfx_vs_move(&vs_bar_right, BOX_R + BOX_W - REF_R, BAR_Y);
    gfx_vs_to(&vs_bar_right, GDP_WIDTH - 1 - REF_R, BAR_Y);
    gfx_vs_move(&vs_bar_right, GDP_WIDTH - 1 - REF_R, BAR_Y + 3);
    gfx_vs_to(&vs_bar_right, BOX_R + BOX_W - REF_R, BAR_Y + 3);
    #undef BOX
}

static void draw_progress(int32_t pos)
{
    int32_t d = pos + buggy_x_for(v) + BUGGY_LEN / 2 - (cp_cur + SIGN_W / 2);
    if (d < 0)
        d = 0;                                      /* nach Neustart: vor dem Schild */
    if (d > SECTION_LEN)
        d = SECTION_LEN;
    uint16_t f = (uint16_t)divu_w((uint32_t)d, SECTION_LEN / BAR_W);
    if (section)
        gfx_vs_draw(REF_L, 0, &vs_bar_done);
    gfx_vs_draw(REF_L, 0, &vs_bar_left);
    gfx_vs_draw(REF_M, 0, &vs_bar_mid);
    gfx_vs_draw(REF_R, 0, &vs_bar_right);
    if (f) {
        gfx_move(BAR_X, BAR_Y + 1);
        gfx_to(BAR_X + f, BAR_Y + 1);
        gfx_to(BAR_X + f, BAR_Y + 2);
        gfx_to(BAR_X, BAR_Y + 2);
    }
    char t[6];
    int16_t n = utoa16(t, (uint16_t)(section + 1));
    gfx_text((int16_t)(BOX_L + BOX_W / 2 - n * 3), BOX_Y + 2, 0x11, t);   /* wie draw_sign */
    n = utoa16(t, (uint16_t)(section + 2));
    gfx_text((int16_t)(BOX_R + BOX_W / 2 - n * 3), BOX_Y + 2, 0x11, t);
}

static void draw_ground(void)
{
    int32_t pos = ground_pos();
    int16_t x = 0;                  /* bis hier ist der Boden gezeichnet */
    bool pen = false;               /* Stift steht bei (x, gy(x)) */
    gfx_role(ROLE_GROUND);
    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type != OB_CRATER)
            continue;
        int16_t sx = (int16_t)(o->x - pos), ex = sx + o->w;
        if (ex < 0 || sx >= GDP_WIDTH)
            continue;
        int16_t ys = gy(sx);
        if (sx > x)
            ground_span(x, sx, ys, pen);
        else
            gfx_move(sx, ys);       /* Krater beginnt links außerhalb */
        /* Mulde: Rand – schräg hinab – Boden – schräg hinauf – Rand */
        int16_t q = o->w / 4, bottom = GROUND->base - CRATER_DEPTH;
        gfx_to(sx + q, bottom);
        gfx_to(ex - q, bottom);
        gfx_to(ex, gy(ex));
        x = ex;
        pen = true;
    }
    if (x < GDP_WIDTH - 1)
        ground_span(x, GDP_WIDTH - 1, gy(GDP_WIDTH - 1), pen);
    gfx_line(0, GROUND_BOTTOM, GDP_WIDTH - 1, GROUND_BOTTOM);
    if (!backdrop) {
        /* Schild = Nummer des Abschnitts, der dort beginnt (Wunsch des Nutzers: die
         * vollendete Nummer verwirrte; die Einblendung nennt weiter den erledigten) */
        draw_sign(cp_cur, (uint16_t)(section + 1), pos);
        draw_sign(cp_next, (uint16_t)(section + 2), pos);
    }
}

/*
 * Feste Linienzüge als Vektorformen (gfx_vs_*, siehe gfx.h): Räder (3 je Bild),
 * Aufbau des Buggys, Felsen. Einmal beim ersten Zeichnen gebaut.
 */
static gfx_vshape_t vs_wheel, vs_body, vs_rock[2];
static bool vs_built;

static void vs_build(void)
{
    /* Rad: Achteck 6 × 4 – GDP-Punkte sind auf 4:3 etwa 1,5-mal so hoch wie breit */
    static const int8_t wheel[] = { 6, 0,  4, 3,  0, 4,  -4, 3,  -6, 0,  -4, -3,  0, -4,
                                    4, -3,  6, 0 };
    /* Aufbau relativ zu (x, body) */
    static const int8_t body[] = { -2, 0,  46, 0,  40, 8,  28, 8,  24, 15,  12, 15,  8, 8,
                                   -2, 8,  -2, 0 };
    /* Felsen: Umriss 16×10 bzw. 24×16, ab der Bodenhöhe in der Mitte */
    static const int8_t rock_s[] = { 0, 0,  3, 6,  7, 10,  11, 8,  14, 5,  16, 0 };
    static const int8_t rock_l[] = { 0, 0,  4, 9,  9, 15,  14, 16,  19, 11,  22, 6,  24, 0 };
    gfx_vs_clear(&vs_wheel);
    gfx_vs_poly(&vs_wheel, wheel, 9);
    gfx_vs_clear(&vs_body);
    gfx_vs_poly(&vs_body, body, 9);
    gfx_vs_clear(&vs_rock[0]);
    gfx_vs_poly(&vs_rock[0], rock_s, 6);
    gfx_vs_clear(&vs_rock[1]);
    gfx_vs_poly(&vs_rock[1], rock_l, 7);
    bar_build();
    vs_built = true;
}

static void draw_rock(int16_t sx, uint8_t type)
{
    int16_t base = gy(sx + (type == OB_ROCK_L ? ROCK_L_W : ROCK_S_W) / 2);
    gfx_role(ROLE_ROCK);
    gfx_vs_draw(sx, base, &vs_rock[type == OB_ROCK_L]);
}

static void draw_wheel(int16_t cx, int16_t cy)
{
    gfx_vs_draw(cx, cy, &vs_wheel);
}

static void draw_buggy(int16_t x, int16_t lift)
{
    int16_t wy[3];
    for (int k = 0; k < 3; k++)
        wy[k] = lift ? GROUND->base + 4 + lift : gy(x + wheel_x[k]) + 4;

    int16_t body = (int16_t)((uint16_t)(wy[0] + wy[1] + wy[2]) / 3u) + 6;   /* Aufbau federt mit (divu.w) */

    gfx_role(ROLE_PLAYER);
    for (int k = 0; k < 3; k++) {
        draw_wheel(x + wheel_x[k], wy[k]);         /* endet rechts am Rad */
        gfx_move(x + wheel_x[k], wy[k] + 4);       /* Federbein */
        gfx_to(x + wheel_x[k], body);
    }
    gfx_vs_draw(x, body, &vs_body);
}

static void draw_parts(void)
{
    /* Speiche des Rades in vier Stellungen, abhängig von der Lage -> es „rollt“ */
    static const int8_t spoke[4][2] = { { 5, 0 }, { 4, 3 }, { 0, 4 }, { -4, 3 } };
    gfx_role(ROLE_PLAYER);
    for (int i = 0; i < MAX_PARTS; i++) {
        const part_t *p = &parts[i];
        int16_t x = p->x4 / 4, y = p->y4 / 4;
        if (p->kind == 0) {
            const int8_t *sp = spoke[(x / 3) & 3];
            draw_wheel(x, y);
            gfx_line(x - sp[0], y - sp[1], x + sp[0], y + sp[1]);
        } else {
            const int8_t *f = frag_shapes[p->kind];
            gfx_move(x + f[1], y + f[2]);
            for (int k = 1; k < f[0]; k++)
                gfx_to(x + f[1 + 2 * k], y + f[2 + 2 * k]);
        }
    }
}

/* drei Dezimalstellen von val < 1000 */
static void put3(char *p, uint16_t val)
{
    for (int k = 2; k >= 0; k--) {
        uint32_t r = divu_w(val, 10);
        p[k] = (char)('0' + (r >> 16));
        val = (uint16_t)r;
    }
}

/*
 * n = 6 (Punkte, höchstens 999999) oder 3 (Tempo, führende Leerzeichen) Dezimalstellen.
 * Nur divu.w: mit % und / auf 32 Bit kostete ein Punktewechsel ~1,1 ms in libgcc –
 * ausgerechnet im Bild eines Abschusses.
 */
static void put_dec(char *p, uint32_t val, int n)
{
    if (n == 6) {
        if (val > 999999UL)
            val = 999999UL;
        uint32_t r = divu_w(val, 1000);         /* Quotient <= 999 */
        put3(p, (uint16_t)r);
        put3(p + 3, (uint16_t)(r >> 16));
        return;
    }
    put3(p, (uint16_t)val);
    for (int k = 0; k < 2 && p[k] == '0'; k++)
        p[k] = ' ';
}

void game_draw(void)
{
    int32_t pos = ground_pos();
    if (!vs_built)
        vs_build();

    draw_layer(0, scroll[0] >> 8);
    prof_mark(P_MTN_FAR);
    draw_layer(1, scroll[1] >> 8);
    prof_mark(P_MTN_NEAR);
    draw_ground();
    prof_mark(P_GROUND);

    for (int k = 0; k < MAX_OBS; k++) {
        const obstacle_t *o = &obs[k];
        if (o->type == OB_ROCK_S || o->type == OB_ROCK_L) {
            int16_t sx = (int16_t)(o->x - pos);
            if (sx + o->w >= 0 && sx < GDP_WIDTH)
                draw_rock(sx, o->type);
        }
    }

    /* Gegner vor den Texten: Mit Radierer (shapes_set_opaque) verdecken sie, was schon
     * gezeichnet ist – die Einblendungen sollen trotzdem lesbar bleiben. Spätere Gegner
     * verdecken frühere. */
    uint8_t urole = 0xFF;                           /* Rolle nur bei Wechsel der Sorte */
    for (int i = 0; i < MAX_UFOS; i++) {
        const ufo_t *u = &ufos[i];
        if (!u->active || u->t <= 0)
            continue;
        uint8_t r = ufo_kinds[u->kind].role;
        if (r != urole) {
            urole = r;
            gfx_role((gfx_role_t)r);
        }
        int16_t x = u->x4 >> 2, y = u->y4 >> 2;
        if (u->kind == UK_SPINNER)                  /* Drehstufe je 2 Takte */
            draw_spinner(x, y, (int)(divu_w((uint16_t)(u->t >> 1), SPINNER_STAGES) >> 16));
        else if (u->kind == UK_HUNTER)
            draw_hunter(x - 17, y - 6, u->t, u->warn != 0, u->dir);
        else if (u->kind == UK_MOTHER)
            draw_mother(x - 28, y - 6, u->t, u->warn != 0,
                        (uint8_t)(ufo_kinds[UK_MOTHER].hits - u->hp));   /* Beulen */
        else if (u->kind == UK_FLAG)
            draw_mother_big(x - 42, y - 9, u->t, u->warn != 0,       /* Beule je 2 Treffer */
                            (uint8_t)((ufo_kinds[UK_FLAG].hits - u->hp) >> 1));
        else
            draw_saucer(x, y, u->t);
    }
    /* Einblendung über dem ersten Hindernis eines Typs (folgt dessen aktuellem Typ:
     * großer Felsen nach dem ersten Treffer „FEUER!“, gesprengter Fels „SPRINGEN!“) */
    const obstacle_t *h = crash_t ? 0 : hint_obstacle();
    if (h) {
        const char *t = h->type == OB_CRATER ? "SPRINGEN!" : h->type == OB_ROCK_S ? "FEUER!"
                                                                          : "2x FEUER!";
        int16_t w = 0;
        while (t[w])
            w++;
        w = (int16_t)(w * 12);                     /* 0x22: 12 Punkte je Zeichen */
        int16_t x = (int16_t)(h->x + h->w / 2 - pos) - w / 2;
        if (x < 0)
            x = 0;
        if (x > GDP_WIDTH - w)
            x = (int16_t)(GDP_WIDTH - w);
        gfx_role(ROLE_TITLE);
        gfx_text(x, 76, 0x22, t);
    }

    /* erster feindlicher Buggy eines Spiels: „SPRINGEN!“ über ihm, solange er rammt
     * (genau dann muss man springen; bis er einmal überwunden ist) */
    if (rammer.state == RM_CHARGE && !(hint_done & HINT_RAMMER)) {
        int16_t x = rammer.x + 17 - 9 * 6;         /* 9 Zeichen à 12 Punkte, zentriert */
        if (x < 0)
            x = 0;
        gfx_role(ROLE_TITLE);
        gfx_text(x, 76, 0x22, "SPRINGEN!");        /* Höhe wie bei den Hindernissen: man
                                                     * springt durch den Text (Nutzer) */
    }

    /* Checkpoint erreicht: „Abschnitt n erledigt“ und der Bonus */
    if (msg_t || extra_t) {
        gfx_role(ROLE_TITLE);
        if (msg_t) {
            gfx_text(msg_x1, 168, 0x22, msg_l1);
            gfx_text(msg_x2, 152, 0x11, msg_l2);
            if (msg_l3[0])                          /* nächste Runde */
                gfx_text(msg_x3, 140, 0x11, msg_l3);
        }
        if (extra_t)                                /* unter der Abschnittsmeldung */
            gfx_text(GDP_WIDTH / 2 - 11 * 6, 116, 0x22, "Extraleben!");
    }

    bool rrole = false;
    for (int i = 0; i < MAX_ROCKETS; i++) {
        const rocket_t *r = &rockets[i];
        if (!r->active)
            continue;
        if (!rrole) {
            rrole = true;
            gfx_role(ROLE_ROCKET);
        }
        draw_rocket(r->x16 >> 4, r->y16 >> 4, r->r);
    }
    if (rammer.state != RM_OFF) {
        gfx_role(ROLE_RAMMER);
        draw_rammer(rammer.x, gy(rammer.x + 17), rammer.t,
                    rammer.state == RM_WARN && rammer.t ? RAMMER_WARN
                    : rammer.state >= RM_CHARGE ? RAMMER_CHARGE : RAMMER_DRIVE);
    }
    gfx_role(ROLE_BOMB);
    for (int i = 0; i < MAX_BOMBS; i++) {
        const bomb_t *b = &bombs[i];
        if (!b->active)
            continue;
        draw_bomb(b->x4 >> 2, b->y4 >> 2);
    }

    if (!crash_t && !over)
        draw_buggy(buggy_x_for(v), jump_lift(jump_t));
    if (crash_t)
        draw_parts();

    gfx_role(ROLE_SHOT);
    for (int i = 0; i < MAX_SHOTS; i++) {
        const shot_t *s = &shots[i];
        if (s->active) {
            gfx_move(s->x, s->y);
            gfx_to(s->x + s->dx, s->y + s->dy);
        }
    }

    /* Trümmer: Rolle nur bei Wechsel (burst legt eine Explosion in benachbarte Plätze),
     * Strich über den Linienzug-Weg statt gfx_line (~10 statt ~60 Befehle) */
    uint8_t last_role = 0xFF;
    for (int i = 0; i < MAX_DEBRIS; i++) {
        const debris_t *d = &debris[i];
        if (!d->life)
            continue;
        int16_t x = d->x4 >> 2, y = d->y4 >> 2;
        if (d->role != last_role) {
            last_role = d->role;
            gfx_role((gfx_role_t)d->role);
        }
        gfx_move(x, y);
        gfx_to(x + (d->dx4 >> 2), y + (d->dy4 >> 2));
    }

    prof_mark(P_OBJECTS);
    if (backdrop)
        return;                                     /* Titelbild: ohne Punkte/Leben */

    /* HUD-Texte nur bei Änderung neu aufbauen: siprintf kostete ~1,3 ms je Aufruf */
    static char line1[] = "PUNKTE 000000   LEBEN 0";
    static char line2[] = "TEMPO 000%";
    static uint32_t shown_score = 0xFFFFFFFFUL;
    static uint8_t shown_lives = 0xFF;
    static int16_t shown_tempo = -1;
    if (score != shown_score) {
        shown_score = score;
        put_dec(line1 + 7, score, 6);
    }
    if (lives != shown_lives) {
        shown_lives = lives;
        line1[22] = (char)('0' + (lives > 9 ? 9 : lives));
    }
    int16_t tempo = (int16_t)(((int32_t)(int16_t)v * 25) >> 8);   /* v * 100 / V_NORMAL */
    if (tempo != shown_tempo) {
        shown_tempo = tempo;
        put_dec(line2 + 6, (uint32_t)tempo, 3);
    }
    gfx_role(ROLE_HUD);
    gfx_text(4, 244, 0x11, line1);
    gfx_text(4, 228, 0x11, line2);
    draw_progress(pos);
    prof_mark(P_HUD);
}
