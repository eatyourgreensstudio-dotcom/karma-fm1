/* SPDX-License-Identifier: GPL-3.0-only */
/* The saved songs over USB: the editor's SONG command (95) and the backup objects 40..42, with the real editor.c,
 * project.c, storage.c and UI on a simulated NOR flash (erase -> 0xFF, a program only clears bits):
 *   SAVE and LOAD of each slot bring back the four parts, the order and the loop, byte for byte
 *   an object read and written into another slot is the same song; the one on the FM-1 never moves
 *   a changed byte, a cut or a random payload: refused with the slot as it was, or a song LOAD takes
 *   a MIDI START in the middle of that check: the song starts, and the loop it puts aside comes back
 *   while it plays: rc 3 for all of them; a song too big: rc 5; a failed write: rc 4
 *   PLAY in SONG MODE plays the order once and stops, the loop back; in LOOP MODE it goes on */
#define FELUCCA_OTA 1                             /* usb.c: the SysEx frames for the editor */
#define FELUCCA_FLASH 1
#define FELUCCA_ARRANGER 1
#define FELUCCA_ICONS 1
#include <stdint.h>
static uint8_t nor[0x100000];
#define SMP_USER_XIP(k) (nor + SMP_USER_OFF((uint32_t)(k)))
#define main hostsim_main
#include "hostsim.c"
#undef main
static void lcd_sync(void) {}
static void lcd_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *p) { (void)x; (void)y; (void)w; (void)h; (void)p; }
static void lcd_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint16_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
#include "../firmware/src/gfx.c"
#define FM1_TICKS_PER_US 24u
#define FM1_NCOL 16u
#define SCOPE_N 512u
static const int8_t FM1_KEYMAP[5][16];
static uint32_t fm1_ticks(void) { return fm1_ms * 1000u * 24u; }
static int32_t fm1_enc_take(uint32_t e) { (void)e; return 0; }
static uint8_t fm1_led[16], fm1_led_dim[16], fm1_led_bg[16];
static volatile uint16_t fm1_led_bg_ns;
static void fm1_led_key(uint32_t id, int on) { (void)id; (void)on; }
static uint32_t fm1_input_edges(int x) { (void)x; return 0; }
static uint32_t fm1_input_note_edges(void) { return 0; }
static void fm1_wdt_feed(void) {}
static int32_t fm1_adc_read(int c) { (void)c; return -1; }
static struct { uint32_t magic, stage, page, home, ui_frames, halves, late, max_us, last_us, nested, timer_irqs; } felucca_dbg;
static int16_t scope_buf[SCOPE_N], scope_bufr[SCOPE_N];
static uint32_t scope_w;
#include "../firmware/src/panel.c"
#include "../firmware/src/ui.c"
#include "../firmware/src/ui_song.c"
#include "../firmware/src/ui_studio.c"
#include "../firmware/src/ui_op.c"
#include "../firmware/src/icons.c"
#include "../firmware/src/ui_draw.c"
#include "../firmware/src/ui_vis.c"
#include "../firmware/src/ui_layers.c"
#include "../firmware/src/ui_menu.c"
#include "../firmware/src/ui_input.c"

