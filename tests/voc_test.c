/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.2 (from MANTRA 0.9.25): the VOCODER (vocoder.c) on a SAMPLE track (track 3 here). The words (the mic, the
 * SAMPLE track's voices) shape the carrier (a track, the DRONE, the CHORD); silent words: silence; low words light the
 * low bands, high words the high ones; CHORD follows the SAMPLE track's key, held through voice.c (MANTRA's ended after
 * a block); DRY sets the carrier's own level; MIX the output's; its cost.
 *   cc -O2 -w -Ibuild/gen -Ifirmware/src -Itests -o build/host/voc_test tests/voc_test.c -lm && build/host/voc_test */
#define main hostsim_main
#include "hostsim.c"
#undef main
#include <time.h>

static int bad;
static void check(const char *what, int ok)
{
    printf("voc: %-84s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}
#define N 16384u
static float outbuf[N];
/* the vocoder alone, N samples: the mic a sine of hz at amp (0: silent), or the carrier track's buffer a saw */
static void run(double hz, double amp, int car_saw)
{
    static int32_t l[CTL], r[CTL], sc[CTL], sd[CTL], sr[CTL];
    static double ph, pc;
    uint32_t f, i;
    for (f = 0; f < N; f += CTL) {
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        voc_block_start();
        for (i = 0; i < CTL; i++) {
            voc_mic[i] = (int16_t)(amp * sin(ph)), ph += 2 * M_PI * hz / 44100.0;
            voc_mod[i] = 0;
            (void)car_saw, (void)pc;
        }
        voc_run(l, r, sc, sd, sr, 0, CTL);
        for (i = 0; i < CTL; i++)
            outbuf[f + i] = (float)(l[i] + r[i]);
    }
}
static double band(double lo, double hi)                /* the output's power from lo to hi Hz (the last 4096) */
{
    double p = 0;
    uint32_t k, i, M = 4096u;
    for (k = (uint32_t)(lo * M / 44100.0); k <= (uint32_t)(hi * M / 44100.0); k++) {
        double re = 0, im = 0;
        for (i = 0; i < M; i++) {
            double w = 0.5 - 0.5 * cos(2 * M_PI * i / M), x = outbuf[N - M + i] * w;
            re += x * cos(2 * M_PI * k * i / M), im -= x * sin(2 * M_PI * k * i / M);
        }
        p += re * re + im * im;
    }
    return p;
}
/* a real key (trk_note_on, held 1 s) through the whole mixer: the level while it is held and 0.3 s after; the words: a
 * recorded take, or a live input (3.2, 2026-12-24: CHORD with a take was silent, its keys did not play the words) */
static double keyed(int car, int take, int live, double *after, int *took)
{
    static int32_t o[2u * CTL];
    int16_t l[CTL], r[CTL];
    double ph = 0, s = 0, s2 = 0;
    uint32_t f, i, n = 0, n2 = 0;
    track_t *t = &trk[2];
    host_tracks_init();
    host_preset(t, ENGI_SMP, 0);
    t->p[P_LEVEL] = 100;
    memset(&smp, 0, sizeof smp), smp_live = 0, *took = 0;
    memset(voc_mic, 0, sizeof voc_mic);
    song.g[G_VCAR] = 0, song.g[G_VDRY] = 0, song.g[G_VMIX] = 127, song.g[G_VSHIFT] = 0;
    if (take) {
        smp_rec_toggle();
        for (f = 0; f < 88200u; f += CTL) {
            for (i = 0; i < CTL; i++, ph += 1)
                l[i] = r[i] = (int16_t)(5000 * sin(ph * .0712) + 4000 * sin(ph * .1) + 3000 * sin(ph * .3));
            smp_rec_block(l, r, CTL);
        }
        smp_rec_toggle();
    }
    song.g[G_VCAR] = (int16_t)car;
    for (f = 0; f < 3u * 44100u; f += CTL) {
        uint32_t k = f / CTL;
        if (k == 200u)
            trk_note_on(t, 60, 100);
        if (k == 1578u)
            trk_note_off(t, 60);
        for (i = 0; i < CTL; i++, ph += 1)
            l[i] = r[i] = live ? (int16_t)(5000 * sin(ph * .0712) + 4000 * sin(ph * .1) + 3000 * sin(ph * .3)) : 0;
        voc_mic_take(l, r, CTL);
        mix_block(o, CTL);
        *took |= k > 200u && t->v[0].s[3];
        for (i = 0; i < 2u * CTL; i++) {
            double y = o[i];
            if (k > 600u && k < 1500u) s += y * y, n++;
            if (k > 2000u) s2 += y * y, n2++;
        }
    }
    *after = sqrt(s2 / n2);
    return sqrt(s / n);
}
static double rms(uint32_t a, uint32_t b)
{
    double s = 0;
    uint32_t i;
    for (i = a; i < b; i++)
        s += (double)outbuf[i] * outbuf[i];
    return sqrt(s / (b - a));
}
int main(void)
{
    track_t *t = &trk[2];
    char b[160];
    double lo1, hi1, lo2, hi2, r1;
    host_tracks_init();
    t->engine = t->eng_req = ENGI_SMP;
    t->p[P_LEVEL] = 100, t->p[P_PAN] = 0, t->att = 0, t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
    {
        uint32_t k, pg = NPAGES;
        for (k = 0; k < NPAGES; k++)
            if (!strcmp(PAGES[k].title, "VOCODER"))
                pg = k;
        check("EDIT > VOCODER: CARRIER (OFF, DRONE, CHORD, ROBOT), SHIFT, DRY, MIX",
              pg < NPAGES && PAGES[pg].id[0] == G_VCAR && GP[G_VCAR].max == VOC_ROBOT &&
                  !strcmp(GP[G_VCAR].names[VOC_ROBOT], "ROBOT") &&
                  !strcmp(GP[G_VCAR].names[VOC_DRONE], "DRONE") && !strcmp(GP[G_VSHIFT].label, "SHIFT") &&
                  !strcmp(GP[G_VDRY].label, "DRY") && !strcmp(GP[G_VMIX].label, "MIX") && GP[G_VMIX].def == 127);
    }
    song.g[G_VMIX] = 127, song.g[G_VDRY] = 0;
    song.g[G_VCAR] = VOC_DRONE;
    trk[2].engine = trk[2].eng_req = 0;
    run(400, 12000, 1);
    check("no track plays SAMPLE: nothing", rms(0, N) == 0.0);
    t->engine = t->eng_req = ENGI_SMP;
    song.g[G_VCAR] = VOC_OFF;
    run(400, 12000, 1);
    check("VOCODE OFF: nothing", rms(0, N) == 0.0);

    song.g[G_VCAR] = VOC_DRONE, song.g[G_VSHIFT] = 0;
    run(400, 0, 0);
    snprintf(b, sizeof b, "DRONE, the words silent: silence (%.1f)", rms(N / 2u, N));
    check(b, rms(N / 2u, N) < 50.0);
    run(300, 12000, 0);
    lo1 = band(200, 450), hi1 = band(2000, 4000);
    r1 = rms(N / 2u, N);
    run(3000, 12000, 0);
    lo2 = band(200, 450), hi2 = band(2000, 4000);
    snprintf(b, sizeof b, "DRONE: words at 300 Hz light the low bands (low/high %.0f), at 3 kHz the high (%.3f)", lo1 / (hi1 + 1),
             lo2 / (hi2 + 1));
    check(b, lo1 > 20 * hi1 && hi2 > 20 * lo2);
    {                                                   /* (3.2, the VSM 201) S T F SH: the carrier noise */
        static int32_t l[CTL], r[CTL], sc[CTL], sd[CTL], sr[CTL];
        uint32_t f, i, x = 1u;
        int32_t prev = 0, pd = 0;
        float uvs;
        run(300, 12000, 0);
        uvs = voc_uv;
        for (f = 0; f < N; f += CTL) {                  /* a hiss: white noise differenced twice (+12 dB an octave:
                                                         * an S, its energy up top) */
            voc_block_start();
            for (i = 0; i < CTL; i++) {
                int32_t a = (int32_t)(x = x * 1103515245u + 12345u) >> 18;
                int32_t d = a - prev;
                voc_mic[i] = (int16_t)((d - pd) >> 1), prev = a, pd = d, voc_mod[i] = 0;
            }
            voc_run(l, r, sc, sd, sr, 0, CTL);
        }
        snprintf(b, sizeof b, "VSM: a vowel (300 Hz) voiced (%.2f), a hiss (S) unvoiced: the carrier noise (%.2f)", uvs, voc_uv);
        check(b, uvs < 0.1f && voc_uv > 0.8f);
    }
    song.g[G_VCAR] = VOC_ROBOT;
    run(400, 0, 0);
    snprintf(b, sizeof b, "ROBOT, the words silent: silence (%.1f)", rms(N / 2u, N));
    check(b, rms(N / 2u, N) < 50.0);
    run(300, 12000, 0);
    snprintf(b, sizeof b, "ROBOT: a 300 Hz voice sings through its pulse (%.0f; DRONE %.0f)", rms(N / 2u, N), r1);
    check(b, rms(N / 2u, N) > r1 / 3.0 && rms(N / 2u, N) < r1 * 3.0);
    song.g[G_VCAR] = VOC_DRONE;
    snprintf(b, sizeof b, "DRONE: its level from a -9 dB voice: %.0f (full scale ~65536 a side x 2)", r1);
    check(b, r1 > 3000.0 && r1 < 80000.0);

    song.g[G_VSHIFT] = 4;                                     /* SHIFT up: the 300 Hz voice in higher carrier bands */
    run(300, 12000, 0);
    lo2 = band(200, 450), hi2 = band(450, 1200);
    snprintf(b, sizeof b, "SHIFT 4: the 300 Hz voice's band moved up (above/at %.2f; at 0: under 1)", hi2 / (lo2 + 1));
    check(b, hi2 > lo2);
    song.g[G_VSHIFT] = 0;

    song.g[G_VCAR] = VOC_DRONE;                         /* DRY: the SAMPLE track under the vocoder */
    song.g[G_VDRY] = 0;
    voc_block_start();
    check("DRY 0: the SAMPLE track under the vocoder silent, T1 and T2 as they were",
          voc_lvl(&trk[2], 4096) == 0 && voc_lvl(&trk[0], 4096) == 4096 && voc_lvl(&trk[1], 4096) == 4096);
    song.g[G_VDRY] = 127;
    check("DRY 127: the SAMPLE track at its level", voc_lvl(&trk[2], 4096) == 4096);
    song.g[G_VDRY] = 0;

    song.g[G_VCAR] = VOC_CHORD;                             /* CHORD: SMP's key */
    {
        voice_t v;
        vmod_t m;
        int32_t o[CTL];
        memset(&v, 0, sizeof v), memset(&m, 0, sizeof m);
        v.note = 60, v.vel = 100, v.gate = 1, v.active = 1;
        smp_note_on(t, &v);
        check("CHORD: the SAMPLE track's note plays the chord; held, not done with no take (voice.c ends a done voice)",
              v.ph[2] == 1 && !v.s[3] && smp_chord.note == 60 && !smp_done(t, &v));
        {
            uint32_t f, i;
            static int32_t l[CTL], r[CTL], sc[CTL], sd[CTL], sr[CTL];
            double ph = 0, held = 0, after = 0;
            for (f = 0; f < N; f += CTL) {
                if (f == N / 2u)
                    v.gate = 0;
                if (!smp_done(t, &v))                   /* (as voice.c: a done voice is not rendered) */
                    smp_render(t, &v, o, CTL, &m);
                memset(l, 0, sizeof l), memset(r, 0, sizeof r);
                voc_block_start();
                for (i = 0; i < CTL; i++)
                    voc_mic[i] = (int16_t)(12000 * sin(ph)), ph += 2 * M_PI * 500 / 44100.0, voc_mod[i] = 0;
                voc_run(l, r, sc, sd, sr, 0, CTL);
                for (i = 0; i < CTL; i++) {
                    double y = (double)l[i] + r[i];
                    if (f >= N / 4u && f < N / 2u) held += y * y;
                    if (f >= N / 2u + 4096u) after += y * y;
                }
            }
            snprintf(b, sizeof b, "CHORD: sings while the key is held (%.0f), quiet ~90 ms after (%.0f)", sqrt(held / (N / 4u)),
                     sqrt(after / (N / 2u - 4096u)));
            check(b, sqrt(held / (N / 4u)) > 2000.0 && sqrt(after / (N / 2u - 4096u)) < 100.0 && smp_done(t, &v));
        }
    }
    song.g[G_VCAR] = VOC_DRONE;
    run(300, 12000, 0), run(300, 12000, 0), run(300, 12000, 0), run(300, 12000, 0);   /* (settled after the CHORD) */
    song.g[G_VMIX] = 64;
    run(300, 12000, 0);
    {
        double r50 = rms(N / 2u, N);
        song.g[G_VMIX] = 127;
        run(300, 12000, 0);
        snprintf(b, sizeof b, "MIX 50 %%: half the level of 100 %% (%.0f, %.0f)", r50, rms(N / 2u, N));
        check(b, r50 > 0.4 * rms(N / 2u, N) && r50 < 0.66 * rms(N / 2u, N));   /* (a pure tone at 100 %: into the soft clip) */
    }
    {
        clock_t c0 = clock();
        uint32_t k;
        song.g[G_VCAR] = VOC_DRONE;
        for (k = 0; k < 20; k++)
            run(300, 12000, 0);
        snprintf(b, sizeof b, "cost on this Mac: %.2f us a 32-sample block (~726 us of audio)",
                 (double)(clock() - c0) / CLOCKS_PER_SEC * 1e6 / (20.0 * N / CTL));
        check(b, 1);
    }
    song.g[G_VCAR] = 0;
    {
        double a, h;
        int took;
        h = keyed(VOC_ROBOT, 1, 0, &a, &took);
        snprintf(b, sizeof b, "a key plays the take through ROBOT (%.0f)", h), check(b, h > 2000.0 && took);
        h = keyed(VOC_CHORD, 1, 0, &a, &took);
        snprintf(b, sizeof b, "a key plays the take through its CHORD (%.0f), let go: quiet (%.0f)", h, a);
        check(b, h > 2000.0 && a < 100.0 && took);
        h = keyed(VOC_CHORD, 0, 1, &a, &took);
        snprintf(b, sizeof b, "CHORD, no take: a live voice sings (%.0f), let go: quiet (%.0f)", h, a), check(b, h > 2000.0 && a < 100.0 && !took);
        h = keyed(VOC_CHORD, 1, 1, &a, &took);
        snprintf(b, sizeof b, "CHORD, a take and a live voice: the live one, the take stays quiet (%.0f)", h), check(b, h > 2000.0 && !took);
    }
    printf(bad ? "voc: FAILED\n" : "voc: all ok\n");
    return bad != 0;
}
