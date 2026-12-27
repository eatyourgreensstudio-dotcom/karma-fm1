/* SPDX-License-Identifier: GPL-3.0-only */
/* (3.2, 2026-12-25) the split between the cores (fx.c core_balance) with made-up late halves a 3 s window for each split
 * (the first beat: as measured on Ariel's FM-1): it must end on the best of the splits with the heaviest track on CPU1,
 * within ~20 s, and stay there; no late half: no move, also not when the heaviest track pauses (2026-12-27) */
#define main hostsim_main
#include <stddef.h>
#include "hostsim.c"
#undef main
static uint32_t rs = 7;
static uint32_t rnd(uint32_t n) { rs = rs * 1664525u + 1013904223u; return (rs >> 8) % n; }
typedef struct { const char *name; uint32_t peak[3]; uint32_t late[7]; } beat_t;
static const beat_t B[] = {     /* peaks, us; late halves a window with split 0 .. 6 */
    {"Ariel's beat", {210, 300, 60}, {90, 60, 4, 1, 60, 17, 0}},
    {"the middle one is better", {210, 300, 60}, {90, 60, 9, 1, 60, 17, 6}},
    {"alone is better", {210, 300, 200}, {90, 60, 2, 9, 60, 17, 12}},
    {"track 1 the heaviest", {300, 100, 60}, {90, 5, 40, 3, 50, 0, 30}},
    {"late whatever it does", {300, 280, 290}, {40, 22, 24, 20, 25, 21, 19}},
    {"light", {30, 40, 30}, {0, 0, 0, 0, 0, 0, 0}},
};
int main(void)
{
    uint32_t i, j, w, q, k, fails = 0;
    for (i = 0; i < sizeof B / sizeof *B; i++)
        for (j = 1; j < 7; j++) {
            uint32_t moves = 0, after = 0, h = 0, m, lo = 999, bad;
            for (k = 1; k < 3; k++) if (B[i].peak[k] > B[i].peak[h]) h = k;
            for (m = 1; m < 7; m++) if ((m >> h) & 1u && B[i].late[m] < lo) lo = B[i].late[m];
            w_mask = j, bal_n = 0, bal_late = bal_hot = 0, bal_h = 0xFF, bal_forget();
            for (w = 0; w < 100; w++) {                 /* 5 min */
                uint32_t was = w_mask, l = B[i].late[was];
                l = l ? l + rnd(l / 2u + 1u) - l / 4u : 0;
                for (q = 0; q < BAL_WIN; q++) {
                    for (k = 0; k < 3; k++) core_peak[k] = (B[i].peak[k] + rnd(B[i].peak[k] / 8u)) * 16u * 24u;
                    if (q == 600u) bal_late += l, bal_hot += l;
                    bal_n++;
                    core_balance();
                }
                if (w_mask != was) { moves++; if (w > 7) after++; }
            }
            bad = B[i].late[w_mask] > lo + lo / 4u + 1u || after > 2u;
            if (!B[i].late[6] && !B[i].late[1] && moves) bad = 1;
            fails += bad;
            printf("%s%-26s from %u: ends on %u (%u late a window; the best %u), %u moves, %u after 24 s\n",
                   bad ? "FAIL " : "", B[i].name, j, w_mask, B[i].late[w_mask], lo, moves, after);
        }
    {   /* the FM-1, 2026-12-27: track 2 pauses at a window's end, over 85 % but not late with tracks 2 + 3 on CPU1 */
        uint32_t moves = 0;
        w_mask = 6, bal_n = 0, bal_late = bal_hot = 0, bal_h = 0xFF, bal_forget();
        for (w = 0; w < 100; w++) {
            uint32_t was = w_mask;
            for (q = 0; q < BAL_WIN; q++) {
                core_peak[0] = 234u * 384u, core_peak[2] = 65u * 384u;
                core_peak[1] = (w % 3u == 2u && q > 3000u ? 150u : 380u) * 384u;
                if (q == 600u) bal_hot += 9, bal_late += w_mask == 6u ? 0 : 3;
                bal_n++;
                core_balance();
            }
            moves += w_mask != was;
        }
        fails += moves || w_mask != 6u;
        printf("%sthe heaviest pauses: %u moves, ends on %u\n", moves ? "FAIL " : "", moves, w_mask);
    }
    printf(fails ? "balance: %u FAILED\n" : "balance: all ok\n", fails);
    return fails != 0;
}
