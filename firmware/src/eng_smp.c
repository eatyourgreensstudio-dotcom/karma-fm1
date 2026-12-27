/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.2: the SAMPLE engine and its recorder (from MANTRA 0.9.21-0.9.22, where it is the SMP track; Ariel, MANTRA:
 * "record a mic into the FM-1 ... punch record it"). The FM-1 can't hear (its codec only plays), so the sound comes
 * in over USB (usb.c FELUCCA_UAC_SPK: the Mac or a phone plays into the FM-1). In KARMA, SAMPLE is an engine any synth
 * track (1-3) may pick: its presets TAKE .. are at the end of PRESETS. REC on its EDIT page starts a take and stops
 * it; a take is the input in mono, 22.05 kHz, 8-bit mu-law (~2.97 s), one for all tracks, in RAM until the FM-1 is
 * switched off. A note plays it: START, LENGTH, TUNE, DIR; MODE one shot to its end, GATE or LOOP while held; C4
 * the take's own pitch; SLICE cuts it (2, 4, 8, 16 or AUTO: where it hits, SENS how easily) and the key picks the
 * slice; REC (SAMPLE 2) when REC starts the take: NOW, on the next BAR, or at a sound (LEVEL).
 * Its memory: the DELAY's buffer went 8-bit mu-law (fx.c dly_buf), 64 KB */
#ifndef SMP_N
#define SMP_N 65536u                                    /* the take's samples at most: 2.97 s (the DELAY's old half) */
#endif
#define SMP_FS 22050u
#define SMP_ROOT 60                                     /* C4: the take at its own pitch */
static uint8_t smp_mem[SMP_N] __attribute__((section(".pool.a")));   /* mu-law, its bits turned over (0 = silence) */
static struct {
    volatile uint8_t on;                                /* recording (the audio ISR writes) */
    volatile uint32_t len;                              /* the take's samples (growing while it records) */
    uint32_t takes;                                     /* takes so far (the UI: a new one) */
    int32_t acc;                                        /* the input's two frames summed (L R L R) */
    uint8_t odd;
    volatile uint8_t arm;                               /* REC armed: waits for the next bar (BAR) or a sound (LEVEL) */
    volatile uint8_t bar;                               /* the take records whole bars (REC = BAR) */
    volatile uint8_t out;                               /* BAR: REC pressed again: the take ends on the next bar line */
    volatile uint32_t at_bar;                           /* BAR: the bar it is in (0xFFFFFFFF: stopped, starts with PLAY) */
    volatile uint32_t bar_len;                          /* BAR: the take's length at its last bar line */
} smp;
static uint32_t smp_ncut;                               /* (0.9.22, below: AUTO's slices found) */
/* (3.2) the take's level: when it ends its loudest peak is brought to about -1 dBFS (x 1 .. x 16, Q12; never down),
 * a quiet mic or one on one side only (the take is (L + R) / 2) plays as loud as any */
#define SMP_G1 4096
#define SMP_GMAX (16 * SMP_G1)
#define SMP_TOP 29000
static volatile int32_t smp_gain = SMP_G1;

/* stored byte -> 16 bits: G.711 mu-law (cloud.c CL_RD's, without its table: this file comes before cloud.c) */
static inline int32_t smp_ulaw(uint32_t u)
{
    int32_t t = (int32_t)(((u & 0x0Fu) << 3) + 0x84u) << ((u & 0x70u) >> 4);
    return (u & 0x80u) ? 0x84 - t : t - 0x84;
}
static inline int32_t smp_at(uint32_t i) { return smp_ulaw(smp_mem[i < SMP_N ? i : SMP_N - 1u]); }

/* (3.2) REC (SAMPLE 2, knob 4): NOW starts the take at once; BAR on the next bar line (or with PLAY, stopped) and
 * keeps whole bars: REC again ends it on the next bar line, a full memory at the last one; LEVEL when the input
 * gets loud (SMP_LVL). Armed, the last take still plays; REC again while armed: not recorded */
