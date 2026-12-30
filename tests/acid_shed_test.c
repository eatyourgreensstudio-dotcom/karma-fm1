/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID without oversampling under overload (eng_acid.c, cloud.c modal_cap, voice.c shed_voice): before the drums
 * or a note, from the next note on; full again with a note, once calm; no click at the switch, either way; the level of
 * the two on the factory sounds, and what the light one saves on this computer */
#define main hostsim_main
#include <stddef.h>
#include "hostsim.c"
#undef main
#include <math.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%-86s %s\n", what, ok ? "ok" : "FAIL");
    if (!ok)
        fails++;
}

static void blocks(uint32_t n)
{
    static int32_t o[2 * CTL];
    while (n--)
        mix_block(o, CTL);
}
/* the 303 as the engine sets it for factory sound p, never played yet */
static bass303_t sound(uint32_t p)
{
    bass303_t b;
    host_tracks_init();
    memset(eng_arena_own, 0, sizeof eng_arena_own);
    host_preset(&trk[0], ENGI_ACID, p);
    trk_note_on(&trk[0], 36, 100);
    blocks(1);                                        /* (the knobs reach the 303) */
    b = acid_slot(&trk[0])->b;
    bass303_all_off(&b);
    b.idle = 1, b.started = 0;
    b3_clear_audio_state(&b);
    return b;
}

#define NB 4000u                                      /* blocks, ~2.9 s */
#define STEP 217u                                     /* a 1/16 at 95 BPM, blocks */
/* one line of 1/16 notes, accents and a slide; lite from block `from` to block `to`; hi: up two octaves */
static void line(bass303_t b, float *out, uint32_t from, uint32_t to, int hi)
{
    static const uint8_t N[8] = {36, 36, 48, 39, 36, 46, 43, 51};
    uint32_t k;
    for (k = 0; k < NB; k++) {
        uint32_t s = k / STEP;
        if (k % STEP == 0u)
            bass303_note_on(&b, N[s % 8u] + (hi ? 24 : 0), s % 3u == 0u, s % 5u == 4u);
        if (k % STEP == STEP * 3u / 4u && (s + 1u) % 5u != 4u)
            bass303_note_off(&b);
        bass303_set_lite(&b, k >= from && k < to);
        bass303_render(&b, out + k * CTL, CTL);
    }
}
static float jump(const float *x, uint32_t a, uint32_t z)     /* the largest step in blocks [a, z) */
{
    float m = 0;
    uint32_t i;
    for (i = a * CTL > 1u ? a * CTL : 1u; i < z * CTL; i++) {
        float d = fabsf(x[i] - x[i - 1u]);
        if (d > m)
            m = d;
    }
    return m;
}
static double rms(const float *x)
{
    double s = 0;
    uint32_t i;
    for (i = 0; i < NB * CTL; i++)
        s += (double)x[i] * x[i];
    return sqrt(s / (NB * CTL));
}
static float full[NB * CTL], lite[NB * CTL], sw[NB * CTL];

static void overload(void)
{
    uint32_t i, kills, drums_on, act = 0;
    char t[128];
    track_t *a = &trk[0];
    host_tracks_init();
    memset(eng_arena_own, 0, sizeof eng_arena_own);
    host_preset(a, ENGI_ACID, 0);
    trk_note_on(a, 36, 100);
    trk_note_on(&trk[1], 60, 100);
    trk_note_on(&trk[1], 64, 100);
    trk_note_on(&trk[2], 67, 100);
    drum_on(36, 110); drum_on(42, 100); drum_on(38, 100); drum_on(46, 100); drum_on(49, 100); drum_on(51, 100);
    blocks(20);
    kills = voice_kills, drums_on = drum_active();
    shed_voice(1);
    trk_note_off(a, 36), blocks(20);
    trk_note_on(a, 38, 100);                          /* (it changes with a note) */
    blocks(1);
    for (i = 0; i < NVOICE; i++)
        act += trk[1].v[i].active && trk[1].v[i].stage != 4u;
    snprintf(t, sizeof t, "overload, first shed: ACID light, no note (%u on) nor drum (%u) cut", act, drum_active());
    check(acid_slot(a)->b.lite && voice_kills == kills && act == 2u && drum_active() == drums_on, t);
    shed_voice(1), blocks(1);
    check(modal_cap == 20u && (voice_kills > kills || drum_active() < drums_on), "overload, the next shed: on to the drums / the notes");
}

/* CUT, RES and ENV near the top: the light one would sing louder, so ACID stays full and takes no shed; below that corner
 * no peak much above the full one's */
static void corner(void)
{
    static const int V[6] = {40, 72, 88, 100, 114, 127};
    track_t *a = &trk[0];
    uint32_t w, c, r, e, i, bad = 0;
    char t[128];
    host_tracks_init();
    memset(eng_arena_own, 0, sizeof eng_arena_own);
    host_preset(a, ENGI_ACID, 0);
    a->p[P_E1] = a->p[P_E2] = a->p[P_E3] = 127;
    modal_cap = 20u, modal_seen = 0;
    trk_note_on(a, 36, 100);
    blocks(1);
    check(!acid_slot(a)->b.lite && !modal_seen, "CUT, RES, ENV at the top, overloaded: full, and no shed taken");
    modal_cap = 24u;
    for (w = 0; w < 2u; w++)
        for (c = 0; c < 6u; c++)
            for (r = 0; r < 6u; r++)
                for (e = 0; e < 6u; e++) {
                    bass303_t b;
                    float pf = 0, pl = 0;
                    if (V[c] + V[r] + V[e] >= 320)
                        continue;
                    b = sound(0);
                    bass303_set(&b, BASS303_WAVE, (int)w), bass303_set(&b, BASS303_CUTOFF, V[c]);
                    bass303_set(&b, BASS303_RESO, V[r]), bass303_set(&b, BASS303_ENVMOD, V[e]);
                    line(b, full, NB, NB, 1), line(b, lite, 0, NB, 1);
                    for (i = 0; i < NB * CTL; i++) {
                        pf = fabsf(full[i]) > pf ? fabsf(full[i]) : pf;
                        pl = fabsf(lite[i]) > pl ? fabsf(lite[i]) : pl;
                    }
                    bad += !(pl < pf * 1.5f) || fabs(20.0 * log10(rms(lite) / rms(full))) > 1.0;
                }
    snprintf(t, sizeof t, "every other CUT, RES, ENV: the light one within 1 dB and 1.5 times the peak (%u not)", bad);
    check(!bad, t);
}

