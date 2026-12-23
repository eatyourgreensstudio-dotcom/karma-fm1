/* SPDX-License-Identifier: GPL-3.0-only */
/* SLOOP 2.4: the full-screen visualiser. On HOME (the TRACKS screen), HOME tapped opens it; HOME again or
 * any page closes it; a layer held shows its screen as ever, then the visualiser comes back. The keys, PLAY and
 * REC work as always. (KARMA 3.3, 2026-12-23, Ariel: TAPE only, the reel-to-reel with its VU meters, also HOME's
 * screen saver (ui_draw.c vis_saver); SLOOP's other ten styles are gone, with their buffers)
 * It reads the scope buffers the audio leaves for the UI (audio.c, the mix at 22 kHz, left and right, as if MASTER
 * were all the way up: the picture does not follow the volume knob, even at 0). Everything is drawn in the main
 * loop, every other frame, in two bands of 120 rows (the canvas holds 124): no cost to the audio. */
#define VIS_N 1u
static const char *const VIS_NAME[VIS_N] = {"TAPE"};
/* vis_on, vis_shown_last, vis_name_t, vis_saver: ui_draw.c; vis_style: panel.c (kept with the settings, always 0 now) */
#define VIS_FFT 512u                                /* (the frames the VU meters read) */
static int16_t vis_l[VIS_FFT], vis_r[VIS_FFT];      /* this frame's scope snapshot */

static int vis_shown(void) { return (vis_on || vis_saver) && !ui.home && !ui.menu && cur_page()->scope == SC_TRK; }
static void vis_open(void)
{
    vis_on = 1;
    vis_name_t = 30;
    ui.force = 1;
}
static int32_t isin(uint32_t a) { return SINE[a & 1023u]; }          /* a: 1024 a turn; Q15 */
static int32_t icos(uint32_t a) { return SINE[(a + 256u) & 1023u]; }
static uint16_t mix565(uint16_t a, uint16_t b, int32_t k)              /* a -> b, k 0..256 */
{
    int32_t r = (a >> 11) + ((((b >> 11) - (a >> 11)) * k) >> 8);
    int32_t g = ((a >> 5) & 63) + (((((b >> 5) & 63) - ((a >> 5) & 63)) * k) >> 8);
    int32_t bl = (a & 31) + ((((b & 31) - (a & 31)) * k) >> 8);
    return (uint16_t)(r << 11 | g << 5 | bl);
}
/* ---- drawing helpers (canvas coordinates; cv_oy picks the band) ---- */
static void vis_ellipse(int32_t cx, int32_t cy, int32_t rx, int32_t ry, uint16_t c)
{
    int32_t y;
    if (rx < 1 || ry < 1)
        return;
    for (y = -ry; y <= ry; y++) {
        int32_t w = 0;
        while (w <= rx && (w * w) * (ry * ry) + (y * y) * (rx * rx) <= (rx * rx) * (ry * ry))
            w++;
        if (w)
            cv_rect(cx - w + 1, cy + y, 2 * w - 1, 1, c);
    }
}
static void vis_circle(int32_t cx, int32_t cy, int32_t r, uint16_t c)  /* an outline */
{
    int32_t x = r, y = 0, e = 1 - r;
    while (x >= y) {
        cv_pset(cx + x, cy + y, c), cv_pset(cx - x, cy + y, c), cv_pset(cx + x, cy - y, c), cv_pset(cx - x, cy - y, c);
        cv_pset(cx + y, cy + x, c), cv_pset(cx - y, cy + x, c), cv_pset(cx + y, cy - x, c), cv_pset(cx - y, cy - x, c);
        y++;
        if (e < 0)
            e += 2 * y + 1;
        else
            e += 2 * (y - --x) + 1;
    }
}
static void vis_thick(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c)   /* 2 px */
{
    cv_line(x0, y0, x1, y1, c);
    cv_line(x0, y0 + 1, x1, y1 + 1, c);
}
/* a polygon, points in 1/16 px (n <= 8), filled by scan lines (even-odd) inside the band */
static void vis_update(void)
{
    uint32_t i, w = scope_w;
    for (i = 0; i < VIS_FFT; i++) {                 /* the scope: the last 512 frames (left, right) */
        vis_l[i] = scope_buf[(w + i) & (SCOPE_N - 1u)];
        vis_r[i] = scope_bufr[(w + i) & (SCOPE_N - 1u)];
    }
}

