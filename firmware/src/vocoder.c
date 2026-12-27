/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.2: the VOCODER (from MANTRA 0.9.25, vocoder.c; Ariel: "lets do the vocoder next"). Included by fx.c;
 * mix_block runs it: on CPU1 after its tracks (fx.c w_voc, on the last block's words), else on CPU0 after the drums.
 *
 * Its page (EDIT > VOCODER, on a track playing SAMPLE; settings of the FM-1, not in a project or a sound):
 *   CARRIER  OFF, DRONE (a minor chord in SEQ > HARMONY's KEY, always there), CHORD (the SAMPLE track's keys and
 *            steps play a minor-7 chord, singing the take or a live voice), ROBOT (one narrow pulse on the KEY's root, F2 .. E3, always
 *            there: the Kraftwerk vocoder's buzz). (Ariel 2026-12-09: "old school", T1 T2 T3 and DRUMS as carriers
 *            gone: the vocoder always CPU1's)
 *   SHIFT    the voice's formants moved by -4 .. 4 bands (down: bigger, up: smaller)
 *   DRY      what is heard of the SAMPLE track's take and the mic under it (0: only the vocoder)
 *   MIX      the vocoder's own level
 * The voice (the words): the first track playing SAMPLE (its take, its chops), before its LEVEL, and the USB input
 * (the mic: audio.c, a block late). Out: that track's LEVEL, PAN, MUTE, sends and its stem (USB STEMS: channel 8).
 *
 * A channel vocoder at 22.05 kHz: VOC_NB band-passes (TPT SVF, 110 Hz .. 7.6 kHz) on the words, as many on the carrier; each
 * band of the carrier scaled by the words' envelope over the carrier's own (flattened: hats and noise talk as well as
 * a saw); the words' highs (over ~4.5 kHz: S, T, K) added as they are. ~1.4 k float ops a block of 32. */

#ifndef VOC_TUNE
#define VOC_TUNE 1                                      /* (the tuning: below) */
#endif
#ifndef VOC_NB
#if VOC_TUNE
#define VOC_NB 12u                                      /* (KARMA 3.2, Ariel 2026-12-11: 12, for a stable FM-1; ~0.55
                                                         * octave apart, Q 8, the bands up to ~2.4 kHz at the quarter
                                                         * rate: ~38 % less than 16 (2026-12-09: the VSM 201's narrow
                                                         * bands, 16; 20 scored a little clearer but overloaded) */
#else
#define VOC_NB 16u
#endif
#endif
#define VOC_SR 22050.0f
enum { VOC_OFF, VOC_DRONE, VOC_CHORD, VOC_ROBOT };   /* (params.c N_VOC_CAR) */

static int32_t voc_mod[CTL];                            /* this block: SMP's voices (the words) */
static int32_t voc_mod_p[CTL];                          /* (3.2, CPU1's vocoder) the last block's words: the SAMPLE track on
                                                         * either core, the vocoder on CPU1 a block behind it (0.73 ms) */
static struct { uint8_t note, vel, gate, seen; } voc_ch; /* (the same) the last block's CHORD key (eng_smp.c smp_chord) */
static uint8_t voc_pipe;                                /* voc_run on the last block's (voc_mod_p, voc_ch): CPU1's */
static uint8_t voc_cn;                                  /* this run's CHORD key (voc_notes) */
static int16_t voc_mic[CTL];                            /* the USB input, mono (the last block's: audio.c) */
static int32_t voc_mic_dry = 32767;                     /* the mic's monitoring under DRY (usb.c spk_mix) */
static struct {
    float mz1[VOC_NB], mz2[VOC_NB], cz1[VOC_NB], cz2[VOC_NB], cz3[VOC_NB], cz4[VOC_NB];   /* the band-passes' states
                                                         * (the carrier's: two in a row, its skirts steep) */
    float em[VOC_NB], ec[VOC_NB], g[VOC_NB];            /* the envelopes, the bands' gains (the last block's) */
    float hp1, hp2, hx1, hx2;                           /* the words' highs: two one-pole high-passes */
    float last, ph[10], cenv;                           /* the output's last half-rate sample; the synths' saws, env */
    float cpk;                                          /* the carrier's recent peak band (~1.5 s down): the floor */
    float cpre;                                         /* the carrier's last sample (its pre-emphasis) */
    uint8_t mode_was;
} voc;
/* (KARMA 3.2, Ariel 2026-12-08: the words hard to understand, too quiet, buzzy / metallic, smeared) the tuning. Each
 * a macro, so tests/voc_render.c renders MANTRA's (VOC_TUNE=0) and this from the same code:
 *   VOC_QM, VOC_QC   both sets of bands Q 10 (was 4.5; 2026-12-09, the VSM 201's steep bands: narrower, the vowels
 *                    clearer) and at unity at the centre (VOC_NORM)
 *   VOC_UV           (the VSM 201's voiced / unvoiced switch) S T F SH: the carrier noise while they last
 *   VOC_ER           the words' envelope quicker (one pole ~88 Hz, was ~56: the consonants less smeared)
 *   VOC_ENV2         (tried: two poles at ~fc / 4; the words scored worse, so off)
 *   VOC_GMAX, VOC_FLOOR  a quiet carrier band boosted x 40 at most, from 8 % of the loudest (was x 500 from 3 %: hiss
 *                    and buzz brought up to the words' level)
 *   VOC_UP4          22 -> 44 kHz by a 4-point interpolator (the halves between: the old average left images up top)
 *   VOC_OUTG, VOC_SG the level (+6 dB) and the words' S T K (in proportion), a soft clip over it (VOC_SOFT)
 *   VOC_AGC          the words brought to a level: a quiet mic (to -18 dB) as loud as a full one */
#ifndef VOC_TUNE
#define VOC_TUNE 1
#endif
#ifndef VOC_AGC
#define VOC_AGC VOC_TUNE                                /* the words brought to a level: a quiet mic as loud (x 8 at most) */
#endif
#ifndef VOC_ER
#define VOC_ER (VOC_TUNE ? 0.025f : 0.016f)            /* the words' envelope a half-rate sample (one pole: ~88 Hz) */
#endif
#if VOC_TUNE
#ifndef VOC_QM
#define VOC_QM (VOC_NB > 12u ? 10.0f : 8.0f)
#endif
#ifndef VOC_QC
#define VOC_QC (VOC_NB > 12u ? 10.0f : 8.0f)
#endif
#ifndef VOC_NORM
#define VOC_NORM 1
#endif
#ifndef VOC_ENV2
#define VOC_ENV2 0
#endif
#ifndef VOC_GMAX
#define VOC_GMAX 40.0f
#endif
#ifndef VOC_FLOOR
#define VOC_FLOOR 0.08f
#endif
#ifndef VOC_UP4
#define VOC_UP4 1
#endif
#ifndef VOC_SOFT
#define VOC_SOFT 1
#endif
#ifndef VOC_OUTG
#define VOC_OUTG 1.15f                                  /* (normalised bands: x 4.5 under MANTRA's; then +6 dB) */
#endif
#ifndef VOC_SG
#define VOC_SG 1.0f
#endif
#ifndef VOC_LITE
#define VOC_LITE 1                                      /* (KARMA 3.2, the FM-1 at 75 % with it on: the cost a third
                                                         * down, with VOC_NB 12) the words' low bands (VOC_LO, to
                                                         * ~1.4 kHz) at a quarter rate (11 kHz). (Tried: the carrier's
                                                         * one stage, not two: the words a lot less clear) */