static uint8_t flash_ok;
static int fail_after = -1;                       /* a write that fails after N pages */
#define FL_STORE_OK(off, n) ((uint32_t)(off) + (uint32_t)(n) <= sizeof nor)
static int st_read(uint32_t off, void *dst, uint32_t n) { memcpy(dst, nor + off, n); return 0; }
static int st_erase(uint32_t off) { if (!fail_after) return -9; memset(nor + off, 0xFF, 4096); return 0; }
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    uint32_t i;
    if (!fail_after)
        return -9;
    if (fail_after > 0)
        fail_after--;
    for (i = 0; i < n; i++)
        nor[off + i] &= s[i];
    return 0;
}
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
#define FL_FAR(fn) (fn)
#define FL_JEDEC_OK(id) ((id) == 0x856014u)
static uint32_t fl_jedec_ram(void) { return 0x856014u; }
static void fl_plain_window_init(void) {}
static void fl_inval(uint32_t off, uint32_t len) { (void)off; (void)len; }
static int fl_erase4k_quiet(uint32_t off, uint32_t *took) { *took = 0; return st_erase(off); }
static int fl_write(uint32_t off, const void *src, uint32_t n) { return st_prog(off, src, n); }
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void) {}
#include "../firmware/src/lz.h"
static uint32_t start_at;                         /* a MIDI START as the n-th part is unpacked (0: none) */
static int unpack_irq(const uint8_t *s, uint32_t n, uint8_t *d, uint32_t cap)
{
    static int32_t o[CTL * 2];
    if (start_at && !--start_at) {                /* the audio interrupt, in the middle of the main loop */
        transport_req = 3;
        mix_block(o, CTL);
    }
    return lz_unpack(s, n, d, cap);
}
#define lz_unpack unpack_irq
#include "../firmware/src/storage.c"
#include "../firmware/src/upreset.c"
#include "../firmware/src/project.c"
static struct { uint32_t w[24]; } fm1_crash, fm1_core1_last;
static uint32_t t5_nested_ticks, t5_all_ticks, audio_lost;
static uint8_t wire[700];                         /* the device's last reply */
static uint32_t wire_n;
#define ota_wire_send test_wire_send
static void test_wire_send(const uint8_t *p, uint32_t n) { memcpy(wire, p, n); wire_n = n; }
#include "../firmware/src/editor.c"

static int fails;
static void check(int ok, const char *what) { printf("song usb: %-76s %s\n", what, ok ? "ok" : "FAIL"); fails += !ok; }
static uint32_t seed = 7;
static uint32_t rnd(uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; }

/* a main loop turn, about 16 ms: the audio (as its interrupt does), then the panel, the screen, the flash */
static void turn(uint32_t n)
{
    static int32_t o[CTL * 2];
    uint32_t q;
    while (n--) {
        for (q = 0; q < 22u; q++)
            mix_block(o, CTL);
        ui_input();
        ui_draw();
        autosave_tick();
        sections_flush();
        fm1_ms += 16;
    }
}
/* one request: its reply's bytes after the command (wire + 5), 0 without a reply */
static const uint8_t *ask(uint32_t cmd, const uint8_t *a, uint32_t na)
{
    static uint8_t f[600];
    f[0] = ED_HDR0, f[1] = ED_HDR1, f[2] = ED_HDR2, f[3] = (uint8_t)cmd;
    memcpy(f + 4, a, na);
    wire_n = 0;
    ed_handle(f, na + 4u);
    return wire_n && wire[4] == cmd ? wire + 5 : 0;
}
static uint32_t song_cmd(uint32_t op, uint32_t v)         /* its rc, 99 no reply */
{
    uint8_t a[2] = {(uint8_t)op, (uint8_t)v};
    const uint8_t *r = ask(ED_SONG, a, 2);
    return r && r[0] == op && r[1] == v ? r[2] : 99u;
}
static uint32_t slot_len(uint32_t k, uint32_t *crc)       /* from SONG without arguments */
{
    const uint8_t *r = ask(ED_SONG, wire, 0);
    *crc = ed_bk_r32(r + 4u + 12u * k + 7u);
    return ed_bk_r32(r + 4u + 12u * k + 2u);
}
static void put35(uint8_t *a, uint32_t v) { uint32_t i; for (i = 0; i < 5u; i++) a[i] = (uint8_t)((v >> (7u * i)) & 127u); }
static uint32_t get_rc(uint32_t id, uint32_t off, uint32_t n)
{
    uint8_t a[8] = {(uint8_t)id};
    const uint8_t *r;
    put35(a + 1, off);
    a[6] = n & 127u, a[7] = (uint8_t)(n >> 7);
    r = ask(ED_BK_GET, a, 8);
    return r ? r[1] : 99u;
}
static uint32_t obj_get(uint32_t id, uint8_t *d, uint32_t len)   /* rc */
{
    uint32_t off, n;
    for (off = 0; off < len; off += n) {
        uint8_t a[8];
        const uint8_t *r;
        n = len - off > 256u ? 256u : len - off;
        a[0] = (uint8_t)id;
        put35(a + 1, off);
        a[6] = n & 127u, a[7] = (uint8_t)(n >> 7);
        r = ask(ED_BK_GET, a, 8);
        if (!r || r[1])
            return r ? r[1] : 99u;
        ed_unpack7(r + 9, wire_n - 5u - 9u - 1u, d + off, n);
    }
    return 0;
}
static uint32_t obj_put(uint32_t id, const uint8_t *d, uint32_t len)   /* rc of the first refusal, or of the commit */
{
    uint8_t a[400] = {0, (uint8_t)id};
    const uint8_t *r;
    uint32_t off, n;
    put35(a + 2, len);
    put35(a + 7, st_crc32(d, len));
    r = ask(ED_BK_PUT, a, 12);
    for (off = 0; r && !r[2] && off < len; off += n) {
        n = len - off > 256u ? 256u : len - off;
        a[0] = 1;
        put35(a + 2, off);
        ed_n = 0;
        ed_pack7(d + off, n);
        memcpy(a + 7, ed_out, ed_n);
        r = ask(ED_BK_PUT, a, 7u + ed_n);
    }
    if (!r || r[2])
        return r ? r[2] : 99u;
    a[0] = 2;
    r = ask(ED_BK_PUT, a, 2);
    return r ? r[2] : 99u;
}

