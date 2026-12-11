/* SPDX-License-Identifier: GPL-3.0-only */
/* MANTRA 0.9.16: the USB audio OUTPUT's ring (usb.c spk_put / spk_render_start / spk_mix), simulated: the host sends a
 * packet a ms at 44,100 Hz (44 / 45 frames, the 44.1 pattern), the FM-1 renders halves of 256 frames at its I2S rate
 * (44,117.6 Hz, and +-200 ppm round it) in blocks of 32. A sine goes in; after priming: no underrun, no overrun for
 * 60 s, the fill steady near SPK_TARGET, the sine out clean (its error against an ideal resampled sine small), and a
 * restart (alt 0, then 1) primes again.
 *   cc -O2 -w -DHALF_FRAMES=256 -o build/host/spk_test tests/spk_test.c -lm && build/host/spk_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#ifndef HALF_FRAMES
#error "-DHALF_FRAMES=n"
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#define FELUCCA_OTA 0
#define FELUCCA_CDC 0
#define FELUCCA_UAC 1
static void fm1_delay_ms(uint32_t ms) { (void)ms; }
#pragma GCC diagnostic ignored "-Wint-to-pointer-cast"
#include "../firmware/src/usb.c"

static int fails;
static void check(const char *what, int ok)
{
    printf("spk: %-78s %s\n", what, ok ? "ok" : "FAIL");
    fails += !ok;
}
static double run(double fs_dev, double secs, uint32_t *under, uint32_t *over, int32_t *fmin, int32_t *fmax, double *err_rms)
{
    double t_pkt = 0, t_half = 0, ph_in = 0, f0 = 441.0, e2 = 0;
    uint32_t pkt_n = 0, acc = 0, settled = 0, n_e = 0;
    int32_t out[2 * 32];
    uint32_t u0 = spk.underruns, o0 = spk.overruns;
    *fmin = 1 << 30, *fmax = -1;
    while (t_half < secs) {
        if (t_pkt <= t_half) {                          /* the host: a packet a ms, 44.1 frames on average */
            uint32_t f[SPK_MAXF], n, i;
            acc += 441u;
            n = acc / 10u, acc %= 10u;
            for (i = 0; i < n; i++) {
                int16_t v = (int16_t)lrint(16000.0 * sin(2 * M_PI * f0 * (double)(spk.w + i) / 44100.0));   /* (the ring's
                                                         * own frame count: what a flush dropped not counted) */
                f[i] = (uint16_t)v | (uint32_t)(uint16_t)v << 16;
                ph_in += 1;
            }
            spk_put(f, n);
            pkt_n++;
            t_pkt += 0.001;
            continue;
        }
        {                                               /* the FM-1: a half at its own rate */
            uint32_t b, i;
            int32_t fill = (int32_t)(spk.w - spk.r);
            spk_render_start();
            if (spk.go && t_half > 3.0) {
                if (fill < *fmin) *fmin = fill;
                if (fill > *fmax) *fmax = fill;
                settled = 1;
            }
            for (b = 0; b < HALF_FRAMES; b += 32u) {
                double pos = (double)spk.r + spk.frac / 65536.0;   /* (the input frame this block starts at) */
                uint32_t step = spk.step, go = spk.go;
                memset(out, 0, sizeof out);
                spk_mix(out, 32);
                if (go && settled)
                    for (i = 0; i < 32u; i++) {
                        double want = 16000.0 * sin(2 * M_PI * f0 * pos / 44100.0);
                        e2 += (out[2 * i] - want) * (out[2 * i] - want), n_e++;
                        pos += step / 65536.0;
                    }
            }
            t_half += HALF_FRAMES / fs_dev;
        }
    }
    *under = spk.underruns - u0, *over = spk.overruns - o0;
    *err_rms = n_e ? sqrt(e2 / n_e) : 1e9;
    return 0;
}
int main(void)
{
    uint32_t under, over;
    int32_t fmin, fmax;
    double err;
    char name[120];
    static const double FSD[3] = {44117.6, 44117.6 * 1.0002, 44117.6 * 0.9998};
    int k;
    for (k = 0; k < 3; k++) {
        memset(&spk, 0, sizeof spk), spk.step = SPK_STEP0;
        spk_stream(1);
        run(FSD[k], 60.0, &under, &over, &fmin, &fmax, &err);
        snprintf(name, sizeof name, "I2S at %.1f Hz, 60 s: no underrun, no overrun (%u, %u)", FSD[k], under, over);
        check(name, under == 0 && over == 0);
        snprintf(name, sizeof name, "  the fill at a render start steady: %d..%d (target %u)", fmin, fmax, SPK_TARGET);
        check(name, fmin > (int32_t)HALF_FRAMES && fmax < (int32_t)(SPK_TARGET + 120u));
        snprintf(name, sizeof name, "  the sine out clean: rms error %.1f of 16000 (linear interpolation)", err);
        check(name, err < 40.0);
    }
    {                                                   /* (0.9.19) the meter: the sine's peak; the stems: the input */
        uint32_t pk = spk_peak_take(), pk2;
        int32_t o[64];
        memset(o, 0, sizeof o);
        spk_mix(o, 32);
        pk2 = spk_peak_take();
        snprintf(name, sizeof name, "the meter's peak: the sine's (%u, %u of 16000), then taken (0 left)", pk, pk2);
        check(name, pk > 15800u && pk <= 16001u && pk2 > 0u && spk.peak == 0u);
        check("IN L R stems: the frames added to the output", spk_stem[0][5] == o[10] && spk_stem[1][5] == o[11]);
        {                                                   /* (0.9.20) the waveform strip: the sine's peaks, up and down */
            uint32_t v = spk_wave[(spk_wave_w - 2u) & (SPK_WN - 1u)];
            snprintf(name, sizeof name, "the waveform's columns: the sine's max and min (%u, %u of 125), %u columns",
                     v >> 8, v & 255u, spk_wave_w);
            check(name, spk_wave_w > 100u && (v >> 8) >= 122u && (v >> 8) <= 125u && (v & 255u) >= 122u && (v & 255u) <= 125u);
        }
    }
    spk_stream(0);
    spk_render_start();
    check("alt 0: the render reads nothing", !spk.go && spk.w == spk.r);
    spk_stream(1);
    run(44117.6, 2.0, &under, &over, &fmin, &fmax, &err);
    check("alt 1 again: primed, playing, no glitch", spk.go && under == 0 && over == 0);
    printf("spk: %s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
