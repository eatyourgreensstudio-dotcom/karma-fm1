/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.2 (from MANTRA 0.9.21): the SAMPLE engine (eng_smp.c), on track 3 here (any synth track may play it). A take recorded from the USB input's frames (as audio.c hands them over:
 * usb.c spk_stem) is the input in mono at 22.05 kHz, 8-bit mu-law; its decoding matches cloud.c's table; REC again
 * punches out; a full memory ends the take. The SAMPLE engine plays it at its own pitch at C4, an octave up at C5,
 * backwards with DIR REV, from START for LENGTH, and ends by itself (one shot).
 *   cc -O2 -w -Ibuild/gen -Ifirmware/src -o build/host/smp_test tests/smp_test.c -lm && build/host/smp_test */
#define main hostsim_main
#include "hostsim.c"
#undef main

static int bad;
static void check(const char *what, int ok)
{
    printf("smp: %-84s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}
static void rec_sine(double hz, double amp, uint32_t frames)   /* the input, as spk_mix leaves it, block by block */
{
    static double ph;
    int16_t l[CTL], r[CTL];
    uint32_t done = 0, i;
    while (done < frames) {
        for (i = 0; i < CTL; i++, ph += 2 * M_PI * hz / 44100.0)
            l[i] = r[i] = (int16_t)(amp * sin(ph));
        smp_rec_block(l, r, CTL);
        done += CTL;
    }
}
/* the engine alone: a note on part 3, rendered until done; zero crossings and the peak */
static uint32_t play(int note, int start, int length, int dir, uint32_t *crossings, int32_t *peak, int32_t *first)
{
    static int32_t out[CTL];
    track_t *t = &trk[2];
    voice_t v;
    vmod_t m;
    uint32_t n = 0, i, k;
    int32_t prev = 0;
    memset(&v, 0, sizeof v), memset(&m, 0, sizeof m);
    t->p[P_E0] = (int16_t)start, t->p[P_E1] = (int16_t)length, t->p[P_E2] = 0, t->p[P_E3] = (int16_t)dir;
    m.pitch16 = note * 16, m.amp0 = m.amp1 = 32767;
    v.active = 1;
    smp_note_on(t, &v);
    *crossings = 0, *peak = 0, *first = 0;
    for (k = 0; k < 20000u && !smp_done(t, &v); k++) {
        memset(out, 0, sizeof out);
        smp_render(t, &v, out, CTL, &m);
        for (i = 0; i < CTL; i++, n++) {
            int32_t y = out[i];
            if (n == 2000u)
                *first = y;
            *crossings += (prev < 0) != (y < 0);
            prev = y;
            *peak = y > *peak ? y : -y > *peak ? -y : *peak;
        }
    }
    return n;
}
/* (3.2) MODE: the key held for `held` blocks, then let go; the samples it sounded */
static uint32_t play_held(int mode, uint32_t held)
{
    static int32_t out[CTL];
    track_t *t = &trk[2];
    voice_t v;
    vmod_t m;
    uint32_t n = 0, k;
    memset(&v, 0, sizeof v), memset(&m, 0, sizeof m);
    t->p[P_E0] = 0, t->p[P_E1] = 127, t->p[P_E2] = 0, t->p[P_E3] = 0, t->p[P_E5] = (int16_t)mode;
    m.pitch16 = 60 * 16, m.amp0 = m.amp1 = 32767;
    v.active = 1, v.gate = 1;
    smp_note_on(t, &v);
    for (k = 0; k < 20000u && !smp_done(t, &v); k++) {
        v.gate = k < held;
        smp_render(t, &v, out, CTL, &m);
        n += CTL;
    }
    t->p[P_E5] = 0;
    return n;
}
int main(void)
{
    uint32_t i, ok = 1, len, n, x;
    int32_t pk, f1, f2;
    char b[160];
    host_tracks_init();
    for (i = 0; i < 256u; i++)                          /* the stored byte (~code) decodes as cloud.c's table */
        ok &= smp_ulaw((uint8_t)~i) == CL_ULAW[i];
    check("mu-law: the engine's decoding is cloud.c's CL_ULAW, 0 is silence", ok && smp_ulaw(0) == 0);
    check("ENGINES[4] is SAMPLE; tracks 1-3 may play it, the drums not; no track's default",
          ENGINES[ENGI_SMP] == &ENG_SMP && eng_allowed(&trk[0], ENGI_SMP) && eng_allowed(&trk[1], ENGI_SMP) &&
              eng_allowed(&trk[2], ENGI_SMP) && !eng_allowed(&trk[TRK_DRUM], ENGI_SMP) &&
              eng_default(&trk[0]) != ENGI_SMP && eng_default(&trk[2]) != ENGI_SMP);

    rec_sine(440, 16000, 44100);                        /* REC not pressed: nothing kept */
    check("before REC: no take", smp.len == 0u && !smp.on);
    smp_rec_toggle();
    rec_sine(440, 16000, 44100);
    smp_rec_toggle();
    len = smp.len;
    snprintf(b, sizeof b, "REC, 1 s of 440 Hz, REC: a take of 22064 samples, whole blocks (%u)", len);
    check(b, len == 22064u && !smp.on);
    rec_sine(440, 16000, 4410);
    check("after the punch out: the take as it was", smp.len == len);
    {
        int32_t mx = 0;
        for (i = 1000; i < len; i++)
            mx = smp_at(i) > mx ? smp_at(i) : mx;
        snprintf(b, sizeof b, "the take's peak: the input's (16000: %d)", mx);
        check(b, mx > 15000 && mx < 17000);
    }
    trk[2].engine = trk[2].eng_req = ENGI_SMP;
    /* (KARMA: the track's other engine left its EDIT values; a TAKE preset sets them: SLICE off) */
    for (i = 0; i < 8u; i++)
        trk[2].p[P_E0 + i] = 0;
    n = play(60, 0, 127, 0, &x, &pk, &f1);
    snprintf(b, sizeof b, "C4: the take at its pitch, to its end (%u samples, %u crossings: 880)", n, x);
    check(b, n >= 44000u && n <= 44200u && x >= 870u && x <= 890u && pk > 0);
    n = play(72, 0, 127, 0, &x, &pk, &f2);
    snprintf(b, sizeof b, "C5: an octave up, half as long (%u samples, %u crossings)", n, x);
    check(b, n >= 22000u && n <= 22100u && x >= 870u && x <= 890u);
    n = play(60, 64, 63, 0, &x, &pk, &f2);
    snprintf(b, sizeof b, "START 64, LENGTH 63: a quarter of it (%u samples)", n);
    check(b, n >= 10900u && n <= 11200u);
    n = play(60, 0, 127, 1, &x, &pk, &f2);
    snprintf(b, sizeof b, "DIR REV: the whole take backwards (%u samples, %u crossings)", n, x);
    check(b, n >= 44000u && n <= 44200u && x >= 870u && x <= 890u);

    {                                                   /* (3.2) MODE */
        uint32_t blk = 4410u / CTL;                     /* 0.1 s held */
        n = play_held(0, blk);
        snprintf(b, sizeof b, "MODE ONE SHOT: let go after 0.1 s, plays to the end anyway (%u)", n);
        check(b, n >= 44000u && n <= 44200u);
        n = play_held(1, blk);
        snprintf(b, sizeof b, "MODE GATE: let go after 0.1 s, stops 23 ms later (%u)", n);
        check(b, n >= blk * CTL + SMP_REL - CTL && n <= blk * CTL + SMP_REL + 2u * CTL);
        n = play_held(1, 100000u);
        check("MODE GATE: held past the end, stops at the end", n >= 44000u && n <= 44200u);
        n = play_held(2, 3u * 44128u / CTL);
        snprintf(b, sizeof b, "MODE LOOP: held for 3 takes' worth, goes round, then the fade (%u)", n);
        check(b, n >= 3u * 44128u - CTL && n <= 3u * 44128u + SMP_REL + 2u * CTL);
    }
    {                                                   /* (0.9.22) the slices */
        uint32_t sa, sb, k, ok = 1;
        trk[2].p[P_E4] = 3;                             /* 8 even ones */
        check("SLICE 8: 8 slices", smp_nslices(&trk[2]) == 8u);
        for (k = 0; k < 8u; k++) {
            smp_slice(&trk[2], k, &sa, &sb);
            ok &= sa == len * k / 8u && sb == len * (k + 1u) / 8u;
        }
        check("SLICE 8: each an eighth of the take", ok);
        n = play(60, 0, 127, 0, &x, &pk, &f2);
        snprintf(b, sizeof b, "SLICE 8, C4: the first eighth at the take's pitch (%u samples, %u crossings)", n, x);
        check(b, n >= 5450u && n <= 5560u && x >= 105u && x <= 116u);
        n = play(72, 0, 127, 0, &x, &pk, &f2);
        snprintf(b, sizeof b, "SLICE 8, C5: slice 12 %% 8 = the fifth, the same pitch, not an octave up (%u samples)", n);
        check(b, n >= 5450u && n <= 5560u && x >= 105u && x <= 116u);
        n = play(59, 0, 127, 0, &x, &pk, &f2);
        check("SLICE 8, B3: round below C4 (the last slice)", n >= 5450u && n <= 5560u);
        trk[2].p[P_E4] = 0;
    }
    {                                                   /* AUTO: a take of 5 hits (silence between) cut at the hits */
        static const uint32_t AT[5] = {2000, 9000, 15500, 26000, 33000};
        int16_t l[CTL];
        uint32_t f, k, ok = 1;
        smp_rec_toggle();
        smp_poll(0);                                     /* (the main loop sees it record) */
        for (f = 0; f < 80000u; f += CTL) {
            for (k = 0; k < CTL; k++) {
                uint32_t s = (f + k) / 2u, h, y = 0;
                for (h = 0; h < 5u; h++)
                    if (s >= AT[h] && s < AT[h] + 2500u)
                        y = (uint32_t)(12000.0 * exp(-(double)(s - AT[h]) / 600.0) * (((s / 9u) & 1u) ? 1 : -1) + 20000) - 20000;
                l[k] = (int16_t)(int32_t)y;
            }
            smp_rec_block(l, l, CTL);
        }
        smp_rec_toggle();
        smp_poll(0);
        smp_poll(0);
        trk[2].p[P_E4] = SMP_SL_AUTO;
        snprintf(b, sizeof b, "AUTO: 5 hits, 5 slices (%u: %u %u %u %u %u)", smp_ncut, smp_cut[0], smp_cut[1], smp_cut[2],
                 smp_cut[3], smp_cut[4]);
        check(b, smp_ncut == 5u && smp_nslices(&trk[2]) == 5u);
        for (k = 0; k < 5u && k < smp_ncut; k++)
            ok &= smp_cut[k] <= AT[k] && smp_cut[k] + 400u >= AT[k];
        check("AUTO: each cut just before its hit (within 18 ms), the silence before the first left out", ok && smp_cut[smp_ncut] == smp.len);
        {                                               /* (3.2) SENS: turning it finds the slices again */
            uint32_t lo, hi;
            trk[2].p[P_E6] = -5;
            smp_poll(&trk[2]);
            lo = smp_ncut;
            trk[2].p[P_E6] = 5;
            smp_poll(&trk[2]);
            hi = smp_ncut;
            trk[2].p[P_E6] = 0;
            smp_poll(&trk[2]);
            snprintf(b, sizeof b, "SENS -5 .. 5: found again as it turns, the 5 clear hits at both ends, 0 as before (%u %u %u)", lo, hi, smp_ncut);
            check(b, lo == 5u && hi >= 5u && smp_ncut == 5u);
        }
        trk[2].p[P_E4] = 0;
    }
    {                                                   /* (3.2) REC = BAR, LEVEL */
        uint32_t keep = smp.len, tk = smp.takes;
        const char *msg;
        song.playing = 0, clk_beat = 0;
        msg = smp_rec_press(SMP_REC_BAR);
        rec_sine(220, 8000, 4410);
        check("BAR, stopped: armed, waits for PLAY; the last take kept", smp.arm && !smp.on && smp.len == keep &&
              smp.takes == tk && str_eq(msg, "REC WITH PLAY"));
        song.playing = 1;
        rec_sine(220, 8000, CTL);
        check("BAR: PLAY starts it", smp.on && !smp.arm && smp.takes == tk + 1u);
        rec_sine(220, 8000, 30000);
        clk_beat = 4;                                   /* bar 2 */
        rec_sine(220, 8000, CTL);
        n = smp.bar_len;
        msg = smp_rec_press(SMP_REC_BAR);
        rec_sine(220, 8000, 30000);
        check("BAR: REC again while it plays: ends on the next bar line", smp.on && str_eq(msg, "ENDS ON THE BAR"));
        clk_beat = 8;
        rec_sine(220, 8000, CTL);
        snprintf(b, sizeof b, "BAR: ended there, the take whole bars (%u, %u at bar 2)", smp.len, n);
        check(b, !smp.on && smp.len > n && n > 0u);
        clk_beat = 9;
        smp_rec_press(SMP_REC_BAR);
        rec_sine(220, 8000, 4410);
        check("BAR, playing: waits for the next bar line", smp.arm && !smp.on);
        clk_beat = 12;
        rec_sine(220, 8000, 40000);
        clk_beat = 16;
        rec_sine(220, 8000, 40000);
        n = smp.bar_len;
        rec_sine(220, 8000, SMP_N * 2u);
        snprintf(b, sizeof b, "BAR: the memory full: the take ends at its last bar line (%u)", smp.len);
        check(b, !smp.on && smp.len == n && n > 0u);
        song.playing = 0, clk_beat = 0;
        msg = smp_rec_press(SMP_REC_LVL);
        rec_sine(220, 500, 8820);
        check("LEVEL: armed, quiet input: waits", smp.arm && !smp.on && str_eq(msg, "REC WHEN IT HEARS YOU"));
        rec_sine(220, 9000, 4410);
        check("LEVEL: a sound starts it", smp.on && !smp.arm && smp.len > 0u);
        smp_rec_press(SMP_REC_LVL);
        check("LEVEL: REC again ends it", !smp.on);
        smp_rec_press(SMP_REC_LVL);
        msg = smp_rec_press(SMP_REC_LVL);
        check("armed, REC again: cancelled, nothing recorded", !smp.arm && !smp.on && str_eq(msg, "REC CANCELLED"));
    }
    {                                                   /* (3.2) the take's level */
        int32_t p1;
        smp_rec_toggle();
        smp_poll(0);
        rec_sine(440, 2000, 22050);
        smp_rec_toggle();
        smp_poll(0);
        smp_poll(0);
        play(60, 0, 127, 0, &x, &p1, &f2);
        {
            int32_t g = smp_gain, p0;
            smp_gain = 4096;
            play(60, 0, 127, 0, &x, &p0, &f2);
            smp_gain = g;
            snprintf(b, sizeof b, "a quiet take (2000): brought up when it ends (x %.2f), plays that much louder (%d, %d)",
                     g / 4096.0, p1, p0);
            check(b, g > 13 * 4096 && g < 16 * 4096 && p1 > p0 * 13 && p1 < p0 * 16);
        }
        smp_rec_toggle();
        check("a new take: as it comes in (x 1) while it records", smp_gain == 4096);
        rec_sine(440, 31000, 22050);
        smp_rec_toggle();
        smp_poll(0);
        smp_poll(0);
        check("a loud take: never turned down (x 1)", smp_gain == 4096);
    }
    smp_rec_toggle();                                   /* a new take, to the memory's end */
    check("REC again: a new take from the start", smp.on && smp.len == 0u);
    rec_sine(220, 8000, SMP_N * 2u + 4096u);
    snprintf(b, sizeof b, "the memory full: the take ends by itself (%u of %u, %.2f s)", smp.len, SMP_N, smp.len / 22050.0);
    check(b, !smp.on && smp.len == SMP_N);
    smp.len = 0;
    n = play(60, 0, 127, 0, &x, &pk, &f2);
    check("no take: a step plays nothing", n == 0u);
    printf(bad ? "smp: FAILED\n" : "smp: all ok\n");
    return bad != 0;
}