#define SMP_REC_NOW 0
#define SMP_REC_BAR 1
#define SMP_REC_LVL 2
#define SMP_LVL 1200                                    /* LEVEL: the input's peak that starts the take (about -29 dBFS) */
static const char *const N_SMP_REC[] = {"NOW", "BAR", "LEVEL"};
static void smp_begin(void)                             /* (the UI, or the audio ISR when armed) */
{
    smp.acc = 0, smp.odd = 0;
    smp.len = 0;                                        /* (before on: the ISR starts at 0) */
    smp.bar_len = 0;
    smp_ncut = 0;
    smp_gain = SMP_G1;                                  /* (as it records: as it comes in) */                                       /* (AUTO: found again when it ends) */
    smp.takes++;
    smp.arm = 0;
    smp.on = 1;
}
static const char *smp_rec_press(int32_t mode)          /* the UI: REC on SAMPLE's EDIT page; the message to show */
{
    if (smp.arm) {
        smp.arm = 0;
        return "REC CANCELLED";
    }
    if (smp.on) {
        if (smp.bar && song.playing && smp.bar_len) {
            smp.out = 1;                                /* (smp_rec_block ends it on the bar line) */
            return "ENDS ON THE BAR";
        }
        smp.on = 0;                                     /* punch out: the take ends here */
        return "TAKE DONE";
    }
    mode = clamp(mode, SMP_REC_NOW, SMP_REC_LVL);
    smp.bar = mode == SMP_REC_BAR, smp.out = 0;
    if (mode == SMP_REC_NOW) {
        smp_begin();
        return "REC TAKE";
    }
    smp.at_bar = song.playing ? clk_beat >> 2 : 0xFFFFFFFFu;
    smp.arm = (uint8_t)mode;
    return mode == SMP_REC_BAR ? (song.playing ? "REC ON THE NEXT BAR" : "REC WITH PLAY") : "REC WHEN IT HEARS YOU";
}
static void smp_rec_toggle(void) { (void)smp_rec_press(SMP_REC_NOW); }   /* (tests) */
/* ---- (MANTRA 0.9.22) the slices: SLICE (EDIT 5) OFF, 2, 4, 8, 16 even ones, or AUTO: cut where the take hits (its onsets,
 * found when a take ends: smp_poll). A key or a step's note picks the slice: C4 the first, C#4 the second ..,
 * round again past the last (and below C4); the slice plays at the take's pitch (TUNE moves it) */
#define SMP_MAXSL 16u
#define SMP_SL_AUTO 5
static const char *const N_SMP_SLC[] = {"OFF", "2", "4", "8", "16", "AUTO"};
static uint32_t smp_cut[SMP_MAXSL + 1u];                /* AUTO: the slices' starts (smp_cut[smp_ncut] = the take's end) */
static uint32_t smp_ncut;                               /* AUTO: slices found (0: not analysed) */
static uint32_t smp_nslices(const track_t *t)
{
    int32_t m = clamp(t->p[P_E4], 0, SMP_SL_AUTO);
    return m == SMP_SL_AUTO ? (smp_ncut ? smp_ncut : 1u) : m ? 1u << m : 0u;
}
static void smp_slice(const track_t *t, uint32_t k, uint32_t *a, uint32_t *b)   /* slice k's span */
{
    uint32_t len = smp.len, ns = smp_nslices(t);
    k %= ns ? ns : 1u;
    if (clamp(t->p[P_E4], 0, SMP_SL_AUTO) == SMP_SL_AUTO && smp_ncut)
        *a = smp_cut[k], *b = smp_cut[k + 1u];
    else
        *a = (uint32_t)((uint64_t)len * k / (ns ? ns : 1u)), *b = (uint32_t)((uint64_t)len * (k + 1u) / (ns ? ns : 1u));
}
/* AUTO: the onsets. The take's level in blocks of 256 samples (11.6 ms); a block much louder than the two before
 * it (x 2, over 1/40 of the loudest) starts a slice, 8 blocks (93 ms) after the last at least; the first slice from
 * the take's start; 16 at most. A block early (64 samples) so the hit's front isn't cut */
