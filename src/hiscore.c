// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * hiscore.c – Bestenliste mit Datei BUGGY.HS (siehe hiscore.h).
 *
 * Dateiformat (eine JADOS-Datei aus einem Sektor zu 1024 Byte, Rest 0):
 *   0..3   „MBHS“
 *   4      Version (3; Version 2 ohne Abschnitt wird weiter gelesen, Version 1 hatte
 *          3-Zeichen-Kürzel)
 *   5      Anzahl Einträge (0..10)
 *   6..    10 Einträge zu 14 Byte: Name 8 Zeichen + 0, erreichter Abschnitt (Version 2:
 *          Füllbyte, wird als 0 = unbekannt gelesen), Punkte 32 Bit (big endian)
 *   danach Prüfsumme: Summe der Bytes davor (16 Bit) XOR 0x4D42
 * Ungültige Dateien werden ignoriert (Startliste) und beim nächsten Speichern ersetzt.
 */
#include <stddef.h>
#include <string.h>

#include "hiscore.h"

#ifdef __m68k__
#include "nkc/nkc.h"     /* JADOS-Traps jd_fillfcb, jd_fileinfo, jd_fileload, jd_filesave */
#endif

#define HS_MAGIC   "MBHS"
#define HS_VERSION 3
#define HS_VERSION_OLD 2          /* ohne Abschnitt */
#define HS_SUM_XOR 0x4D42u
#define HS_BUFSIZE 1024u            /* ein Sektor */

typedef struct {
    char       magic[4];
    uint8_t    version;
    uint8_t    count;
    hs_entry_t e[HS_COUNT];
    uint16_t   sum;
} __attribute__((packed)) hs_file_t;

#ifdef __m68k__
/* Dateiformat: Eintrag 14 Byte, Abschnitt im früheren Füllbyte (Version 2 unverändert) */
_Static_assert(sizeof(hs_entry_t) == 14 && offsetof(hs_entry_t, section) == 9 &&
               offsetof(hs_entry_t, score) == 10, "hs_entry_t: Dateiformat");
#endif

static hs_entry_t list[HS_COUNT];
static int        count;
static bool       loaded, ram_only;
static char       path[16];
static char       lines[HS_COUNT][HS_LINE_LEN + 1];
static bool       lines_ok;

/* Sektorpuffer für FILELOAD/FILESAVE (FILELOAD schreibt ganze Sektoren) */
static union {
    hs_file_t f;
    uint8_t   b[HS_BUFSIZE];
    uint32_t  align;
} buf;

static uint16_t checksum(const hs_file_t *f)
{
    const uint8_t *p = (const uint8_t *)f;
    uint16_t s = 0;
    for (unsigned i = 0; i < offsetof(hs_file_t, sum); i++)
        s = (uint16_t)(s + p[i]);
    return (uint16_t)(s ^ HS_SUM_XOR);
}

/* Startliste ohne Datei: Claude legt vor (ohne Abschnitt, wie ein alter Eintrag) */
static void default_list(void)
{
    memset(list, 0, sizeof(list));
    strcpy(list[0].name, "CLAUDE  ");
    list[0].score = 10000;
    count = 1;
}

static bool name_ok(const char *n)
{
    for (int i = 0; i < HS_NAME; i++)
        if ((uint8_t)n[i] < 0x20 || (uint8_t)n[i] > 0x7E)
            return false;
    return n[HS_NAME] == 0;
}

static bool parse(void)
{
    const hs_file_t *f = &buf.f;
    if (memcmp(f->magic, HS_MAGIC, 4) ||
        (f->version != HS_VERSION && f->version != HS_VERSION_OLD) ||
        f->count > HS_COUNT || f->sum != checksum(f))
        return false;
    for (int i = 0; i < f->count; i++)
        if (!name_ok(f->e[i].name))
            return false;
    memcpy(list, f->e, sizeof(list));
    count = f->count;
    for (int i = 0; i < count; i++) {
        if (f->version == HS_VERSION_OLD)
            list[i].section = 0;        /* Füllbyte: Abschnitt unbekannt */
        /* Reihenfolge wie hs_rank: Punkte, dann Abschnitt */
        if (i && (list[i].score > list[i - 1].score ||
                  (list[i].score == list[i - 1].score &&
                   list[i].section > list[i - 1].section)))
            return false;
    }
    return true;
}