static void halves(uint32_t n, int over)
{
    while (n--)
        modal_calm_half(over);
}
static void back(void)
{
    track_t *a = &trk[0];
    host_tracks_init();
    memset(eng_arena_own, 0, sizeof eng_arena_own);
    host_preset(a, ENGI_ACID, 0);
    modal_cap = 24u;
    trk_note_on(a, 36, 100);
    blocks(20);
    shed_voice(0);
    blocks(20);
    check(modal_cap == 20u && !acid_slot(a)->b.lite, "overload: the note sounding goes on as it is");
    trk_note_off(a, 36), blocks(20);
    trk_note_on(a, 38, 100);
    blocks(20);
    check(acid_slot(a)->b.lite, "the next note: light");
    halves(171u, 0);
    trk_note_off(a, 38), blocks(20);
    trk_note_on(a, 40, 100);
    blocks(20);
    check(acid_slot(a)->b.lite, "not calm for long enough: light");
    halves(1u, 0);
    blocks(20);
    check(modal_cap == 24u && acid_slot(a)->b.lite, "~1 s calm: the note sounding goes on as it is");
    trk_note_off(a, 40), blocks(20);
    trk_note_on(a, 36, 100);
    blocks(1);
    check(!acid_slot(a)->b.lite, "the next note: full");
}

/* the switch comes with a note: the largest step in the 512 samples from it, against the larger of the two without a
 * switch in the same samples */
static void clicks(void)
{
    uint32_t p, hi, s, dir;
    for (dir = 0; dir < 2u; dir++) {
        float add = 0, own = 0;
        char t[160];
        for (p = 0; p < NELEM(ACID_PRESETS); p++)
            for (hi = 0; hi < 2u; hi++) {
                bass303_t b = sound(p);
                line(b, full, NB, NB, (int)hi);
                line(b, lite, 0, NB, (int)hi);
                own = jump(full, 0, NB) > own ? jump(full, 0, NB) : own;
                for (s = 2; s < NB / STEP; s++) {
                    uint32_t k = s * STEP;
                    float j, f, l;
                    if (dir && s % 5u == 4u)
                        continue;                     /* (held into: acid_note_on waits for the next) */
                    line(b, sw, dir ? k - STEP : k, dir ? k : NB, (int)hi);   /* light from k, or full again at k */
                    j = jump(sw, k, k + 16u);
                    f = jump(full, k, k + 16u), l = jump(lite, k, k + 16u);
                    f = f > l ? f : l;
                    add = j - f > add ? j - f : add;
                }
            }
        snprintf(t, sizeof t, "switch to %s with a note: adds %.4f to the largest step at most (the sound's own: %.3f)",
                 dir ? "full " : "light", add, own);
        check(add <= 0.03f, t);
    }
}

static void levels(void)
{
    uint32_t p, i;
    for (p = 0; p < NELEM(ACID_PRESETS); p++) {
        bass303_t b = sound(p);
        double db, peak = 0;
        char t[128];
        line(b, full, NB, NB, 0);
        line(b, lite, 0, NB, 0);
        for (i = 0; i < NB * CTL; i++)
            if (!(fabs(lite[i]) <= peak))
                peak = fabs(lite[i]);
        db = 20.0 * log10(rms(lite) / rms(full));
        snprintf(t, sizeof t, "%-11s light against full: %+.2f dB (peak %.2f)", ACID_PRESETS[p].name, db, peak);
        check(fabs(db) < 1.5 && peak < 2.0, t);
    }
}

static void cost(void)
{
    uint32_t p, r;
    double sf = 0, sl = 0;
    for (p = 0; p < NELEM(ACID_PRESETS); p++) {
        bass303_t b = sound(p);
        uint64_t bf = ~0ull, bl = ~0ull, t0, d;
        for (r = 0; r < 60u; r++) {                   /* the best of 60: ~3 min of audio each */
            t0 = now_ns();
            line(b, full, NB, NB, 0);
            d = now_ns() - t0;
            bf = d < bf ? d : bf;
            t0 = now_ns();
            line(b, lite, 0, NB, 0);
            d = now_ns() - t0;
            bl = d < bl ? d : bl;
        }
        printf("%-11s render on this computer: full %.1f, light %.1f ns a sample: %.2f\n", ACID_PRESETS[p].name,
               (double)bf / (NB * CTL), (double)bl / (NB * CTL), (double)bl / (double)bf);
        sf += (double)bf, sl += (double)bl;
    }
    printf("all six: light / full = %.2f\n", sl / sf);
}

int main(void)
{
    back();
    overload();
    corner();
    clicks();
    levels();
    cost();
    printf(fails ? "acid shed: %d FAILED\n" : "acid shed: all ok\n", fails);
    return fails != 0;
}