/* TAPE (KARMA 3.0; 2026-10-27, Ariel: the deck on top of the home screen, big, instead of the dancer): the bar in
 * large digits, KARMA, the song's sections A..D (the one playing filled); the two reels turning while it plays, the
 * tape going from the left one to the right one over the selected track's loop, past the head (still when it
 * stops); under the deck two VU meters, the stereo out left and right (2026-10-27, Ariel): a needle on a VU scale
 * (-20 .. +3, red past 0; its marks where a VU meter has them, the needle following the level's amplitude, not
 * its dB), at 0 VU an RMS of 18000 (-5 dBFS: the mix runs hot, so loud parts touch the red), rising in a third of
 * a picture's way and falling slower; the level in dB under it; a lamp for the peaks (near full scale). Silence: the
 * needles rest at the left */
static const uint32_t KARMA_ROW[7] = {0x0E44F391u, 0x116D1449u, 0x11551445u, 0x1F54F7C3u, 0x11445445u, 0x11449449u,
                                      0x11451451u};             /* tools/gen_logo.py KARMA_CELLS, a bit a cell */
static const uint16_t KARMA_COL[5] = {RGB(40, 124, 255), RGB(30, 204, 112), RGB(228, 228, 236), RGB(255, 98, 26),
                                      RGB(141, 130, 236)};       /* (a letter each) */
#define VU_REF 18000                                            /* the RMS at 0 VU */
static int32_t vu_amp[2];                                       /* the needles: the RMS, with the meter's ballistics */
static uint8_t vu_lamp[2];                                      /* pictures the peak lamp stays lit */
static const uint16_t VU_DB[47] = {180, 202, 227, 254, 285, 320, 359, 403, 452, 507, 569, 639, 717, 804, 902, 1012, 1136, 1274, 1430, 1604, 1800, 2020, 2266, 2543, 2853, 3201, 3591, 4030, 4521, 5073, 5692, 6387, 7166, 8040, 9021, 10122, 11357, 12743, 14298, 16043, 18000, 20196, 22661, 25426, 28528, 32009, 35915};   /* VU_REF at -40 .. +6 dB */
static uint32_t vu_sqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v)
        b >>= 2;
    while (b) {
        if (v >= r + b)
            v -= r + b, r = (r >> 1) + b;
        else
            r >>= 1;
        b >>= 2;
    }
    return r;
}
/* one meter: frame, scale, marks, the needle (pos 0..1000 along the scale), its dB, the lamp */
static void vu_meter(int32_t x0, const char *ch, int32_t amp, int lamp)
{
    static const int16_t MARK[11] = {0, 165, 264, 352, 463, 529, 603, 686, 779, 883, 1000};   /* -20 -10 -7 -5 -3 -2 -1 0 1 2 3 */
    static const char *const LAB[11] = {"20", "", "7", "", "3", "", "", "0", "", "", "3"};
    int32_t cx = x0 + 56, py = 262, k, pos, d;
    uint32_t a;
    char b[8];
    op_box(x0, 176, 112, 62, OP_PUR);
    for (a = 654u; a < 882u; a += 6u) {                         /* the scale: 768 is straight up, 40 degrees a side */
        uint32_t a1 = a + 6u > 882u ? 882u : a + 6u;
        uint16_t c = a >= 654u + 686u * 228u / 1000u ? TE_RED : OP_PUR;
        cv_line(cx + ((icos(a) * 70) >> 15), py + ((isin(a) * 70) >> 15), cx + ((icos(a1) * 70) >> 15), py + ((isin(a1) * 70) >> 15), c);
        cv_line(cx + ((icos(a) * 69) >> 15), py + ((isin(a) * 69) >> 15), cx + ((icos(a1) * 69) >> 15), py + ((isin(a1) * 69) >> 15), c);
    }
    for (k = 0; k < 11; k++) {
        uint32_t m = 654u + (uint32_t)MARK[k] * 228u / 1000u;
        int32_t r1 = LAB[k][0] ? 77 : 74;
        uint16_t c = k > 7 ? TE_RED : k == 7 ? C_WHITE : OP_PUR;
        cv_line(cx + ((icos(m) * 70) >> 15), py + ((isin(m) * 70) >> 15), cx + ((icos(m) * r1) >> 15), py + ((isin(m) * r1) >> 15), c);
        if (LAB[k][0])
            cv_text(cx + ((icos(m) * 58) >> 15) - text_w(&FONT_S, LAB[k]) / 2, py + ((isin(m) * 58) >> 15) - 6, &FONT_S, LAB[k], c);
    }
    cv_text(x0 + 5, 222, &FONT_S, ch, TE_G3);
    cv_text(cx - text_w(&FONT_S, "VU") / 2, 212, &FONT_S, "VU", TE_G3);
    for (d = 46; d > 0 && amp < VU_DB[d]; d--)                  /* the level, to the dB */
        ;
    if (amp < VU_DB[0])
        str_cpy(b, "--", sizeof b);
    else
        fmt_int(b, d - 40);
    str_cpy(b + str_len(b), "dB", 3);
    cv_text(x0 + 107 - text_w(&FONT_S, b), 222, &FONT_S, b, amp >= VU_REF ? TE_RED : TE_G4);
    if (lamp)
        vis_ellipse(x0 + 102, 186, 3, 3, TE_RED);
    else
        vis_circle(x0 + 102, 186, 3, OP_PUR_D);
    pos = clamp((amp * 1000 / VU_REF - 100) * 1000 / 1313, -20, 1040);   /* (the amplitude's own scale; a little past the ends) */
    a = (uint32_t)(654 + pos * 228 / 1000) & 1023u;
    cv_line(cx + ((icos(a) * 28) >> 15), py + ((isin(a) * 28) >> 15), cx + ((icos(a) * 74) >> 15), py + ((isin(a) * 74) >> 15), C_WHITE);
    cv_line(cx + 1 + ((icos(a) * 28) >> 15), py + ((isin(a) * 28) >> 15), cx + 1 + ((icos(a) * 74) >> 15), py + ((isin(a) * 74) >> 15), C_WHITE);
}

