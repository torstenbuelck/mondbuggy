// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Torsten Bülck und Claude
/*
 * sim.c – Spiellogik (src/game.c) auf dem Pi simulieren, ohne Grafik und Sound.
 *
 * Für Tests des Autopiloten und der Spielregeln: läuft in Sekundenbruchteilen statt
 * Minuten im Emulator und meldet bei jedem Absturz die Lage. Bauen und starten:
 *   make sim                       (baut build/sim/sim)
 *   build/sim/sim [Takte] [Startwert …] [-v] [-L<n>]
 * Ohne Startwert der des Spiels (0x1234). -v: Lage bei jedem Absturz ausgeben.
 * -L<n>: hinter Schild n beginnen (wie BUGGY -L: 1 Kreisel, 2 Jäger, 3 Mutterschiff).
 * Die Rechnung entspricht dem 68000 (C-Ersatz für divu.w/muls.w in game.c).
 */
#include <stdlib.h>
#include <string.h>
#include "game.c"

static const char *ob_name(uint8_t t)
{
    return t == OB_CRATER ? "Krater" : t == OB_ROCK_S ? "Fels klein" : "Fels gross";
}

#define HIST 120

int main(int argc, char **argv)
{
    long ticks = 2500;
    bool verbose = false;
    int start_sec = 0;
    uint16_t seeds[64];
    int nseeds = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v"))
            verbose = true;
        else if (!strncmp(argv[i], "-L", 2))
            start_sec = atoi(argv[i] + 2);
        else if (ticks == 2500 && nseeds == 0 && i == 1)
            ticks = strtol(argv[i], 0, 0);
        else if (nseeds < 64)
            seeds[nseeds++] = (uint16_t)strtol(argv[i], 0, 0);
    }
    if (nseeds == 0)
        seeds[nseeds++] = 0x1234;

    long sum_crash = 0, sum_bomb = 0, sum_over = 0, sum_shot = 0, sum_ground = 0, sum_cp = 0, sum_carpet = 0;
    long sum_rhit = 0, sum_rshot = 0, sum_rfired = 0;
    long sum_ram = 0, sum_ram_shot = 0, sum_ram_lost = 0, sum_ram_hit = 0;
    for (int si = 0; si < nseeds; si++) {
        game_start(seeds[si], false);
        if (start_sec)
            game_skip_to((uint8_t)start_sec);     /* < 2: vorn */
        uint8_t hist_act[HIST] = { 0 };
        static obstacle_t hist_obs[HIST][MAX_OBS];
        static int32_t hist_pos[HIST];
        static int16_t hist_bx[HIST];
        long t;
        for (t = 0; t < ticks && !game_over(); t++) {
            uint8_t act = game_autopilot();
            hist_act[t % HIST] = act;
            memcpy(hist_obs[t % HIST], obs, sizeof obs);
            hist_pos[t % HIST] = ground_pos();
            hist_bx[t % HIST] = buggy_x_for(v);
            uint16_t c0 = stats.crashes, b0 = stats.bomb_hits, r0 = stats.rocket_hits;
            uint16_t m0 = stats.rammer_hits;
            /* Lage vor dem Takt merken (crash() löscht den Sprung) */
            int32_t pos = ground_pos();
            int16_t bx = buggy_x_for(v);
            int16_t jt = jump_t;
            int32_t vv = v;
            obstacle_t snap[MAX_OBS];
            memcpy(snap, obs, sizeof snap);
            rocket_t rsnap[MAX_ROCKETS];
            memcpy(rsnap, rockets, sizeof rsnap);
            game_update(act);
            game_frame(GAME_TICK);
            if (verbose && stats.crashes != c0) {
                printf("Absturz %u bei Takt %ld in Abschnitt %u, Strecke %ld (%s), Buggy x=%d, Tempo %ld%%, Sprungzeit %d\n",
                       stats.crashes, t, game_section(), (long)pos, stats.bomb_hits != b0 ? "Bombe" : stats.rocket_hits != r0 ? "Rakete" :
                       stats.rammer_hits != m0 ? "Feind-Buggy" : "Hindernis",
                       bx, (long)(vv * 100 / V_NORMAL), jt / GAME_TICK);
                for (int k = 0; k < MAX_OBS; k++) {
                    if (snap[k].type == OB_FREE)
                        continue;
                    int16_t r = (int16_t)(snap[k].x - pos) - bx;
                    if (r > -80 && r < 300)
                        printf("    %-10s relativ %4d .. %4d (Breite %d)\n", ob_name(snap[k].type),
                               r, r + snap[k].w, snap[k].w);
                }
                for (int k = 0; k < MAX_ROCKETS; k++)
                    if (rsnap[k].active)
                        printf("    Rakete bei %d/%d relativ zum Buggy, Tempo %d/%d (1/16)\n",
                               (rsnap[k].x16 >> 4) - bx, (rsnap[k].y16 >> 4) - GROUND->base,
                               rsnap[k].vx16, rsnap[k].vy16);
                printf("    Sprünge vor (Takte):");
                for (int d = 1; d < HIST && d <= t; d++)
                    if (hist_act[(t - d) % HIST] & ACT_JUMP)
                        printf(" %d", d);
                printf("\n");
                /* Lage beim letzten Absprung */
                for (int d = 1; d < HIST && d <= t; d++) {
                    int h = (int)((t - d) % HIST);
                    if (!(hist_act[h] & ACT_JUMP))
                        continue;
                    printf("    beim Absprung vor %d Takten:", d);
                    for (int k = 0; k < MAX_OBS; k++) {
                        const obstacle_t *o = &hist_obs[h][k];
                        if (o->type == OB_FREE)
                            continue;
                        int16_t r = (int16_t)(o->x - hist_pos[h]) - hist_bx[h];
                        if (r > -80 && r < 400)
                            printf(" [%s %d..%d]", ob_name(o->type), r, r + o->w);
                    }
                    printf("\n");
                    break;
                }
            }
        }
        const game_stats_t *st = &stats;
        printf("Start %#06x: %ld Takte, %lu Punkte, Krater %u, Felsen %u/%u, Abstürze %u "
               "(Bombe %u, Rakete %u)%s, UFOs %u, Bomben ab %u, Raketen ab %u, Bombenkrater %u neu/%u "
               "gewachsen/%u aus Felsen, Checkpoints %u, Extraleben %u, Feind-Buggys %u "
               "(ab %u, zerschellt %u, gerammt %u)\n",
               seeds[si], t, (unsigned long)score, st->craters, st->rocks, st->passed,
               st->crashes, st->bomb_hits, st->rocket_hits, game_over() ? " SPIEL VORBEI" : "",
               st->ufos, st->bombs, st->rockets, st->bomb_craters, st->bomb_grown,
               st->rock_cratered, st->sections, st->extra_lives, st->rammers, st->rammers_shot,
               st->rammers_lost, st->rammer_hits);
        sum_ram += st->rammers;
        sum_ram_shot += st->rammers_shot;
        sum_ram_lost += st->rammers_lost;
        sum_ram_hit += st->rammer_hits;
        sum_crash += st->crashes;
        sum_bomb += st->bomb_hits;
        sum_rhit += st->rocket_hits;
        sum_rshot += st->rockets;
        sum_rfired += st->rockets_fired;
        sum_over += game_over();
        sum_cp += st->sections;
        sum_shot += st->bombs;
        sum_ground += st->bomb_craters + st->bomb_grown + st->rock_cratered;
        sum_carpet += st->carpets;
    }
    if (nseeds > 1)
        printf("Summe über %d Läufe: Abstürze %ld (Bombe %ld, Rakete %ld, Feind-Buggy %ld), "
               "Spiel vorbei %ld, Bomben abgeschossen %ld, am Boden %ld, Raketen %ld (ab %ld), "
               "Checkpoints %ld, Feind-Buggys %ld (ab %ld, zerschellt %ld), Bombenteppiche %ld\n",
               nseeds, sum_crash, sum_bomb, sum_rhit, sum_ram_hit, sum_over, sum_shot, sum_ground,
               sum_rfired, sum_rshot, sum_cp, sum_ram, sum_ram_shot, sum_ram_lost, sum_carpet);
    return 0;
}