#endif
#ifndef VOC_LO
#define VOC_LO 9u                                       /* (16 bands: up to ~1 kHz; 12: ~2.4 kHz) */
#endif
#else
#define VOC_LITE 0
#define VOC_LO 0u
#define VOC_QM 4.5f
#define VOC_QC 4.5f
#define VOC_NORM 0
#define VOC_ENV2 0
#define VOC_GMAX 500.0f
#define VOC_FLOOR 0.03f
#define VOC_UP4 0
#define VOC_SOFT 0
#define VOC_OUTG 0.13f
#define VOC_SG 0.6f
#endif
static float VOC_G[VOC_NB], VOC_K, VOC_KM;              /* the bands' tan(pi fc / fs); 1 / Q: the carrier's, the words' */
#ifndef VOC_QLO
#define VOC_QLO (VOC_TUNE ? 25.0f : 0.0f)              /* (the carrier's Q fc / 25 under VOC_QC, 4.5 at least: 110 Hz Q
                                                         * 4.5, 250 Hz up Q 10; a CHORD let go rings out as fast as Q 6
                                                         * did, the words as clear) */
#endif
static float VOC_KC[VOC_NB];
#ifndef VOC_CLO
#define VOC_CLO (VOC_LITE ? VOC_LO : 0u)                /* (KARMA 3.2) the carrier's bands under it a quarter rate too */
#endif
static float VOC_KGQ[VOC_CLO + 1u], VOC_DENQ[VOC_CLO + 1u];   /* (VOC_CLO) theirs at the quarter rate (their tan:
                                                         * VOC_GW, the words' quarter-rate bands') */
_Static_assert(VOC_CLO <= VOC_LO, "the carrier's quarter-rate bands: VOC_GW's");
static float voc_yq;                                    /* (VOC_CLO) their sum's last quarter-rate sample */                            /* (KARMA 3.2) the carrier's 1 / Q, a band's */
static float VOC_KG[VOC_NB], VOC_DEN[VOC_NB];           /* (KARMA) K + g, 1 / (1 + g (g + K)): no divide a sample (the
                                                         * FM-1's divides are slow: 256 a block were) */
#if !VOC_LITE
static float VOC_KGM[VOC_NB], VOC_DENM[VOC_NB], VOC_EA[VOC_NB];   /* the words' (VOC_QM); their envelopes' rate */
static float voc_e1[VOC_NB];                            /* (VOC_LITE: none; 320 B of RAM for CPU1's vocoder, voc_mod_p) */
#endif
static float voc_up[3];
static float VOC_GW[VOC_NB], VOC_KGW[VOC_NB], VOC_DENW[VOC_NB], VOC_EW[VOC_NB];   /* the words' bands (VOC_LITE: the
                                                         * low ones at 11 kHz), their envelopes' rate an update */
static uint32_t voc_t0;                                 /* (3.2, fx.c PF_V*) the vocoder's parts timed */
static uint8_t voc_p0;                                  /* (3.2) voc_run on CPU0 this block: its parts timed (on CPU1:
                                                         * not, CPU0's profile its own) */
#define VOC_PT(k) do { if (voc_p0) { uint32_t pt_ = PROF_NOW(), d_ = pt_ - voc_t0; prof_ticks[k] += d_; prof_blk[k] = d_; \
                       if (d_ > prof_max[k]) prof_max[k] = d_; voc_t0 = pt_; } } while (0)