#if KARMA_SMP
/* ---- (KARMA 3.2) SAMPLE's EDIT pages: the tape deck (HOME's reels, small) over a strip that shows the sound:
 * while REC records, the take being written, left to right across the memory (red); a take playing, the take with
 * its slices and the playhead; the USB input streaming, its waveform as it comes in (usb.c spk_wave); else the
 * take, or a flat line. Canvas rows 0..131 (OP_BODY_Y .. OP_KNOB_Y - 1); the names on top as every synth page */
#define SMPV_COLS 116u                                  /* 2 px columns across 232 px */
#define SMPV_Y0 76
#define SMPV_H 38
#define SMPV_RED RGB(232, 58, 48)
static uint8_t smpv_col[SMPV_COLS];                     /* the take's peak per column, 0..127 */
static uint32_t smpv_key, smpv_done;                    /* for which take (takes, len, scale), columns done */
static uint32_t smpv_ang;                               /* the reels' turn, 1024 a turn */
static uint32_t smpv_peak;                              /* the input's level, held a little */
static void smpv_cols(uint32_t scale)                   /* the take's columns over `scale` samples (the take, or the memory) */
{
    uint32_t len = smp.len, key = smp.takes * 2654435761u ^ scale * 40503u ^ (uint32_t)smp_gain * 69069u, c;
    if (key != smpv_key)
        smpv_key = key, smpv_done = 0;
    for (c = smpv_done; c < SMPV_COLS; c++) {
        uint32_t a = (uint32_t)((uint64_t)scale * c / SMPV_COLS), b = (uint32_t)((uint64_t)scale * (c + 1u) / SMPV_COLS), i, m = 0;
        if (b > len)
            break;                                      /* (not written yet: next frame) */
        for (i = a; i < b; i += 4u) {                   /* (every 4th sample: the peak is close enough) */
            int32_t x = smp_at(i);
            uint32_t ax = (uint32_t)(x < 0 ? -x : x);
            m = ax > m ? ax : m;
        }
        m = (m * (uint32_t)smp_gain) >> 12;             /* (3.2) as it plays: the take's level */
        smpv_col[c] = (uint8_t)(m > 32767u ? 127u : m >> 8);
    }
    smpv_done = c;
}
static void smpv_secs(char *b, uint32_t n)               /* samples -> "2.3 S" */
{
    uint32_t k, d = n * 10u / SMP_FS;
    fmt_int(b, (int32_t)(d / 10u));
    k = str_len(b);
    b[k] = '.', b[k + 1u] = (char)('0' + d % 10u), b[k + 2u] = ' ', b[k + 3u] = 'S', b[k + 4u] = 0;
}
static void smpv_bar(uint32_t c, uint32_t amp, uint16_t col)   /* one column, amp 0..127, both ways from the middle */
{
    int32_t h = (int32_t)(amp * (SMPV_H / 2 - 2) / 127u), cy = SMPV_Y0 + SMPV_H / 2;
    cv_rect(4 + (int32_t)c * 2, cy - h, 2, 2 * h + 1, col);
}
static void op_smp_scene(track_t *t)
{
    uint32_t i, c, len = smp.len, ns = smp_nslices(t), rec = smp.on, play = 0, pos = 0, slice = 0, sliced = 0, live = 0, pk = 0;
    int32_t prog, pack[2], s, sp;
    char b[20];
    for (i = 0; i < NVOICE; i++) {                      /* the voice playing the take (the last one found) */
        const voice_t *v = &t->v[i];
        if (v->active && v->s[3])
            play = 1, pos = v->ph[0], slice = (uint32_t)v->s[6], sliced = v->s[5] != 0;
    }
#if FELUCCA_UAC_SPK
    pk = spk_peak_take();
    live = spk.go;
#endif
    smpv_peak = pk > smpv_peak ? pk : smpv_peak - smpv_peak / 8u;
    op_names(t);
    /* the status, under the names */
    if (smp.arm) {                                      /* (3.2) REC armed: the next bar, or a sound */
        if ((ui.frame / 8u) & 1u)
            op_box(4, 16, 7, 7, SMPV_RED);              /* the lamp's outline blinks */
        cv_text(14, 15, &FONT_S, smp.arm == SMP_REC_BAR ? (song.playing ? "ARMED: THE NEXT BAR" : "ARMED: PRESS PLAY")
                                                        : "ARMED: WAITING FOR SOUND", SMPV_RED);
    } else if (rec) {
        if ((ui.frame / 8u) & 1u)
            cv_rect(4, 16, 7, 7, SMPV_RED);             /* the lamp blinks */
        smpv_secs(b, len);
        cv_text(cv_text(14, 15, &FONT_S, "REC ", SMPV_RED) + 4, 15, &FONT_S, b, SMPV_RED);
        if (smp.bar)
            cv_text(240 - 4 - text_w(&FONT_S, smp.out ? "TO THE BAR" : "BARS"), 15, &FONT_S, smp.out ? "TO THE BAR" : "BARS",
                    SMPV_RED);
    } else if (len >= 64u) {
        smpv_secs(b, len);
        cv_text(cv_text(4, 15, &FONT_S, "TAKE ", TE_G4) + 4, 15, &FONT_S, b, TE_G4);
        if (ns) {
            str_cpy(b, clamp(t->p[P_E4], 0, SMP_SL_AUTO) == SMP_SL_AUTO ? "AUTO " : "SLICES ", sizeof b);
            fmt_int(b + str_len(b), (int32_t)ns);
            cv_text(240 - 4 - text_w(&FONT_S, b), 15, &FONT_S, b, TE_COL[0]);
        }
    } else {
        cv_text(4, 15, &FONT_S, live ? "NO TAKE: REC RECORDS THE INPUT" : "NO TAKE: PLAY INTO THE FM-1 (USB)", TE_G3);
    }
    /* the reels: they turn while it records (fast) or plays; the tape goes from the left one to the right one */
    prog = rec ? (int32_t)(len * 1000u / SMP_N) : play && len ? (int32_t)((uint64_t)pos * 1000u / len) : len ? 1000 : 0;
    smpv_ang += rec ? 40u : play ? 22u : live ? 3u : 0u;
    pack[0] = 19 - prog * 10 / 1000, pack[1] = 9 + prog * 10 / 1000;
    for (s = 0; s < 2; s++) {
        int32_t cx = s ? 178 : 62, cy = 48;
        op_ell(cx, cy, 21, 21, OP_PUR);                 /* (as HOME's: the rim and the hub doubled) */
        op_ell(cx, cy, 20, 20, OP_PUR);
        op_ell(cx, cy, pack[s], pack[s], TE_COL[3]);
        op_ell(cx, cy, 5, 5, OP_PUR);
        op_ell(cx, cy, 4, 4, OP_PUR);
        for (sp = 0; sp < 3; sp++) {
            uint32_t an = (smpv_ang + (uint32_t)sp * 341u) & 1023u;
            vis_thick(cx + ((icos(an) * 6) >> 15), cy + ((isin(an) * 6) >> 15), cx + ((icos(an) * 18) >> 15),
                      cy + ((isin(an) * 18) >> 15), OP_PUR);
        }
    }
    cv_line(44, 58, 106, 65, TE_COL[3]);                /* the tape, past the head */
    cv_line(106, 65, 134, 65, TE_COL[3]);
    cv_line(134, 65, 196, 58, TE_COL[3]);
    cv_rect(106, 58, 28, 11, C_BLACK);
    op_box(106, 58, 28, 11, rec ? SMPV_RED : OP_PUR);  /* the head: the input's level in it, red while it records */
    c = smpv_peak > 32767u ? 24u : smpv_peak * 24u / 32767u;
    if (c)
        cv_rect(108, 61, (int32_t)c, 5, rec ? SMPV_RED : TE_COL[1]);
    /* the strip */
    op_box(2, SMPV_Y0 - 2, 236, SMPV_H + 4, OP_PUR_D);
    cv_rect(4, SMPV_Y0 + SMPV_H / 2, 232, 1, OP_PUR_D);
    if (cur_page()->id[0] == G_VCAR && cur_page()->scope == SC_GLOBAL) {   /* (3.2) EDIT > VOCODER: its bands, low
                                                         * to high: the words' (green), the carrier's (a line) */
        uint32_t j, on = voc_mode() != VOC_OFF;
        str_cpy(b, on ? N_VOC_CAR[voc_mode()] : "VOCODER OFF", sizeof b);
        cv_rect(130, 13, 110, 14, C_BLACK);
        cv_text(240 - 4 - text_w(&FONT_S, b), 15, &FONT_S, b, on ? TE_COL[1] : TE_G3);
        for (j = 0; j < VOC_NB && on; j++) {
            float e = voc.em[j] * 6.0f, f = voc.ec[j] * 6.0f;
            int32_t h = (int32_t)(fm_sqrtf(e > 1.0f ? 1.0f : e) * (float)(SMPV_H - 4)),
                    hc = (int32_t)(fm_sqrtf(f > 1.0f ? 1.0f : f) * (float)(SMPV_H - 4)), x = 6 + (int32_t)(j * (228u / VOC_NB));
            cv_rect(x, SMPV_Y0 + SMPV_H - 2 - h, (int32_t)(228u / VOC_NB) - 3, h, TE_COL[1]);
            cv_rect(x, SMPV_Y0 + SMPV_H - 2 - hc, (int32_t)(228u / VOC_NB) - 3, 1, TE_COL[0]);
        }
    } else if (rec) {                                   /* the take being written, over the memory */
        smpv_cols(SMP_N);
        for (c = 0; c < smpv_done; c++)
            smpv_bar(c, smpv_col[c], SMPV_RED);
        cv_rect(4 + (int32_t)(len * 232u / SMP_N), SMPV_Y0, 1, SMPV_H, C_WHITE);   /* where it writes */
    } else if (len >= 64u && (play || !live)) {         /* the take: its slices, the one playing, the playhead */
        smpv_cols(len);
        if (ns > 1u)
            for (i = 0; i < ns; i++) {
                uint32_t a, e, x0, x1;
                smp_slice(t, i, &a, &e);
                x0 = 4u + a * 232u / len, x1 = 4u + e * 232u / len;
                if (play && sliced && i == slice)
                    cv_rect((int32_t)x0, SMPV_Y0, (int32_t)(x1 > x0 ? x1 - x0 : 1u), SMPV_H, OP_PUR_D);
                if (i)
                    cv_rect((int32_t)x0, SMPV_Y0 - 2, 1, SMPV_H + 4, TE_COL[0]);
            }
        for (c = 0; c < smpv_done; c++)
            smpv_bar(c, smpv_col[c], TE_COL[2]);
        if (play)
            cv_rect(4 + (int32_t)((uint64_t)pos * 232u / len), SMPV_Y0 - 2, 2, SMPV_H + 4, TE_COL[3]);
    }
#if FELUCCA_UAC_SPK
    else if (live) {                                    /* the input as it comes in: the newest on the right */
        uint32_t w = spk_wave_w;
        for (c = 0; c < SMPV_COLS; c++) {
            uint16_t q = spk_wave[(w - SMPV_COLS + c) & (SPK_WN - 1u)];
            uint32_t hi = q >> 8, lo = q & 0xFFu;
            smpv_bar(c, (hi > lo ? hi : lo) / 2u, TE_COL[1]);
        }
    }
#endif
}
#endif