typedef struct { project_t part[4], loop; arr_config_t arr; } whole_t;
static void look(whole_t *w)                              /* the song on the FM-1, all of it */
{
    memcpy(w->part, proj_slot, sizeof w->part);
    proj_capture(&w->loop);
    w->arr = arrangement;
}
static int same(const whole_t *a) { static whole_t b; look(&b); return !memcmp(a, &b, sizeof b); }
/* a new song on the FM-1: parts (a bit each), part of 100 of the steps filled at random */
static void compose(uint32_t parts, uint32_t part)
{
    uint32_t i, t, s, k;
    for (i = 0; i < 5u; i++) {                            /* A..D, then the loop */
        for (t = 0; t < NPART; t++)
            for (s = 0; s < NSTEP; s++) {
                step_t *st = &trk[t].step[s];
                if (rnd(100) >= part)
                    continue;
                st->n = (uint8_t)rnd(5);
                st->time = (uint8_t)rnd(3);
                st->vel = (uint8_t)rnd(128);
                st->lvl = st->rat = 0;
                for (k = 0; k < 4u; k++)
                    st->note[k] = (uint8_t)rnd(128);
            }
        if (i == 4u)
            break;
        memset(&proj_slot[i], 0, sizeof proj_slot[i]);
        if ((parts >> i) & 1u)
            proj_capture(&proj_slot[i]);
    }
    memset(&arrangement, 0, sizeof arrangement);
    for (i = 0; i < 4u; i++)
        if ((parts >> i) & 1u) {
            arrangement.entry[arrangement.count].scene = (uint8_t)i;
            arrangement.entry[arrangement.count++].bars = 1;
        }
}