#ifdef __m68k__
static bool file_exists(const char *name_in)
{
    jdfcb_t fcb;
    memset(&fcb, 0, sizeof(fcb));
    char name[sizeof(path)];
    strcpy(name, name_in);
    if (jd_fillfcb(&fcb, name) != 0)
        return false;
    jdfile_info_t info __attribute__((aligned(4)));
    return jd_fileinfo(&fcb, &info) == 0;
}

static bool file_load(void)
{
    jdfcb_t fcb;
    memset(&fcb, 0, sizeof(fcb));
    char name[sizeof(path)];
    strcpy(name, path);                 /* jd_fillfcb wandelt in Großbuchstaben um */
    if (jd_fillfcb(&fcb, name) != 0)
        return false;
    jdfile_info_t info __attribute__((aligned(4)));
    if (jd_fileinfo(&fcb, &info) != 0 || info.length > HS_BUFSIZE)
        return false;                   /* nicht vorhanden oder zu groß für den Puffer */
    return jd_fileload(&fcb, buf.b) == 0;
}

static bool file_save(void)
{
    jdfcb_t fcb;
    memset(&fcb, 0, sizeof(fcb));
    char name[sizeof(path)];
    strcpy(name, path);
    if (jd_fillfcb(&fcb, name) != 0)
        return false;
    return jd_filesave(&fcb, buf.b, HS_BUFSIZE) == 0;
}
#else
/* Host (Tests): keine Datei, Speichern schlägt fehl */
static bool file_exists(const char *n) { (void)n; return false; }
static bool file_load(void) { return false; }
static bool file_save(void) { return false; }
#endif

static bool name_char(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-';
}

/*
 * Programmname samt Laufwerk aus der Befehlszeile holen. crt0 liefert in argv[0] nur die
 * Parameter (JADOS-Trap GETPARM). Der Zeiger zeigt aber in den Zeilenpuffer von JADOS,
 * und davor steht der Befehl, wie er eingetippt wurde („2:BUGGY -M“ -> „2:BUGGY“; ohne
 * Parameter zeigt argv[0] auf die 0 direkt dahinter). Im Emulator so beobachtet (JADOS
 * 3.50); dokumentiert ist es nicht. Deshalb streng prüfen: [Laufwerk:]Name[.Typ].
 * Ergebnis: drive = Laufwerkszeichen oder 0, name = Programmname ohne Typ.
 */
static bool prog_name(const char *params, char *drive, char name[9])
{
    if (!params)
        return false;
    const char *e = params;
    for (int n = 0; n < 4 && e[-1] == ' '; n++)
        e--;
    const char *b = e;
    while (e - b < 16 && (uint8_t)b[-1] > 0x20 && (uint8_t)b[-1] < 0x7F)
        b--;
    if (b == e || (uint8_t)b[-1] > 0x20)
        return false;                   /* nichts gefunden oder zu lang */
    *drive = 0;
    if (e - b > 2 && b[1] == ':') {
        if (!name_char((uint8_t)b[0]))
            return false;
        *drive = b[0];
        b += 2;
    }
    int n = 0;
    while (b < e && *b != '.') {
        if (!name_char((uint8_t)*b) || n >= 8)
            return false;
        name[n++] = *b++;
    }
    name[n] = 0;
    return n > 0;
}

/* Laufwerk, von dem das Programm geladen wurde: Angabe in der Befehlszeile, sonst das
 * aktuelle Laufwerk, falls es dort liegt, sonst wie der übliche Suchpfad (DPATH 0,1)
 * Ramdisk und Laufwerk 1. Nicht gefunden: aktuelles Laufwerk (path bleibt leer). */