#ifndef VOC_UV
#define VOC_UV VOC_TUNE                                  /* (VSM 201) S T F SH: the carrier swapped for noise */
#endif
#ifndef VOC_UVT
#define VOC_UVT 1.0f
#endif
#ifndef VOC_UVS
#define VOC_UVS 1.0f
#endif
#ifndef VOC_UVN
#define VOC_UVN 1.0f
#endif
static uint8_t voc_ua, voc_ub, voc_uc;                  /* (VOC_UV) the vowels' bands (200 Hz .. 2 kHz: ua .. ub - 1), the
                                                         * S's (4 kHz up: uc ..) */
static float voc_uw;                                    /* (VOC_UV) their counts' ratio: a band's mean against a band's */
static float voc_uv, voc_crms;                          /* (VOC_UV) unvoiced 0..1; the carrier's mean level */
static uint32_t voc_ns = 22222u;
#ifdef VOC_DBG
static uint32_t voc_uvh[11];
#endif
static float voc_wlev, voc_agc = 1.0f;                  /* (VOC_AGC) the words' peak lately (~1.5 s down), its gain */
#ifndef VOC_AGC_DOWN
#define VOC_AGC_DOWN 0                                  /* (a loud voice not turned down) */
#endif                 /* the envelopes' first pole (VOC_ENV2); the upsampler's last 3 */

static __attribute__((noinline, cold)) void voc_init(void)
{
    uint32_t j;
    for (j = 0; j < VOC_NB; j++) {                      /* 110 Hz .. 7.6 kHz, log spaced (16: ~0.41 octave apart) */
        float fc = 110.0f * fm_exp2f((float)j * (6.1f / (float)(VOC_NB - 1u)));
        VOC_G[j] = fm_tanf(3.14159265f * fc / VOC_SR);
    }
    VOC_K = 1.0f / VOC_QC, VOC_KM = 1.0f / VOC_QM;
    for (j = 0; j < VOC_NB; j++) {
        float fc = 110.0f * fm_exp2f((float)j * (6.1f / (float)(VOC_NB - 1u))), ec = fc * 0.25f;
        float qc = VOC_QLO > 0.0f && fc / VOC_QLO < VOC_QC ? fc / VOC_QLO : VOC_QC;
        qc = qc < 4.5f ? 4.5f : qc;
        VOC_KC[j] = VOC_LITE ? 1.0f / qc : VOC_K;
        voc_ua = (uint8_t)(fc < 200.0f ? j + 1u : voc_ua), voc_ub = (uint8_t)(fc < 2000.0f ? j + 1u : voc_ub);
        voc_uc = (uint8_t)(fc < 4000.0f ? j + 1u : voc_uc);
        VOC_KG[j] = VOC_KC[j] + VOC_G[j], VOC_DEN[j] = 1.0f / (1.0f + VOC_G[j] * (VOC_G[j] + VOC_KC[j]));
        if (j < VOC_CLO) {
            float gq = fm_tanf(3.14159265f * fc / (VOC_SR * 0.5f));
            VOC_KGQ[j] = VOC_KC[j] + gq, VOC_DENQ[j] = 1.0f / (1.0f + gq * (gq + VOC_KC[j]));
        }
        ec = ec < 27.0f ? 27.0f : ec > 60.0f ? 60.0f : ec;
        ec = VOC_ENV2 ? 6.2832f * ec / VOC_SR : VOC_ER;   /* (the envelopes' rate; one-pole: 1 - e^-w ~ w) */
#if !VOC_LITE
        VOC_KGM[j] = VOC_KM + VOC_G[j], VOC_DENM[j] = 1.0f / (1.0f + VOC_G[j] * (VOC_G[j] + VOC_KM));
        VOC_EA[j] = ec;
#endif
        {
            int q = VOC_LITE && j < VOC_LO;             /* (a quarter rate: half the half rate) */
            float gw = q ? fm_tanf(3.14159265f * fc / (VOC_SR * 0.5f)) : VOC_G[j];
            VOC_GW[j] = gw, VOC_KGW[j] = VOC_KM + gw, VOC_DENW[j] = 1.0f / (1.0f + gw * (gw + VOC_KM));
            VOC_EW[j] = q ? 2.0f * ec : ec;
        }
    }
    voc_uw = (float)(voc_ub - voc_ua) / (float)(VOC_NB - voc_uc);
}
static int8_t voc_k = -1;                               /* this block: the voice's track (the first playing SAMPLE), -1 none */
static uint8_t voc_m;                                   /* this block: the carrier (voc_block_start: both cores read it) */
static int voc_smp_trk(void)
{
    uint32_t k;
    for (k = 0; k < NPART; k++)
        if (trk[k].engine == ENGI_SMP)
            return (int)k;
    return -1;
}
static uint32_t voc_mode(void) { return voc_k >= 0 ? voc_m : VOC_OFF; }
static int32_t voc_dry_q12(void)                        /* DRY 0..127 -> 0..4096, a square curve */
{
    int32_t d = clamp(song.g[G_VDRY], 0, 127);
    return d * d * 4096 / (127 * 127);
}
/* (mix_part_run, either core) a track's voices this block, before its LEVEL: SMP's are the words. Their level under
 * the vocoder: DRY */