/* (3.2) SENS (SAMPLE 2, knob 3) -5 .. 5: how easily a block counts as a hit: the ratio over the blocks before it
 * (x 4 .. x 1.25, in 16ths; 0 = x 2), the quietest hit (1/20 .. 1/80 of the loudest; 0 = 1/40), the shortest slice */
static const uint8_t SMP_SENS_R[11] = {64, 54, 46, 40, 36, 32, 29, 26, 24, 22, 20};
static const uint8_t SMP_SENS_F[11] = {20, 23, 27, 31, 35, 40, 46, 53, 60, 70, 80};
static const uint8_t SMP_SENS_G[11] = {12, 11, 10, 9, 9, 8, 7, 7, 6, 6, 5};
static int32_t smp_sens;                                /* the SENS the slices were found with */
static void smp_analyse(void)
{
    uint32_t len = smp.len, nb = len / 256u, j, i, last = 0, top = 1, lead, k = (uint32_t)(clamp(smp_sens, -5, 5) + 5);
    uint32_t r = SMP_SENS_R[k], fl, gap = SMP_SENS_G[k];
    static uint32_t e[SMP_N / 256u + 1u];
    for (j = 0; j < nb; j++) {
        uint32_t s = 0;
        for (i = 0; i < 256u; i++) {
            int32_t x = smp_at(j * 256u + i);
            s += (uint32_t)(x < 0 ? -x : x) >> 4;
        }
        e[j] = s;
        top = s > top ? s : top;
    }
    fl = top / SMP_SENS_F[k];
    lead = nb > 1u && (e[0] > fl || e[1] > fl);         /* the take starts with sound */
    smp_cut[0] = 0, smp_ncut = 1;
    for (j = 2; j < nb && smp_ncut < SMP_MAXSL; j++) {
        uint32_t before = (e[j - 1u] + e[j - 2u]) / 2u;
        if (e[j] > fl && e[j] * 16u > before * r + top / 200u * 16u && (!last || j - last >= gap)) {
            uint32_t at = j * 256u > 64u ? j * 256u - 64u : 0u;
            if (!lead)
                smp_cut[0] = at;                        /* quiet before the first hit: the first slice starts at it */
            else if (at > smp_cut[smp_ncut - 1u] + 1024u)
                smp_cut[smp_ncut++] = at;
            last = j;
        }
        lead |= e[j] > fl;                              /* (something heard before the next hit) */
    }
    smp_cut[smp_ncut] = len;
}
static void smp_level(void)                             /* a take ended: its gain */
{
    uint32_t i, len = smp.len, pk = 1;
    for (i = 0; i < len; i++) {
        int32_t x = smp_at(i);
        uint32_t a = (uint32_t)(x < 0 ? -x : x);
        pk = a > pk ? a : pk;
    }
    i = (uint32_t)SMP_TOP * SMP_G1 / pk;
    smp_gain = (int32_t)(i > (uint32_t)SMP_GMAX ? (uint32_t)SMP_GMAX : i < (uint32_t)SMP_G1 ? (uint32_t)SMP_G1 : i);
}
static void smp_poll(const track_t *t)                  /* the main loop: a take ended (REC, or the memory full), or
                                                         * SENS turned on t (the track shown, if it is a SAMPLE) */
{
    static uint8_t was;
    int32_t sens = t ? clamp(t->p[P_E6], -5, 5) : smp_sens;
    if (was && !smp.on)
        smp_level();
    if ((was && !smp.on) || (sens != smp_sens && !smp.on && smp.len >= 64u)) {
        smp_sens = sens;
        smp_analyse();
    }
    smp_sens = sens;
    was = smp.on;
}
static uint8_t cl_mulaw(int32_t pcm);                   /* (cloud.c, after this file) */
/* the audio ISR (audio.c): the block's input frames (usb.c spk_stem) into the take, two frames a sample */
/* (KARMA 3.2) noinline: its loop, inlined in the audio IRQ, counted against the IRQ's own budget (target_budget.py)
 * though it only runs while a take records */