static void vis_reel(void)
{
    track_t *ts = TSEL;
    uint32_t s, x, y, i, playing = song.playing, slen = trk_len(ts), spos = ts->seq_idx % slen, ready = arrangement_ready();
    uint32_t bar = playing ? spos / 16u + 1u : 1u, a = playing ? (ui.frame * 12u) & 1023u : 0u;
    int32_t done = playing ? (int32_t)(spos * 1000u / slen) : 0, pack[2];
    uint16_t lit = playing ? C_WHITE : TE_G3;
    te_digit(8, 10, 20, 40, 4, bar / 10u, lit);                 /* the bar (a 1: a bar) */
    te_digit(34, 10, bar % 10u == 1u ? 8 : 20, 40, 4, bar % 10u, lit);
    cv_text(bar % 10u == 1u ? 48 : 60, 36, &FONT_S, "BAR", TE_G3);
    for (y = 0; y < 7u; y++)                                    /* KARMA */
        for (x = 0; x < 29u; x++)
            if ((KARMA_ROW[y] >> x) & 1u)
                cv_rect(83 + (int32_t)(x * 2u), 30 + (int32_t)(y * 2u), 2, 2, KARMA_COL[x / 6u]);
    for (i = 0; i < 4u; i++) {                                  /* the sections */
        char ch[2] = {(char)('A' + i), 0};
        int32_t sx = 144 + (int32_t)i * 24;
        int on = live_sec == (int8_t)i, used = (ready >> i) & 1u;
        if (on)
            cv_rect(sx, 10, 20, 40, C_WHITE);
        else
            op_box(sx, 10, 20, 40, used ? OP_PUR : OP_PUR_D), op_box(sx + 1, 11, 18, 38, used ? OP_PUR : OP_PUR_D);
        cv_text(sx + (20 - text_w(&FONT_L, ch)) / 2, 18, &FONT_L, ch, on ? C_BLACK : used ? OP_PUR : OP_PUR_D);
    }
    /* the reels: the tape from the left one to the right one over the loop */
    pack[0] = 36 - done * 22 / 1000, pack[1] = 14 + done * 22 / 1000;
    for (s = 0; s < 2u; s++) {
        int32_t cx = s ? 176 : 64, cy = 106, sp;
        op_ell(cx, cy, 46, 46, OP_PUR);
        op_ell(cx, cy, 45, 45, OP_PUR);
        op_ell(cx, cy, pack[s], pack[s], TE_COL[3]);            /* the tape on this reel */
        op_ell(cx, cy, pack[s] - 1, pack[s] - 1, TE_COL[3]);
        op_ell(cx, cy, 8, 8, OP_PUR);
        op_ell(cx, cy, 7, 7, OP_PUR);
        for (sp = 0; sp < 3; sp++) {                            /* three spokes */
            uint32_t an = (a + (uint32_t)sp * 341u) & 1023u;
            vis_thick(cx + ((icos(an) * 11) >> 15), cy + ((isin(an) * 11) >> 15),
                      cx + ((icos(an) * 41) >> 15), cy + ((isin(an) * 41) >> 15), OP_PUR);
        }
    }
    vis_thick(30, 140, 86, 162, TE_COL[3]);                     /* the tape, past the head */
    vis_thick(86, 162, 154, 162, TE_COL[3]);
    vis_thick(154, 162, 210, 140, TE_COL[3]);
    cv_rect(107, 154, 26, 16, C_BLACK);
    op_box(107, 154, 26, 16, lit);
    op_box(108, 155, 24, 14, lit);
    /* the VU meters (their needles moved once a picture, at the top band) */
    if (cv_oy == 0) {
        for (s = 0; s < 2u; s++) {
            const int16_t *w = s ? vis_r : vis_l;
            uint32_t q = 0, pk = 0, v;
            int32_t rms;
            for (i = 0; i < VIS_FFT; i++) {
                int32_t t = w[i] >> 4;
                q += (uint32_t)(t * t);
                v = (uint32_t)(w[i] < 0 ? -w[i] : w[i]);
                if (v > pk)
                    pk = v;
            }
            rms = (int32_t)vu_sqrt(q / VIS_FFT) * 16;
            vu_amp[s] += (rms - vu_amp[s]) * (rms > vu_amp[s] ? 3 : 1) / (rms > vu_amp[s] ? 10 : 6);
            vu_lamp[s] = pk >= 31000u ? 12u : vu_lamp[s] ? (uint8_t)(vu_lamp[s] - 1u) : 0u;
        }
    }
    vu_meter(4, "L", vu_amp[0], vu_lamp[0] != 0);
    vu_meter(124, "R", vu_amp[1], vu_lamp[1] != 0);
}