static void voc_tap(const track_t *t, const int32_t *b, uint32_t n)
{
    uint32_t m = voc_mode(), i, k = (uint32_t)(t - trk);
    if (!m || (int)k != voc_k)
        return;
    for (i = 0; i < n && i < CTL; i++)
        voc_mod[i] = b[i];
}
static int32_t voc_lvl(const track_t *t, int32_t lvl)
{
    uint32_t m = voc_mode(), k = (uint32_t)(t - trk);
    if (m && (int)k == voc_k)
        return lvl * voc_dry_q12() >> 12;
    return lvl;
}
static void voc_block_start(void)                       /* (mix_block, before the cores render) */
{
    uint32_t i, m;
    voc_k = (int8_t)voc_smp_trk();
    voc_m = (uint8_t)clamp(song.g[G_VCAR], VOC_OFF, VOC_ROBOT);
    m = voc_mode();
    for (i = 0; i < CTL; i++)
        voc_mod[i] = 0;
    voc_mic_dry = m ? 32767 * voc_dry_q12() >> 12 : 32767;
}
static void voc_block_end(void)                         /* (3.2, mix_block, CPU0 after the vocoder) the words and the CHORD
                                                         * key held for CPU1's vocoder next block */
{
    uint32_t i;
    for (i = 0; i < CTL; i++)
        voc_mod_p[i] = voc_mod[i];
    voc_ch.note = smp_chord.note, voc_ch.vel = smp_chord.vel, voc_ch.gate = smp_chord.gate, voc_ch.seen = smp_chord.seen;
    smp_chord.seen = 0;
}
#define VOC_LIVE 400                                    /* its peak: about -38 dBFS */
#define VOC_LIVE_N 1378u                                /* blocks: 1 s (the pauses between words) */
/* (audio.c, after spk_mix) noinline: its loop, inlined in the audio IRQ, counted against the IRQ's budget */
static __attribute__((noinline)) void voc_mic_take(const int16_t *l, const int16_t *r, uint32_t n)
{
    uint32_t i;
    int32_t pk = 0;
    for (i = 0; i < n && i < CTL; i++) {
        int32_t x = ((int32_t)l[i] + r[i]) >> 1;
        voc_mic[i] = (int16_t)x;
        x = x < 0 ? -x : x;
        pk = x > pk ? x : pk;
    }
    if (pk > VOC_LIVE)                                  /* (3.2) a live voice: CHORD's words (eng_smp.c smp_live) */
        smp_live = VOC_LIVE_N;
    else if (smp_live)
        smp_live--;
}
/* DRONE: root C2 .. B2 (THE ENGINE's KEY), its octave, the fifth above, the minor tenth; CHORD: the key played an
 * octave down, its minor third, fifth, seventh, and the root an octave under. Two saws a note, apart by ~8 cents */
static uint32_t voc_notes(uint32_t m, float *inc, float *rinc)   /* each note's phase step a half-rate sample and
                                                         * its inverse (no divide: a cache, a note's exp2 when it moves) */
{
    static const int8_t DR[4] = {0, 12, 19, 27}, CH[5] = {-24, -12, -9, -5, -2};
    static int16_t was[5] = {-1, -1, -1, -1, -1};
    static float in_[5], ri_[5];
    uint32_t k, nn = m == VOC_DRONE ? 4u : 5u;
    int32_t base = m == VOC_DRONE ? 36 + clamp(song.g[G_GKROOT], 0, 11) : (int32_t)voc_cn;   /* (HARMONY's KEY) */
    for (k = 0; k < nn; k++) {
        int32_t note = base + (m == VOC_DRONE ? DR[k] : CH[k]);
        if (note != was[k]) {
            float x = (float)(note - 69) * (1.0f / 12.0f);
            in_[k] = (440.0f / VOC_SR) * fm_exp2f(x), ri_[k] = (VOC_SR / 440.0f) * fm_exp2f(-x), was[k] = (int16_t)note;
        }
        inc[k] = in_[k], rinc[k] = ri_[k];
    }
    return nn;
}
#ifndef KARMA_VOC_RAM
#define KARMA_VOC_RAM 1
#endif
#if defined(FM1_TICKS_PER_US) && KARMA_VOC_RAM && VOC_LITE
#define VOC_HOT __attribute__((section(".ram_text.voc"), noinline, aligned(32)))   /* (3.2, Ariel 2026-12-09: with the vocoder on CPU1
                                                         * the SAMPLE track there cost 2 .. 3 x: the vocoder's 6 KB through
                                                         * CPU1's cache pushed the tracks' code out) the bands in RAM, as
                                                         * TIMER5's FM1_HOT: not through the cache */