static __attribute__((noinline)) void smp_rec_block(const int16_t *l, const int16_t *r, uint32_t n)
{
    uint32_t i, w, bar;
    if (smp.arm) {                                      /* (3.2) armed: the next bar, or a sound */
        if (smp.arm == SMP_REC_BAR) {
            if (!song.playing || (clk_beat >> 2) == smp.at_bar)
                return;
            smp.at_bar = clk_beat >> 2;
        } else {
            uint32_t pk = 0;
            for (i = 0; i < n; i++) {
                int32_t x = (int32_t)l[i] + (int32_t)r[i];
                x = x < 0 ? -x : x;
                pk = (uint32_t)x > pk ? (uint32_t)x : pk;
            }
            if (pk < 2u * SMP_LVL)
                return;
        }
        smp_begin();
    }
    if (!smp.on)
        return;
    bar = clk_beat >> 2;
    if (smp.bar && song.playing && bar != smp.at_bar) { /* BAR: a bar line, the take so far is whole bars */
        smp.at_bar = bar;
        smp.bar_len = smp.len;
        if (smp.out) {
            smp.on = 0;
            return;
        }
    }
    w = smp.len;
    for (i = 0; i < n; i++) {
        smp.acc += (int32_t)l[i] + (int32_t)r[i];
        if (smp.odd) {
            if (w >= SMP_N) {
                smp.on = 0;                             /* full: the take ends (BAR: at its last bar line) */
                if (smp.bar && smp.bar_len >= 64u)
                    w = smp.bar_len;
                break;
            }
            smp_mem[w++] = (uint8_t)~cl_mulaw(smp.acc >> 2);
            smp.acc = 0;
        }
        smp.odd ^= 1u;
    }
    smp.len = w;
}

/* ---- the SAMPLE engine: v->ph[0] the read position (a sample of the take), ph[1] its fraction (Q16); s[0] the
 * span's start, s[1] its end, s[2] the direction (1, -1), s[3] playing, s[4] samples since the start (the fade in),
 * s[5] the slices (0: not sliced), s[6] the slice playing, s[7] the release left (MODE GATE, LOOP).
 * (3.2) MODE (SAMPLE 2, knob 2): ONE SHOT plays to the span's end whatever the gate; GATE stops when the key or the
 * step lets go (a short fade); LOOP goes round the span while it is held, then the same fade */
#define SMP_FADE 64
/* (3.2, MANTRA 0.9.25) VOCODER > CARRIER CHORD: the SAMPLE track's keys and steps play the vocoder's chord synth
 * (vocoder.c): the note, its velocity, the key held; seen: a voice rendered it this block (else it is let go). The
 * vocoder's track: the first playing SAMPLE. ph[2] = 1: such a voice. The key plays the take too, at its own pitch
 * and while it is held: the chord's words (without them a take was silent on CHORD, Ariel 2026-12-24). A live input
 * heard in the last second (smp_live) is the words instead: the take is not started, one playing fades */