int main(void)
{
    static whole_t w[NSONG], now;
    static uint8_t raw[NSONG][ST_PAYLOAD_MAX], d[ST_PAYLOAD_MAX + 1];
    static const uint8_t PARTS[NSONG] = {3, 10, 15};
    uint32_t len[NSONG], crc, k, i, ok, taken = 0, big = 0;
    const uint8_t *r;
    memset(nor, 0xFF, sizeof nor);
    panel = PANEL_DEFAULT;
    persist_boot();
    settings_init();
    bank_resolve();
    layers_init();
    host_tracks_init();
    for (i = 0; i < NPART; i++) {
        set_engine_of(&trk[i], TRK_DEF[i][0]);
        apply_preset_to(&trk[i], TRK_DEF[i][1]);
        trk[i].engine = trk[i].eng_req;
    }
    TDRUM->p[P_E0] = DRUM_DEFAULT_KIT;
    go_home();
    turn(4);

    r = ask(ED_SONG, wire, 0);
    for (ok = r && wire_n == 4u + 12u * NSONG + 6u && r[0] == 1 && !r[1] && !r[2] && r[3] == NSONG, i = 4; ok && i < 4u + 12u * NSONG; i++)
        ok = !r[i];
    check(ok, "SONG: version 1, stopped, LOOP MODE, three empty songs");
    check(song_cmd(1, 0) == 2u && obj_get(40, d, 1) == 1u, "an empty one: LOAD rc 2, BK_GET rc 1");

    for (ok = 1, k = 0; k < NSONG; k++) {
        compose(PARTS[k], 8);
        look(&w[k]);
        ok &= song_cmd(2, k) == 0u && same(&w[k]);
        turn(2);
        r = ask(ED_SONG, wire, 0);
        ok &= r[4u + 12u * k] == 1u && r[5u + 12u * k] == PARTS[k];
    }
    check(ok, "SAVE into each: used, its parts, the song on the FM-1 as it was");
    for (ok = 1, i = 0; i < 6u; i++) {
        k = (i * 2u + i / 3u) % NSONG;
        ok &= song_cmd(1, k) == 0u && same(&w[k]);
        turn(4);
    }
    check(ok, "LOAD each, twice: the four parts, the order and the loop byte for byte");

    for (ok = 1, k = 0; k < NSONG; k++) {
        len[k] = slot_len(k, &crc);
        ok &= obj_get(ED_BK_SONG + k, raw[k], len[k]) == 0u && st_crc32(raw[k], len[k]) == crc;
    }
    check(ok, "BK_GET 40..42 without LIST: the length and CRC that SONG gives");
    for (ok = 1, k = 0; k < NSONG; k++)
        ok &= get_rc(ED_BK_SONG + k, len[k] - 8u, 8) == 0u && get_rc(ED_BK_SONG + k, len[k] - 8u, 9) == 1u &&
              get_rc(ED_BK_SONG + k, len[k], 1) == 1u && get_rc(ED_BK_SONG + k, 0xFFFFFFFFu, 2) == 1u &&
              get_rc(ED_BK_SONG + k, 0, 0) == 1u;
    check(ok, "BK_GET to the last byte, not one more");
    look(&now);
    for (ok = 1, k = 0; k < NSONG; k++) {
        sync_reload = 0;
        ok &= obj_put(ED_BK_SONG + k, raw[(k + 1u) % NSONG], len[(k + 1u) % NSONG]) == 0u && same(&now) && !sync_reload;
        turn(2);
    }
    check(ok, "BK_PUT into another slot: the song on the FM-1 as it was, no RELOAD");
    for (ok = 1, k = 0; k < NSONG; k++) {
        ok &= song_cmd(1, k) == 0u && same(&w[(k + 1u) % NSONG]);
        turn(4);
    }
    check(ok, "then LOAD: that song, byte for byte");
    ok = obj_put(41, d, 0) == 0u && song_cmd(1, 1) == 2u && slot_len(1, &crc) == 0u && !crc;
    check(ok, "BK_PUT of length 0: an empty song");

    (void)obj_put(40, raw[0], len[0]);
    for (ok = 1, i = 0; i < len[0] + 400u; i++) {
        uint32_t n = len[0], rc, was;
        memcpy(d, raw[0], n);
        if (i < n) {
            d[i] ^= (uint8_t)(1u << rnd(8));              /* one bit of each byte */
        } else if (i & 1u) {
            n = rnd(n);                                   /* cut */
        } else {
            n = 57u + rnd(ST_PAYLOAD_MAX - 57u);          /* a good header, anything after */
            for (k = 56; k < n; k++)
                d[k] = (uint8_t)rnd(256);
        }
        look(&now);
        was = slot_len(0, &crc);
        rc = obj_put(40, d, n);
        ok &= same(&now);
        if (rc == 2u) {
            uint32_t c;
            ok &= slot_len(0, &c) == was && c == crc;
        } else if (rc == 0u && n) {                       /* (a spare byte, the order: another song, and a good one) */
            taken++;
            ok &= song_cmd(1, 0) == 0u;
            turn(1);
            ok &= obj_put(40, raw[0], len[0]) == 0u;
        } else if (rc != 0u) {
            ok = 0;
        } else {
            ok &= obj_put(40, raw[0], len[0]) == 0u;
        }
    }
    check(ok && taken < len[0] / 5u, "a bit changed in each byte, 400 cut or random: refused, or a song LOAD takes");
    memset(d, 0, sizeof d);
    check(obj_put(40, d, sizeof d) == 1u && obj_put(39, d, 8) != 0u && obj_put(43, d, 8) != 0u && song_cmd(1, NSONG) == 1u &&
              song_cmd(3, 2) == 1u && song_cmd(5, 0) == 1u, "too long, no such object, song or operation: refused");

    ask(ED_BK_LIST, wire, 0);
    for (ok = wire[5] == 0u, i = 0; i < wire[6]; i++)
        ok &= wire[7u + 11u * i] < ED_BK_SONG;
    ok &= obj_get(40, d, 8) == 0u && obj_get(0, d, 8) == 0u && song_cmd(2, 1) == 0u && obj_get(0, d, 8) == 5u;
    check(ok, "BK_LIST as before; its snapshot lives through a BK_GET 40, not a SAVE");

    look(&now);
    fail_after = 1;
    ok = obj_put(42, raw[1], len[1]) == 4u;
    fail_after = 0;
    ok &= song_cmd(2, 2) == 4u;
    fail_after = -1;
    ok &= same(&now) && obj_put(42, raw[1], len[1]) == 0u;
    check(ok, "a write that fails: rc 4, the song on the FM-1 as it was, the next one goes");

    for (ok = 1, i = 5; i <= 100u; i += 5u) {
        compose(15, i);
        look(&now);
        k = song_cmd(2, 2);
        turn(1);
        if (k == 5u)
            big++;
        else
            ok &= k == 0u && song_cmd(1, 2) == 0u;
        ok &= same(&now);
        turn(2);
    }
    check(ok && big && big < 20u, "fuller and fuller songs: byte for byte, then rc 5 with nothing changed");

    compose(3, 8);                                        /* A 1, B 1 */
    turn(2);
    look(&now);
    check(song_cmd(3, 1) == 0u && arrangement_enabled && song_cmd(4, 1) == 0u, "SONG MODE, PLAY: rc 0");
    turn(4);
    ok = song.playing && song_cmd(1, 0) == 3u && song_cmd(2, 0) == 3u && song_cmd(3, 0) == 3u && song_cmd(4, 1) == 3u &&
         obj_put(40, raw[0], len[0]) == 3u && obj_get(40, d, 8) == 0u;
    check(ok, "while it plays: LOAD, SAVE, the mode, PLAY and BK_PUT rc 3, BK_GET goes");
    for (i = 0; song.playing && i < 2000u; i++)
        turn(1);
    turn(200);
    look(&w[0]);
    check(!song.playing && !memcmp(&now.loop, &w[0].loop, sizeof now.loop), "the order once, then it stops for good and the loop is back");
    ok = song_cmd(3, 0) == 0u && !arrangement_enabled && song_cmd(4, 1) == 0u;
    turn(i * 3u);
    ok &= song.playing && song_cmd(4, 0) == 0u;
    turn(2);
    check(ok && !song.playing, "LOOP MODE: it plays on until STOP");
    ok = song_cmd(3, 1) == 0u;
    turn(2);
    look(&now);
    for (i = 1; i <= 5u; i++) {                           /* four parts and the loop: five unpacked */
        start_at = i;
        ok &= obj_put(42, raw[2], len[2]) == 0u && !start_at && song.playing;
        turn(2);
        ok &= song_cmd(4, 0) == 0u;
        turn(2);
        ok &= !song.playing && same(&now) && obj_get(42, d, len[2]) == 0u && !memcmp(d, raw[2], len[2]);
    }
    check(ok, "a MIDI START as a BK_PUT is checked: the song is written, the loop comes back");
    arrangement.entry[1].scene = 2;                       /* C: empty */
    ok = song_cmd(4, 1) == 2u;
    turn(2);
    check(ok && !song.playing, "an order over an empty part: PLAY rc 2, nothing starts");
    printf("song usb: %u failure(s)\n", fails);
    return fails != 0;
}