/* the visualiser, every other frame: the update, then both bands */
static void vis_draw(void)
{
    uint32_t pass;
    if (!vis_shown_last || ui.force) {
        vis_shown_last = 1;
        lcd_fill(0, 0, 240, 240, C_BLACK);
    } else if (ui.frame & 1u) {
        return;
    }
    vis_update();
    for (pass = 0; pass < 2u; pass++) {
        cv_begin(240, 120, C_BLACK);
        cv_oy = -(int32_t)(pass * 120u);
        vis_reel();
        if (!pass && ui.msg_t) {                    /* a message, over the top */
            cv_rect(0, 0, 240, 20, C_BLACK);
            cv_text(120 - text_w(&FONT_S, ui.msg) / 2, 2, &FONT_S, ui.msg, C_WHITE);
        }
        cv_oy = 0;
        cv_blit(0, pass * 120u);
    }
    if (vis_name_t)
        vis_name_t--;
}
/* ---- the boot animation (KARMA 3.0): the KARMA letters pop in a cell at a time in the tracks' colours, the four
 * tracks' bars sweep in, the version, then it fades into the UI; ~2 s at the UI's frame rate, a button or a key skips
 * it. boot_t: started at 0 by the boot (main.c, the browser simulator's web_boot); 0xFFFF: none (the host tests) */