static struct { volatile uint8_t note, vel, gate, seen; } smp_chord;
static volatile uint16_t smp_live;                      /* blocks left of a live input (vocoder.c voc_mic_take) */
#define SMP_VOC_CHORD 2                                 /* (vocoder.c VOC_CHORD) */
static int smp_is_chord(const track_t *t)
{
    uint32_t k;
    if (song.g[G_VCAR] != SMP_VOC_CHORD)
        return 0;
    for (k = 0; k < NPART && trk[k].engine != ENGI_SMP; k++)
        ;
    return t == &trk[k];
}
#define SMP_REL 1024                                    /* GATE, LOOP: the fade after the gate (23 ms) */
#define SMP_ONE 0
#define SMP_GATE 1
#define SMP_LOOP 2
static const char *const N_SMP_MODE[] = {"1SHOT", "GATE", "LOOP"};
static void smp_note_on(track_t *t, voice_t *v)
{
    const int16_t *e = &t->p[P_E0];
    uint32_t len = smp.len, st, span, a = 0, b = len, ns = smp_nslices(t);
    v->s[3] = 0, v->ph[2] = 0;
    if (smp_is_chord(t)) {                              /* (3.2) the vocoder's chord; its words: live, or the take */
        v->ph[2] = 1;
        smp_chord.note = v->note, smp_chord.vel = v->vel, smp_chord.gate = 1, smp_chord.seen = 1;
        if (smp_live)
            return;
    }
    if (len < 64u)
        return;                                         /* no take yet: silence */
    v->s[5] = (int32_t)ns, v->s[6] = 0;
    if (ns) {                                           /* (0.9.22) the note picks the slice: START, LENGTH in it */
        uint32_t k = (uint32_t)(((int32_t)v->note - SMP_ROOT) % (int32_t)ns + (int32_t)ns) % ns;
        smp_slice(t, k, &a, &b);
        v->s[6] = (int32_t)k;
    }
    st = a + (uint32_t)((uint64_t)(b - a) * (uint32_t)clamp(e[0], 0, 127) / 128u);
    span = (uint32_t)((uint64_t)(b - st) * (uint32_t)(clamp(e[1], 0, 127) + 1) / 128u);
    if (span < 64u)
        span = len - st < 64u ? len - st : 64u;
    v->s[0] = (int32_t)st, v->s[1] = (int32_t)(st + span);
    v->s[2] = e[3] ? -1 : 1;
    v->ph[0] = e[3] ? st + span - 1u : st, v->ph[1] = 0;
    v->s[3] = 1, v->s[4] = 0, v->s[7] = SMP_REL;
}
__attribute__((aligned(32))) static void smp_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    uint32_t i, idx = v->ph[0], fr = v->ph[1], inc, st = (uint32_t)v->s[0], end = (uint32_t)v->s[1];
    int32_t dir = v->s[2], age = v->s[4], mode = clamp(t->p[P_E5], SMP_ONE, SMP_LOOP), rel = v->s[7], g = smp_gain;
    uint32_t held = v->ph[2] ? v->gate && !smp_live : mode == SMP_ONE || v->gate;
    float semi = (v->s[5] || v->ph[2] ? 0.0f : (float)m->pitch16 * (1.0f / 16.0f) - (float)SMP_ROOT) + (float)t->p[P_E2];   /* (sliced:
                                                         * the key picked the slice, its pitch the take's) */
    if (v->ph[2]) {                                     /* (3.2) the chord's key: held or let go */
        smp_chord.note = v->note, smp_chord.gate = v->gate, smp_chord.seen = 1;
    }
    if (!v->s[3])
        return;
    semi = semi > 48.0f ? 48.0f : semi < -48.0f ? -48.0f : semi;
    inc = (uint32_t)(32768.0f * fm_exp2f(semi * (1.0f / 12.0f)));   /* Q16 take samples an output sample (22.05 / 44.1) */
    for (i = 0; i < n; i++) {
        int32_t a = smp_at(idx), b = smp_at(dir > 0 ? idx + 1u : idx > st ? idx - 1u : idx), y;
        uint32_t left = dir > 0 ? end - idx : idx - st + 1u, step;
        y = a + (int32_t)(((int64_t)(b - a) * (int32_t)(fr >> 1)) >> 15);
        y = (y * g) >> 12;                              /* (3.2) the take's level */
        if (age < SMP_FADE)                             /* no click at the start or the end */
            y = y * age / SMP_FADE;
        if (left < (uint32_t)SMP_FADE)
            y = y * (int32_t)left / SMP_FADE;
        if (!held) {                                    /* GATE, LOOP: let go: the fade out */
            if (rel <= 0) {
                v->s[3] = 0;
                break;
            }
            y = y * rel / SMP_REL;
            rel--;
        }
        out[i] += voice_amp(y, m, i) << 1;
        age += age < SMP_FADE;
        fr += inc;
        step = fr >> 16, fr &= 0xFFFFu;
        if (dir > 0) {
            idx += step;
            if (idx + 1u >= end) {
                if (mode == SMP_LOOP) {                 /* round again (the fades: no click at the seam) */
                    idx = st, age = 0;
                    continue;
                }
                v->s[3] = 0;
                break;
            }
        } else {
            if (step > idx - st) {
                if (mode == SMP_LOOP) {
                    idx = end - 1u, age = 0;
                    continue;
                }
                v->s[3] = 0;
                break;
            }
            idx -= step;
        }
    }
    v->ph[0] = idx, v->ph[1] = fr, v->s[4] = age, v->s[7] = rel;
}
static int smp_done(track_t *t, voice_t *v) { (void)t; return !v->s[3] && !(v->ph[2] && v->gate); }   /* (the chord's key: held) */
static const char *const N_SMP_DIR[] = {"FWD", "REV"};
static const preset_t SMP_PRESETS[] = {
    /* name, {START, LENGTH, TUNE, REVERSE, SLICE}, {A D S R}, fenv, mono */
    {"TAKE", {0, 127, 0, 0}, {0, 0, 127, 10}, 0, 1, FX(0, 0, 0, 0)},
    {"TAKE CHOPS", {0, 127, 0, 0, SMP_SL_AUTO}, {0, 0, 127, 10}, 0, 1, FX(0, 0, 0, 0)},   /* (0.9.22) */
    {"TAKE 8THS", {0, 127, 0, 0, 3}, {0, 0, 127, 10}, 0, 1, FX(0, 0, 0, 0)},
    {"TAKE REVERSED", {0, 127, 0, 1}, {0, 0, 127, 10}, 0, 1, FX(0, 0, 0, 0)},
    {"TAKE DOWN", {0, 127, -12, 0}, {0, 0, 127, 10}, 0, 1, FX(0, 0, 0, 0)},
};
static const engine_t ENG_SMP = {
    .name = "SAMPLE",
    .page_title = {"SAMPLE", "SAMPLE 2"},
    .edit = {{"START", F_PCT, 0, 127, 0, 0, 0}, {"LENGTH", F_PCT, 0, 127, 127, 0, 0}, {"TUNE", F_INT, -24, 24, 0, 0, 0},
             {"DIR", F_ENUM, 0, 1, 0, N_SMP_DIR, 0},
             {"SLICE", F_ENUM, 0, SMP_SL_AUTO, 0, N_SMP_SLC, 0},   /* (MANTRA 0.9.22) */
             {"MODE", F_ENUM, SMP_ONE, SMP_LOOP, SMP_ONE, N_SMP_MODE, 0}, {"SENS", F_INT, -5, 5, 0, 0, 0},
             {"REC", F_ENUM, SMP_REC_NOW, SMP_REC_LVL, SMP_REC_NOW, N_SMP_REC, 0}},   /* (3.2) */
    .presets = SMP_PRESETS,
    .npresets = NELEM(SMP_PRESETS),
    .note_on = smp_note_on,
    .render = smp_render,
    .fil_page = -1,
    .color = 0x9A60,
    .macro = {P_E0, P_E1, P_E2, P_E3},
    .poly = 1,
    .ownenv = 1,                                        /* its own end: the take's (one shot) or its fade (GATE, LOOP) */
    .done = smp_done,
};
