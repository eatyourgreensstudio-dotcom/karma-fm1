/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.2: the VOCODER (vocoder.c) rendered to listen to on a computer: a voice file (mono 16-bit WAV, 44.1 kHz) as
 * the mic, the DRONE (or a CHORD held) as the carrier, the SAMPLE track's sound out as a stereo WAV. Its level as the
 * FM-1's mix (>> 1: the mix's headroom), the peak and RMS printed. VOC_TUNE=0 renders MANTRA 0.9.25's tuning.
 *   cc -O2 -w [-DVOC_TUNE=0] -Ibuild/gen -Ifirmware/src -Itests -o build/host/voc_render tests/voc_render.c $PLX -lm
 *   build/host/voc_render in.wav out.wav [DRONE|CHORD|ROBOT] [the voice's gain in dB] */
#define main hostsim_main
#include "hostsim.c"
#undef main

static int16_t *wav_read(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t h[12], c[8];
    int16_t *d = 0;
    if (!f || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return 0;
    while (fread(c, 1, 8, f) == 8) {                    /* the chunks: to "data" */
        uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
        if (!memcmp(c, "data", 4)) {
            d = malloc(len);
            *n = (uint32_t)fread(d, 1, len, f) / 2u;
            break;
        }
        fseek(f, (long)(len + (len & 1u)), SEEK_CUR);
    }
    fclose(f);
    return d;
}
static void put32(FILE *f, uint32_t v) { fputc(v & 255, f), fputc(v >> 8 & 255, f), fputc(v >> 16 & 255, f), fputc(v >> 24, f); }
static void wav_write(const char *path, const int16_t *d, uint32_t frames)
{
    FILE *f = fopen(path, "wb");
    fwrite("RIFF", 1, 4, f), put32(f, 36u + frames * 4u), fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16), put32(f, 1u | 2u << 16), put32(f, 44100), put32(f, 44100u * 4u), put32(f, 4u | 16u << 16);
    fwrite("data", 1, 4, f), put32(f, frames * 4u), fwrite(d, 4, frames, f);
    fclose(f);
}
int main(int argc, char **argv)
{
    uint32_t n = 0, f, i, pad = 44100u / 2u, clip = 0;
    int16_t *in, *out;
    double pk = 0, ss = 0;
    float wl = 0;
    clock_t tk = 0;
    track_t *t = &trk[2];
    int chord = argc > 3 && !strcmp(argv[3], "CHORD"), robot = argc > 3 && !strcmp(argv[3], "ROBOT");
    double g = argc > 4 ? pow(10.0, atof(argv[4]) / 20.0) : 1.0;
    if (argc < 3 || !(in = wav_read(argv[1], &n))) {
        fprintf(stderr, "voc_render in.wav out.wav [DRONE|CHORD|ROBOT]\n");
        return 1;
    }
    host_tracks_init();
    t->engine = t->eng_req = ENGI_SMP;
    t->p[P_LEVEL] = 100, t->p[P_PAN] = 0, t->att = 0, t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
    song.g[G_VCAR] = chord ? VOC_CHORD : robot ? VOC_ROBOT : VOC_DRONE, song.g[G_VSHIFT] = 0, song.g[G_VDRY] = 0, song.g[G_VMIX] = 127;
    song.g[G_GKROOT] = 9;                               /* (A: the drone in A minor) */
    out = calloc((n + pad) * 2u, sizeof *out);
    for (f = 0; f + CTL <= n + pad; f += CTL) {
        static int32_t l[CTL], r[CTL], sc[CTL], sd[CTL], sr[CTL];
        memset(l, 0, sizeof l), memset(r, 0, sizeof r);
        voc_block_start();
        if (chord)                                      /* (a CHORD held on A3 all through) */
            smp_chord.note = 57, smp_chord.vel = 100, smp_chord.gate = 1, smp_chord.seen = 1;
        for (i = 0; i < CTL; i++)
            voc_mic[i] = f + i < n ? (int16_t)(in[f + i] * g) : 0;
        { clock_t c0 = clock(); voc_run(l, r, sc, sd, sr, 0, CTL); tk += clock() - c0; }
        wl = voc_wlev > wl ? voc_wlev : wl;
        for (i = 0; i < CTL; i++) {
            int32_t a = l[i] >> 1, b = r[i] >> 1;       /* (the mix's headroom) */
            double y = (double)a;
            pk = fabs(y) > pk ? fabs(y) : pk, ss += y * y;
            clip += a > 32767 || a < -32768;
            out[2u * (f + i)] = (int16_t)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
            out[2u * (f + i) + 1u] = (int16_t)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
        }
    }
    wav_write(argv[2], out, n + pad - (n + pad) % CTL);
    printf("voc_render: %s -> %s (%s): peak %.0f, rms %.0f (%.1f dBFS), %u clipped, words peak %.3f, %.2f us a block\n", argv[1], argv[2],
           chord ? "CHORD" : robot ? "ROBOT" : "DRONE", pk, sqrt(ss / (n + pad)), 20 * log10(sqrt(ss / (n + pad)) / 32768.0 + 1e-9), clip, wl, 1e6 * tk / CLOCKS_PER_SEC / ((n + pad) / CTL));
#ifdef VOC_DBG
    for (i = 0; i < 11; i++) printf(" uv%u=%u", i, voc_uvh[i]);
    printf("\n");
#endif
    return 0;
}