#else
#define VOC_HOT __attribute__((noinline))
#endif
#if VOC_LITE
static VOC_HOT void voc_bands(const int32_t *wm, const float *car_in, float *y2, const float *g0, const float *dg, uint32_t nh)
{
    uint32_t i, j;
    {   /* (KARMA 3.2) a band at a time through the block, its state and coefficients in registers (not a sample at a
         * time through the bands: each band's state loaded and stored every sample, the FM-1's 100 us a block) */
        float wb[CTL / 2u], cb[CTL / 2u];
        for (i = 0; i < nh; i++) {
            float w = (float)(wm[2u * i] + wm[2u * i + 1u]) * (0.5f / 65536.0f) +
                      (float)(voc_mic[2u * i] + voc_mic[2u * i + 1u]) * (1.0f / 32768.0f), aw = w < 0.0f ? -w : w;
            voc_wlev = aw > voc_wlev ? aw : voc_wlev;
            wb[i] = w, cb[i] = car_in[i] - 0.7f * voc.cpre;   /* (the carrier pre-emphasised, +6 dB an octave: its
                                                         * lows not through the high bands' skirts) */
            voc.cpre = car_in[i], y2[i] = 0.0f;
        }
        for (j = 0; j < VOC_NB; j++) {                  /* the words: the low bands a quarter rate (pairs averaged) */
            float gj = VOC_GW[j], kgw = VOC_KGW[j], dw = VOC_DENW[j], ew = VOC_EW[j];
            float z1 = voc.mz1[j], z2 = voc.mz2[j], em = voc.em[j];
            uint32_t st = j < VOC_LO ? 2u : 1u;
            for (i = st - 1u; i < nh; i += st) {
                float x = st == 2u ? 0.5f * (wb[i] + wb[i - 1u]) : wb[i];
                float hp = (x - kgw * z1 - z2) * dw, bp = gj * hp + z1;
                z1 = gj * hp + bp, z2 = gj * bp + (z2 + gj * bp);
                em += ((bp < 0.0f ? -bp : bp) * VOC_KM - em) * ew;
            }
            voc.mz1[j] = z1, voc.mz2[j] = z2, voc.em[j] = em;
        }
        {                                               /* (KARMA 3.2) the carrier's low bands (VOC_CLO) a quarter rate:
                                                         * pairs averaged, their sum back to the half rate (between: the
                                                         * average); half their cost */
            float cq[CTL / 4u], yq[CTL / 4u];
            uint32_t nq = nh / 2u;
            for (i = 0; i < nq; i++)
                cq[i] = 0.5f * (cb[2u * i] + cb[2u * i + 1u]), yq[i] = 0.0f;
            for (j = 0; j < VOC_CLO; j++) {
                float gj = VOC_GW[j], kg = VOC_KGQ[j], den = VOC_DENQ[j], kc = VOC_KC[j], g = g0[j], dgj = 2.0f * dg[j];
                float z1 = voc.cz1[j], z2 = voc.cz2[j], z3 = voc.cz3[j], z4 = voc.cz4[j], ec = voc.ec[j];
                for (i = 0; i < nq; i++) {
                    float hp = (cq[i] - kg * z1 - z2) * den, bp = gj * hp + z1;
                    z1 = gj * hp + bp, z2 = gj * bp + (z2 + gj * bp);
                    bp *= kc;
                    hp = (bp - kg * z3 - z4) * den, bp = gj * hp + z3;
                    z3 = gj * hp + bp, z4 = gj * bp + (z4 + gj * bp);
                    bp *= kc;
                    ec += ((bp < 0.0f ? -bp : bp) - ec) * 0.04f;
                    g += dgj;
                    yq[i] += bp * g;
                }
                voc.cz1[j] = z1, voc.cz2[j] = z2, voc.cz3[j] = z3, voc.cz4[j] = z4, voc.ec[j] = ec;
            }
            if (VOC_CLO)
                for (i = 0; i < nq; i++) {
                    y2[2u * i] = 0.5f * (voc_yq + yq[i]), y2[2u * i + 1u] = yq[i];
                    voc_yq = yq[i];
                }
        }
        for (j = VOC_CLO; j < VOC_NB; j++) {            /* the carrier: two stages, unity at the centre, its gain */
            float gj = VOC_G[j], kg = VOC_KG[j], den = VOC_DEN[j], kc = VOC_KC[j], g = g0[j], dgj = dg[j];
            float z1 = voc.cz1[j], z2 = voc.cz2[j], z3 = voc.cz3[j], z4 = voc.cz4[j], ec = voc.ec[j];
            for (i = 0; i < nh; i++) {
                float hp = (cb[i] - kg * z1 - z2) * den, bp = gj * hp + z1;
                z1 = gj * hp + bp, z2 = gj * bp + (z2 + gj * bp);
                bp *= kc;
                hp = (bp - kg * z3 - z4) * den, bp = gj * hp + z3;
                z3 = gj * hp + bp, z4 = gj * bp + (z4 + gj * bp);
                bp *= kc;
                ec += ((bp < 0.0f ? -bp : bp) - ec) * 0.02f;
                y2[i] += bp * g;
                g += dgj;
            }
            voc.cz1[j] = z1, voc.cz2[j] = z2, voc.cz3[j] = z3, voc.cz4[j] = z4, voc.ec[j] = ec;
        }
    }
}
#endif
/* (3.2, 2026-12-11) the vocoder's block in two: voc_run (flash: its first set-up, OFF, the notes' pitches, the SAMPLE
 * track's level) and voc_hot (RAM, with voc_bands: the whole block's work, not through CPU1's cache, which the tracks
 * sharing CPU1 need). voc_hot calls nothing in flash: no fm_exp2f, no memset, no const tables */
typedef struct {
    uint32_t m, nn;                                     /* the carrier; its notes (DRONE / CHORD) */
    float inc[5], rinc[5], rdt, rrd;                    /* their phase steps and inverses; ROBOT's */
    float sh, mix;                                      /* SHIFT; MIX 0..1 */
    int32_t lvl, gl, gr, c, d, r;                       /* the SAMPLE track's level, pan and sends */
} voc_arg_t;
static VOC_HOT void voc_hot(int32_t *mix_l, int32_t *mix_r, int32_t *sc, int32_t *sd, int32_t *sr, int32_t *stem,
                            uint32_t n, const voc_arg_t *A);
static void (*volatile voc_hot_fn)(int32_t *, int32_t *, int32_t *, int32_t *, int32_t *, int32_t *, uint32_t,
                                   const voc_arg_t *) = voc_hot;   /* (XIP to RAM: through a pointer) */