static uint16_t boot_t = 0xFFFFu;
#define BOOT_END 124u                                   /* (~2.1 s; 2026-10-28: the logo screen gone; 2.5 s felt slow) */
static int boot_draw(void)
{
    const uint32_t *ROW = KARMA_ROW;
    const uint16_t *COL = KARMA_COL;
    uint32_t t = boot_t, pass, x, y;
    int32_t fade;
    if (t >= BOOT_END)
        return 0;
    if (fm1_in.buttons || fm1_in.notes || ++boot_t >= BOOT_END) {
        boot_t = 0xFFFFu;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.force = 1;
        return 0;
    }
    fade = t > BOOT_END - 20u ? (int32_t)(t - (BOOT_END - 20u)) * 256 / 20 : 0;   /* (the last 20 frames: to black) */
    for (pass = 0; pass < 2u; pass++) {
        cv_begin(240, 120, C_BLACK);
        cv_oy = -(int32_t)(pass * 120u);
        for (y = 0; y < 7u; y++)
            for (x = 0; x < 29u; x++) {
                uint32_t d = ((x * 7u + y * 13u) * 2654435761u >> 26) % 44u, s;   /* (each cell its own moment) */
                uint16_t c;
                if (!((ROW[y] >> x) & 1u) || t < d)
                    continue;
                s = t - d >= 3u ? 6u : (t - d + 1u) * 2u;
                c = t - d < 4u ? C_WHITE : COL[x / 6u];
                c = mix565(c, C_BLACK, fade);
                cv_rect(18 + (int32_t)(x * 7u) + (6 - (int32_t)s) / 2, 76 + (int32_t)(y * 7u) + (6 - (int32_t)s) / 2,
                        (int32_t)s, (int32_t)s, c);
            }
        for (x = 0; x < 4u; x++) {                              /* the tracks' bars */
            int32_t w = clamp(((int32_t)t - 50 - (int32_t)x * 4) * 5, 0, 44);
            if (w)
                cv_rect(26 + (int32_t)x * 48 + (44 - w) / 2, 150, w, 5, mix565(COL[x], C_BLACK, fade));
        }
        if (t >= 72u) {
            const char *v = FELUCCA_VERSION;
            if (v[0] == 'K' && v[5] == ' ')
                v += 6;
            cv_text(120 - text_w(&FONT_S, v) / 2, 172, &FONT_S, v, mix565(RGB(196, 196, 204), C_BLACK, fade));
        }
        cv_oy = 0;
        cv_blit(0, pass * 120u);
    }
    return 1;
}