static void find_drive(const char *params)
{
    char drive, name[9];
    path[0] = 0;
    if (!prog_name(params, &drive, name))
        return;
    if (drive) {
        path[0] = drive;
        path[1] = ':';
        path[2] = 0;
        return;
    }
    char f[sizeof(path)];
    strcpy(f, name);
    strcat(f, ".68K");
    if (file_exists(f))
        return;
    static const char try_drives[] = "01";
    for (const char *d = try_drives; *d; d++) {
        f[0] = *d;
        f[1] = ':';
        strcpy(f + 2, name);
        strcat(f, ".68K");
        if (file_exists(f)) {
            path[0] = *d;
            path[1] = ':';
            path[2] = 0;
            return;
        }
    }
}

void hs_init(const char *params)
{
    count = 0;
    loaded = ram_only = false;
    lines_ok = false;
    memset(list, 0, sizeof(list));
    find_drive(params);
    strcat(path, "BUGGY.HS");
    memset(&buf, 0, sizeof(buf));
    if (file_load() && parse())
        loaded = true;
    else
        default_list();
}

const char *hs_path(void)   { return path; }
bool hs_loaded(void)        { return loaded; }
bool hs_ram_only(void)      { return ram_only; }
int  hs_count(void)         { return count; }
uint32_t hs_best(void)      { return count ? list[0].score : 0; }
const hs_entry_t *hs_get(int i) { return &list[i]; }

int hs_rank(uint32_t score, uint8_t section)
{
    if (!score)
        return -1;
    for (int i = 0; i < count; i++)     /* ganz gleich: der ältere bleibt vorn */
        if (score > list[i].score ||
            (score == list[i].score && section > list[i].section))
            return i;
    return count < HS_COUNT ? count : -1;
}

int hs_add(uint32_t score, uint8_t section, const char *name)
{
    int r = hs_rank(score, section);
    if (r < 0)
        return -1;
    int last = count < HS_COUNT ? count : HS_COUNT - 1;
    for (int i = last; i > r; i--)
        list[i] = list[i - 1];
    if (count < HS_COUNT)
        count++;
    list[r].score = score;
    list[r].section = section;
    hs_set_name(r, name);
    return r;
}

void hs_set_name(int rank, const char *name)
{
    if (rank < 0 || rank >= count)
        return;
    bool end = false;                   /* kurzer Name: Rest mit Leerzeichen */
    for (int i = 0; i < HS_NAME; i++) {
        char c = end ? 0 : name[i];
        if (!c)
            end = true;
        list[rank].name[i] = (c >= 0x20 && c <= 0x7E) ? c : ' ';
    }
    list[rank].name[HS_NAME] = 0;
    lines_ok = false;
}

bool hs_save(void)
{
    memset(&buf, 0, sizeof(buf));
    hs_file_t *f = &buf.f;
    memcpy(f->magic, HS_MAGIC, 4);
    f->version = HS_VERSION;
    f->count = (uint8_t)count;
    memcpy(f->e, list, sizeof(list));
    f->sum = checksum(f);
    if (!ram_only && file_save())
        return true;
    ram_only = true;                    /* nicht noch einmal versuchen */
    return false;
}

static void make_lines(void)
{
    for (int i = 0; i < HS_COUNT; i++) {
        char *l = lines[i];
        memset(l, ' ', HS_LINE_LEN);
        l[HS_LINE_LEN] = 0;
        if (i + 1 >= 10)
            l[0] = (char)('0' + (i + 1) / 10);
        l[1] = (char)('0' + (i + 1) % 10);
        l[2] = '.';
        if (i < count) {
            memcpy(l + HS_LINE_NAME, list[i].name, HS_NAME);
            /* Punkte rechtsbündig in Spalte 10..15 (nur bei Änderung: 32-Bit-Division) */
            uint32_t s = list[i].score;
            int k = HS_LINE_LEN - 1;
            do {
                l[k--] = (char)('0' + s % 10);
                s /= 10;
            } while (s && k >= HS_LINE_NAME + HS_NAME + 1);
        } else {
            memcpy(l + HS_LINE_NAME, "---", 3);
        }
    }
    lines_ok = true;
}

const char *hs_line(int i)
{
    if (!lines_ok)
        make_lines();
    return lines[i];
}