static __attribute__((noinline, cold)) void voc_off(void)   /* off: its states cleared (no old tail when it comes back) */
{
    if (voc.mode_was) {
        memset(&voc, 0, sizeof voc);
        memset(voc_up, 0, sizeof voc_up);
#if !VOC_LITE
        memset(voc_e1, 0, sizeof voc_e1);
#endif
        voc_wlev = 0.0f, voc_agc = 1.0f, voc_uv = voc_crms = voc_yq = 0.0f;
    }
    if (!voc_pipe)
        smp_chord.seen = 0;
}
/* the vocoder's block: out to the mix, SMP's sends and its stem (stem: 0 unless USB STEMS) */
__attribute__((aligned(32))) static void voc_run(int32_t *mix_l, int32_t *mix_r, int32_t *sc, int32_t *sd, int32_t *sr, int32_t *stem, uint32_t n)
{
    const track_t *t = &trk[voc_k >= 0 ? voc_k : 0];
    voc_arg_t A;
    int32_t att, pan;
    if (!VOC_G[0])
        voc_init();
    A.m = voc_mode(), A.nn = 0, A.rdt = A.rrd = 0.0f;
    if (!A.m || n > CTL) {
        voc_off();
        return;
    }
    if (A.m >= VOC_DRONE) {
        voc_cn = voc_pipe ? voc_ch.note : smp_chord.note;
        A.nn = (A.m == VOC_ROBOT || (A.m == VOC_CHORD && !voc_cn)) ? 0u : voc_notes(A.m, A.inc, A.rinc);
        if (A.m == VOC_ROBOT) {                         /* ROBOT: the KEY's root, F2 .. E3 */
            int32_t rt = clamp(song.g[G_GKROOT], 0, 11);
            float x = (float)(36 + rt + (rt < 5 ? 12 : 0) - 69) * (1.0f / 12.0f);
            A.rdt = (440.0f / VOC_SR) * fm_exp2f(x), A.rrd = (VOC_SR / 440.0f) * fm_exp2f(-x);
        }
    }
    att = 32767 - t->att;                               /* the SAMPLE track's LEVEL, MUTE, PAN and sends */
    A.lvl = t->p[P_LEVEL] ? LEVEL_Q12[clamp(t->p[P_LEVEL] + t->p[P_ED_FX], 1, 127)] : 0;
    A.lvl = A.lvl * (att >> 3) >> 12;
    pan = t->p[P_PAN], A.gl = 4096 - (pan > 0 ? pan * 64 : 0), A.gr = 4096 + (pan < 0 ? pan * 64 : 0);
    A.c = t->p[P_CHOR] * 258, A.d = t->p[P_DLY] * 258, A.r = t->p[P_REV] * 258;
    A.sh = (float)clamp(song.g[G_VSHIFT], -4, 4), A.mix = (float)clamp(song.g[G_VMIX], 0, 127) * (1.0f / 127.0f);
    voc_hot_fn(mix_l, mix_r, sc, sd, sr, stem, n, &A);
}
/* (RAM code: fm_flush is not always inlined, and a call into flash from RAM does not link) */
static inline __attribute__((always_inline)) float voc_flush(float x)
{
    union { float f; uint32_t u; } b;
    b.f = x;
    return (b.u & 0x7FFFFFFFu) < 0x1E3CE508u ? 0.0f : x;   /* |x| < 1e-20 */
}
static VOC_HOT void voc_hot(int32_t *mix_l, int32_t *mix_r, int32_t *sc, int32_t *sd, int32_t *sr, int32_t *stem,
                            uint32_t n, const voc_arg_t *A)
{
    uint32_t m = A->m, i, j, nh = n / 2u, nn = A->nn;
    const int32_t *wm = voc_pipe ? voc_mod_p : voc_mod;   /* the words: this block's (CPU0) or the last (CPU1) */
    float y2[CTL / 2u], car_in[CTL / 2u], g0[VOC_NB], dg[VOC_NB], inv = nh ? 1.0f / (float)nh : 0.0f;
    float sh = A->sh, cg = 0.0f, mix = A->mix;
    int32_t lvl = A->lvl, gl = A->gl, gr = A->gr, c = A->c, d = A->d, r = A->r;
    voc.mode_was = (uint8_t)m;
    if (m >= VOC_DRONE) {                               /* the synth carriers, at the half rate */
        uint32_t chs = voc_pipe ? voc_ch.seen : smp_chord.seen, chg = voc_pipe ? voc_ch.gate : smp_chord.gate;
        uint32_t chv = voc_pipe ? voc_ch.vel : smp_chord.vel;
        int on = m != VOC_CHORD || (chs && chg);
        float tgt = m != VOC_CHORD ? 0.5f : on ? 0.25f + (float)chv * (0.25f / 127.0f) : 0.0f;
        const float *inc = A->inc, *rinc = A->rinc;
        float env[CTL / 2u];
        for (i = 0; i < nh; i++) {
            voc.cenv += (tgt - voc.cenv) * (tgt > voc.cenv ? 0.08f : 0.012f);   /* ~0.6 ms up, ~4 ms .. down (a block) */
            env[i] = voc.cenv * 0.25f, car_in[i] = 0.0f;
        }
        if (m == VOC_ROBOT) {                           /* (3.2, the VSM 201's buzz) ROBOT: one narrow pulse, 12 %
                                                         * (a saw less the same saw 12 % later, each band-limited) */
            float dt = A->rdt, rd = A->rrd, p = voc.ph[0];
            for (i = 0; i < nh; i++) {
                float q = p + 0.88f, y = 2.0f * p - 1.0f, t;
                q = q >= 1.0f ? q - 1.0f : q;
                if (p < dt)
                    t = p * rd, y -= t + t - t * t - 1.0f;
                else if (p > 1.0f - dt)
                    t = (p - 1.0f) * rd, y -= t * t + t + t + 1.0f;
                y -= 2.0f * q - 1.0f;
                if (q < dt)
                    t = q * rd, y += t + t - t * t - 1.0f;
                else if (q > 1.0f - dt)
                    t = (q - 1.0f) * rd, y += t * t + t + t + 1.0f;
                car_in[i] = y + y;
                p += dt;
                p = p >= 1.0f ? p - 1.0f : p;
            }
            voc.ph[0] = p;
        }
        for (j = 0; j < 2u * nn; j++) {                 /* (KARMA 3.2: a saw at a time, its phase in a register; the
                                                         * polyBLEP's divide a multiply: 40 -> ~15 us a block) */
            float d = (j & 1u) ? 0.9977f : 1.0023f, dt = inc[j >> 1] * d, rd = rinc[j >> 1] * ((j & 1u) ? 1.0023053f : 0.9977053f), p = voc.ph[j];
            for (i = 0; i < nh; i++) {
                float y = 2.0f * p - 1.0f, t;
                if (p < dt)
                    t = p * rd, y -= t + t - t * t - 1.0f;
                else if (p > 1.0f - dt)
                    t = (p - 1.0f) * rd, y -= t * t + t + t + 1.0f;
                p += dt;
                p = p >= 1.0f ? p - 1.0f : p;
                car_in[i] += y;
            }
            voc.ph[j] = p;
        }
        for (i = 0; i < nh; i++)
            car_in[i] *= env[i];
        if (!voc_pipe)
            smp_chord.seen = 0;
    }
#if VOC_UV
    {   /* (VSM 201) unvoiced: the words' top bands over their middle ones (S T F SH: hiss, no vowel) -> the carrier
         * becomes noise, at its own level (a silent carrier: none) */
        float hi = 0.0f, lo = 0.0f, u, ca = 0.0f, a, b;
        uint32_t s = voc_ns;
        for (j = voc_ua; j < voc_ub; j++)
            lo += voc.em[j];
        for (j = voc_uc; j < VOC_NB; j++)
            hi += voc.em[j];
        u = (hi * voc_uw / (lo + 0.0001f) - VOC_UVT) * VOC_UVS;   /* (the S bands' mean over the vowels') */
        u = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
        voc_uv += (u - voc_uv) * (u > voc_uv ? 0.5f : 0.2f);
#ifdef VOC_DBG
        voc_uvh[(int)(voc_uv * 10.0f)]++;
#endif
        for (i = 0; i < nh; i++)
            ca += car_in[i] < 0.0f ? -car_in[i] : car_in[i];
        voc_crms += (ca * inv - voc_crms) * 0.05f;
        b = voc_uv * VOC_UVN, a = 1.0f - (b > 1.0f ? 1.0f : b), b *= 2.0f * voc_crms * (1.0f / 2147483648.0f);
        for (i = 0; i < nh; i++) {
            s = s * 1664525u + 1013904223u;
            car_in[i] = car_in[i] * a + (float)(int32_t)s * b;
        }
        voc_ns = s;
    }
#endif
    VOC_PT(PF_VSYN);
    for (j = 0; j < VOC_NB; j++)
        g0[j] = voc.g[j];
    {                                                   /* the bands' gains: the last block's, glided to this block's.
                                                         * Each carrier band brought to the words' (flattened), down to
                                                         * 3 % of its loudest band lately: under that, as quiet as it is
                                                         * (a carrier fading out fades the voice) */
        float fl = VOC_FLOOR * voc.cpk + 0.00001f;
        float agc = VOC_AGC ? 0.92f / (voc_wlev > 0.115f ? voc_wlev : 0.115f) : 1.0f;   /* (a full voice: x 1) */
        float gt = (voc_wlev - 0.012f) * 55.6f;         /* (the gate: hiss alone, ~0.006, not brought up; a voice
                                                         * 30 dB down, ~0.05, is: x 1 below 0.012, all of it by 0.03) */
        agc = agc < 1.0f && !VOC_AGC_DOWN ? 1.0f : agc;
        voc_agc = gt >= 1.0f ? agc : gt <= 0.0f ? 1.0f : 1.0f + (agc - 1.0f) * gt;
        for (j = 0; j < VOC_NB; j++) {
            int32_t js = (int32_t)j - (int32_t)sh;      /* SHIFT: band j of the carrier follows band j - SHIFT */
            float em = js >= 0 && js < (int32_t)VOC_NB ? voc.em[js] : 0.0f;
            float gn = em * voc_agc / (voc.ec[j] > fl ? voc.ec[j] : fl);
            gn = gn > VOC_GMAX ? VOC_GMAX : gn;
            dg[j] = (gn - g0[j]) * inv;
        }
    }
#if VOC_LITE
    voc_bands(wm, car_in, y2, g0, dg, nh);
#else
    for (i = 0; i < nh; i++) {
        float w = (float)(wm[2u * i] + wm[2u * i + 1u]) * (0.5f / 65536.0f) +
                  (float)(voc_mic[2u * i] + voc_mic[2u * i + 1u]) * (1.0f / 32768.0f);
        float c0 = car_in[i] - 0.7f * voc.cpre, y = 0.0f, aw = w < 0.0f ? -w : w;
        voc_wlev = aw > voc_wlev ? aw : voc_wlev;   /* (the carrier pre-emphasised, +6 dB an octave: its lows
                                                         * not through the high bands' skirts) */
        voc.cpre = car_in[i];
        for (j = 0; j < VOC_NB; j++) {
            float gj = VOC_G[j], den = VOC_DEN[j], kg = VOC_KG[j], ea = VOC_EA[j];
            float hp = (w - VOC_KGM[j] * voc.mz1[j] - voc.mz2[j]) * VOC_DENM[j], bp = gj * hp + voc.mz1[j], ab;
            voc.mz1[j] = gj * hp + bp, voc.mz2[j] = gj * bp + (voc.mz2[j] + gj * bp);
            ab = (bp < 0.0f ? -bp : bp) * (VOC_NORM ? VOC_KM : 1.0f);
#if VOC_ENV2
            voc_e1[j] += (ab - voc_e1[j]) * ea;         /* (two poles: the ripple down 12 dB an octave) */
            voc.em[j] += (voc_e1[j] - voc.em[j]) * ea;
#else
            voc.em[j] += (ab - voc.em[j]) * ea;         /* (~3 ms: no block-rate ripple) */
#endif
            hp = (c0 - kg * voc.cz1[j] - voc.cz2[j]) * den, bp = gj * hp + voc.cz1[j];
            voc.cz1[j] = gj * hp + bp, voc.cz2[j] = gj * bp + (voc.cz2[j] + gj * bp);
            bp *= VOC_K;                                /* (unity at the centre into the second) */
            hp = (bp - kg * voc.cz3[j] - voc.cz4[j]) * den, bp = gj * hp + voc.cz3[j];
            voc.cz3[j] = gj * hp + bp, voc.cz4[j] = gj * bp + (voc.cz4[j] + gj * bp);
            if (VOC_NORM)
                bp *= VOC_K;                            /* (unity at the centre out of the second too) */
            voc.ec[j] += ((bp < 0.0f ? -bp : bp) - voc.ec[j]) * 0.02f;
            y += bp * (g0[j] + dg[j] * (float)i);
        }
        y2[i] = y;
    }
#endif
    VOC_PT(PF_VBAND);
    voc.cpk *= 0.9995f;                                 /* (~1.5 s: the floor stays while a carrier fades) */
    voc_wlev = voc_flush(voc_wlev * 0.9995f);
    float enow = 0.0f, sg;
    for (j = 0; j < VOC_NB; j++) {                      /* (the envelopes followed above, a sample at a time) */
        enow = voc.ec[j] > enow ? voc.ec[j] : enow;
        voc.cpk = voc.ec[j] > voc.cpk ? voc.ec[j] : voc.cpk;
        voc.g[j] = g0[j] + dg[j] * (float)nh;
        voc.mz1[j] = voc_flush(voc.mz1[j]), voc.mz2[j] = voc_flush(voc.mz2[j]);
        voc.cz1[j] = voc_flush(voc.cz1[j]), voc.cz2[j] = voc_flush(voc.cz2[j]);
        voc.cz3[j] = voc_flush(voc.cz3[j]), voc.cz4[j] = voc_flush(voc.cz4[j]);
        voc.em[j] = voc_flush(voc.em[j]), voc.ec[j] = voc_flush(voc.ec[j]);
#if !VOC_LITE
        voc_e1[j] = voc_flush(voc_e1[j]);
#endif
        voc.cpk = voc_flush(voc.cpk);
        cg += voc.g[j];
    }
    (void)cg;
    sg = enow / (0.15f * voc.cpk + 0.00001f);           /* the S's only while the carrier sounds (a silent carrier: none) */
    sg = enow < 0.0005f ? 0.0f : sg > 1.0f ? 1.0f : sg;
    for (i = 0; i < n; i++) {                           /* back to the full rate: between the half-rate samples */
        uint32_t h = i >> 1;
        float y, w, hi;
        int32_t x, xl, xr;
#if VOC_UP4
        if (!(i & 1u))                                  /* between the last two: 4 points (half a sample later) */
            y = (9.0f * (voc_up[1] + voc_up[2]) - (voc_up[0] + y2[h])) * (1.0f / 16.0f);
        else {
            y = voc_up[2];
            voc_up[0] = voc_up[1], voc_up[1] = voc_up[2], voc_up[2] = y2[h];
        }
#else
        y = (i & 1u) ? y2[h] : 0.5f * (voc.last + y2[h]);
        if (i & 1u)
            voc.last = y2[h];
#endif
        w = (float)wm[i] * (1.0f / 65536.0f) + (float)voc_mic[i] * (1.0f / 32768.0f);
        hi = w - voc.hx1;                               /* the words' highs, ~4.5 kHz up: two one-poles */
        voc.hp1 = 0.53f * (voc.hp1 + hi), voc.hx1 = w;
        hi = voc.hp1 - voc.hx2;
        voc.hp2 = 0.53f * (voc.hp2 + hi), voc.hx2 = voc.hp1;
        y = (y * VOC_OUTG + voc.hp2 * VOC_SG * sg * voc_agc) * mix;   /* (KARMA: MIX) */
#if VOC_SOFT
        {                                               /* a soft clip: linear-ish to ~1, 2 at most */
            float u = y * 0.5f;
            u = u > 1.5f ? 1.5f : u < -1.5f ? -1.5f : u;
            y = 2.0f * (u - (4.0f / 27.0f) * u * u * u);
        }
#else
        y = y > 1.9f ? 1.9f : y < -1.9f ? -1.9f : y;
#endif
        x = (int32_t)(y * 65536.0f);
        x = (int32_t)((int64_t)x * lvl >> 12);
        xl = x * (gl >> 4) >> 8, xr = x * (gr >> 4) >> 8;
        mix_l[i] += xl, mix_r[i] += xr;
        if (c) sc[i] += ((x * c) >> 15);
        if (d) sd[i] += ((x * d) >> 15);
        if (r) sr[i] += ((x * r) >> 15);
        if (stem)
            stem[i] += STEM_OF(xl + xr);
    }
    voc.hp1 = voc_flush(voc.hp1), voc.hp2 = voc_flush(voc.hp2), voc_yq = voc_flush(voc_yq);
}
