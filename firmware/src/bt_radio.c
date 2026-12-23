/* SPDX-License-Identifier: GPL-3.0-only
 * KARMA 3.3 (KARMA_BT): Bluetooth audio in, a phone into the SMP track. The stack is maxravedj/fm1-audio-router v0.7.2's
 * receiver (MPL-2.0 / GPL-3.0-only OR MPL-2.0; Henri David's BR/EDR stack from Optimist, through Charles Vestal's
 * fm1-base), in bt/ as it came, SBC only: no AAC, aptX, LDAC, no second source, no BLE stack (the radio's start-up
 * is BR/EDR's own, bt/ble/rf_share.h). This file is KARMA's side of it, where fm1-audio-router has device/bt_own.c,
 * bt_own_audio.c and bt_receiver_device.c. Built on its own at -Oz (tools/build.py build_bt), KARMA reaches it through
 * bt_karma.h. */
#include <stdint.h>
#include "bt_karma.h"
#define KARMA_BT 1
#define FM1_IRQ_ONLY                                    /* (fm1_irq.h: no crash records here, they are KARMA's) */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")   /* (core.h's) */
#define FELUCCA_CDC 0                                   /* (KARMA's console is the other unit's: the stack prints nothing) */
void *memset(void *d, int c, unsigned n);               /* (libc.c) */
void *memcpy(void *d, const void *s, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);
extern volatile uint32_t fm1_ms;                        /* (core.h: milliseconds since boot) */
static void str_cpy(char *d, const char *s, unsigned max)   /* (libc.c's, a static there) */
{
    unsigned i = 0;
    while (s[i] && i + 1 < max) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}
#define FELUCCA_BT_AUDIO 1
#define FELUCCA_FLASH 1
#define FELUCCA_BT_AFH 1
#define FELUCCA_BLE 0
#define FELUCCA_BT_DIAG 0
#define FELUCCA_DUAL 0
#define APP_BT_RECEIVER
#define BTR_NAME "KARMA FM-1"                          /* (what the phone lists) */
#define BTI_RING 32u
#define uECC_SUPPORTS_secp160r1 0                       /* (the pairing's maths: legacy SSP's P-192 only, bt_safer.c) */
#define uECC_SUPPORTS_secp224r1 0
#define uECC_SUPPORTS_secp256r1 0
#define uECC_SUPPORTS_secp256k1 0
#define uECC_SUPPORT_COMPRESSED_POINT 0
#define BTR_RING 4096u                                  /* the decoded PCM ring: 93 ms (fm1-audio-router: 8192); the main loop */
#define BTR_TARGET 3072u                                /* decodes, the audio interrupt takes: 70 ms through a long redraw */
/* (KARMA) the three big buffers in SLICER's STUT space (slicer.c karma_bt_share, 32 KB; STUT pauses while Bluetooth is on):
 * the decoded PCM, the radio engine's table (its DMA), the receptions' ring */
#define BT_SH_PCM 0u
#define BT_SH_TAB (BTR_RING * 4u)
#define BT_SH_RING (BT_SH_TAB + 4352u)                  /* (bt_inq.c BTI_TAB_ALLOC, the receiver's) */
#define IN_POOL __attribute__((section(".pool")))
#define BA_KEEP 2u
#define BA_ATTR
#define BP_MQ_ATTR
static uint8_t ba_live;                                 /* (fm1-audio-router bt_own.c: the link carries audio) */
static uint8_t own_bta_attached;
#include "bt/ble/ble_util.h"
#include "fm1_irq.h"
static inline uint32_t irq_save(void) { fm1_irq_off(); return 0; }   /* (fm1_flash.h's, whose RAM code is KARMA's: */
static inline void irq_restore(uint32_t f) { (void)f; fm1_irq_on(); }   /* not included here, not kept twice) */
#include "fm1_guard.h"
#include "fm1_time.h"
#include "fm1_ble.h"
#include "fm1_bredr.h"
static char *put_dec(char *q, uint32_t v)               /* (the stack's log lines: v in decimal at q, the end back) */
{
    char t[10];
    uint32_t n = 0;
    do
        t[n++] = (char)('0' + v % 10u);
    while (v /= 10u);
    while (n)
        *q++ = t[--n];
    *q = 0;
    return q;
}
static void shim_log(const char *s) { (void)s; }        /* (fm1-audio-router radio.c: its log ring; none here yet) */
static void con_puts(const char *s) { (void)s; }        /* (the stack's console lines: none) */
static void con_putc(char c) { (void)c; }
static void con_hex(uint32_t v, uint32_t n) { (void)v, (void)n; }
static void con_dec(int32_t v) { (void)v; }
#include "bt/ble/ble_vm.h"                               /* (struct ble_rf_trims) */
#include "bt/br/bt_audio.h"
#include "bt/br/bta_mem.c"
static const struct ble_rf_trims BT_TRIMS = {{0x0B, 0x0B}, {1, 7, 4, 7, 11, 1, 7}, {0}, {0}};   /* (fm1-audio-router bt_own.c OWN_TRIMS) */
static int bt_trims(struct ble_rf_trims *t) { *t = BT_TRIMS; fm1_rf_cal_on = 1; return 1; }
#define BTI_RADIO_TRIMS bt_trims
#include "bt/br/bt_inq.c"

/* ---- KARMA's side (fm1-audio-router bt_receiver_device.c, one source) ---------------------------------------------- */
/* what is kept: our BR/EDR address and the remembered phones with their link keys, in bta (bta_mem.c), saved with
 * the settings (project.c, when quiet). The record: "KB", version 1, own_set, our address (6), nmem, 0, then the
 * BTA_MEMS phones (address 6, bonded, link key 16, name 17), zeros to KARMA_BT_REC */
#define BT_REC_MEM 12u
#define BT_REC_ONE 40u
_Static_assert(BT_REC_MEM + BTA_MEMS * BT_REC_ONE <= KARMA_BT_REC, "the pairings' record");
static uint8_t rec_new;
static void bt_keep_poll(void)
{
    if (bta.key_new) {                                  /* (the store's cue: an address or a link key changed) */
        bta.key_new = 0;
        rec_new = 1;
    }
}
int karma_bt_rec_new(void)
{
    int n = rec_new;
    rec_new = 0;
    return n;
}
int karma_bt_rec_fill(uint8_t *b)
{
    uint32_t i, any = 0;
    memset(b, 0, KARMA_BT_REC);
    b[0] = 'K', b[1] = 'B', b[2] = 1u, b[3] = bta.own_set;
    memcpy(b + 4, bta.own, 6);
    b[10] = bta.nmem;
    for (i = 0; i < bta.nmem && i < BTA_MEMS; i++) {
        uint8_t *m = b + BT_REC_MEM + i * BT_REC_ONE;
        memcpy(m, bta.mem[i].addr, 6);
        m[6] = bta.mem[i].bonded;
        memcpy(m + 7, bta.mem[i].lk, 16);
        memcpy(m + 23, bta.mem[i].name, 17);
        any |= bta.mem[i].bonded;
    }
    return bta.own_set && any;
}
void karma_bt_rec_load(const uint8_t *b)
{
    uint32_t i;
    if (b[0] != 'K' || b[1] != 'B' || b[2] != 1u || b[3] != 1u || b[10] > BTA_MEMS)
        return;                                         /* (not ours, or nothing kept: a fresh address, no phones) */
    memcpy(bta.own, b + 4, 6);
    bta.own_set = 1;
    bta.nmem = b[10];
    for (i = 0; i < bta.nmem; i++) {
        const uint8_t *m = b + BT_REC_MEM + i * BT_REC_ONE;
        memcpy(bta.mem[i].addr, m, 6);
        bta.mem[i].bonded = m[6] == 1u;
        memcpy(bta.mem[i].lk, m + 7, 16);
        memcpy(bta.mem[i].name, m + 23, 17);
        bta.mem[i].name[16] = 0;
    }
}
/* on: the radio up, listening for a phone (a known one reconnects; a new one only while pairing) -> 0, -1 failed */
_Static_assert(BT_SH_RING + BTI_RING * sizeof(struct bti_rx) <= KARMA_BT_SHARE_BYTES, "Bluetooth's buffers: past STUT's space");
_Static_assert(BTI_TAB_ALLOC == 4352u, "BT_SH_RING: the receiver's table size");
/* STUT's space to Bluetooth: STUT stops using it within a block (slicer.c), then it is cleared */
static void bt_take(void)
{
    uint32_t i;
    if (karma_bt_owns)
        return;
    karma_bt_owns = 1;
    fm1_delay_ms(20);                                   /* (a few audio blocks: the render on either core is past it) */
    for (i = 0; i < KARMA_BT_SHARE_BYTES / 4u; i++)
        ((uint32_t *)(void *)karma_bt_share)[i] = 0;
}
static void bt_give(void)                               /* back to STUT, the radio stopped (its DMA too) */
{
    uint32_t i;
    if (!karma_bt_owns || bti_busy())
        return;
    for (i = 0; i < KARMA_BT_SHARE_BYTES / 4u; i++)
        ((uint32_t *)(void *)karma_bt_share)[i] = 0;
    __asm__ volatile("" ::: "memory");
    karma_bt_owns = 0;
}
void karma_bt_boot(void)
{
    bt_take();
    bti_attach();                                       /* (IRQs off, the vectors still writable: before fm1_guard_lock_top) */
    own_bta_attached = 1;
    (void)bti_radio_up();                               /* (once; CPU1 not started: "unheld, CPU1 did not come back",
                                                         * bt_inq.c; bti_clk_start keeps rf_up) */
}
int karma_bt_on(int on)
{
    if (on) {
        bt_take();
        if (!own_bta_attached) {                        /* the radio's two interrupt lines, once (held until a run) */
            uint32_t f = irq_save();
            fm1_guard_unlock_top();
            bti_attach();
            fm1_guard_lock_top();
            irq_restore(f);
            own_bta_attached = 1;
        }
        if (!brl.on) {
            br_reset();
            br_retry_at = fm1_ms + 3000u;
            br_retry_index = 0;
            brl.reconnect_hold = 0;
            brl.on = 1;
            brl.pairing = 0;
            br_listen();
        }
        return bti_busy() ? 0 : -1;
    }
    if (brl.on) {
        brl.on = 0;
        brl.pairing = 0;
        br_drop(1, BR_FAIL_USER, 0);
    }
    return 0;
}
void karma_bt_pair(int on) { br_pair(on); }      /* the phone's list shows "FM-1" while on */
int karma_bt_pairing(void) { return brl.on && brl.pairing; }
int karma_bt_connected(void)
{
    return brl.on && !brl.closing && brl.encrypted && brl.setup && brl.phase == BR_LINKED;
}
void karma_bt_poll(void)                         /* the main loop: the radio's receptions, SBC decoded here */
{
    if (!own_bta_attached)
        return;
    bti_poll();
    bt_keep_poll();
    if (!brl.on)
        bt_give();                                      /* (off: STUT gets its space back once the radio has stopped) */
}
/* the audio interrupt (audio.c audio_block, after the USB input): the phone's PCM at its rate (44.1 / 48 kHz) to 44.1,
 * linear, the ring's fill held at BTR_TARGET (+-1000 ppm, as fm1-audio-router's servo), into the output and into
 * the USB input's stems (usb.c spk_stem): the SAMPLE track records it and the VOCODER hears it as it does the USB input */
static inline int32_t bt_clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
void karma_bt_mix(int32_t *out, int16_t *in_l, int16_t *in_r, uint32_t n)
{
    uint32_t i, r = btr_r, w = btr_w, base = btr_rate == 48000u ? 71332u : 65536u;
    int32_t err;
    if (!brl.on || !karma_bt_owns)
        return;
    if (!btr_primed) {
        if (w - r < BTR_TARGET)
            return;
        btr_primed = 1;
    }
    err = ((int32_t)(w - r) - (int32_t)BTR_TARGET) / 16;
    err = err > 66 ? 66 : err < -66 ? -66 : err;
    btr_servo += (err * 256 - btr_servo) / 32;
    btr_step = base + (uint32_t)(btr_servo / 256);
    for (i = 0; i < n; i++) {
        const int16_t *a, *b;
        int32_t f, l, rr;
        if (w - r < 2u) {
            btr_stats.underruns++;
            btr_primed = 0;
            btr_phase = 0;
            break;
        }
        a = btr_pcm[r & (BTR_RING - 1u)], b = btr_pcm[(r + 1u) & (BTR_RING - 1u)];
        f = (int32_t)(btr_phase & 65535u);
        l = a[0] + (((int32_t)b[0] - a[0]) * f >> 16);
        rr = a[1] + (((int32_t)b[1] - a[1]) * f >> 16);
        out[2u * i] = bt_clamp(out[2u * i] + l, -65535, 65535);
        out[2u * i + 1u] = bt_clamp(out[2u * i + 1u] + rr, -65535, 65535);
        in_l[i] = (int16_t)bt_clamp(in_l[i] + l, -32768, 32767);
        in_r[i] = (int16_t)bt_clamp(in_r[i] + rr, -32768, 32767);
        btr_phase += btr_step;
        r += btr_phase >> 16;
        btr_phase &= 65535u;
    }
    __asm__ volatile("" ::: "memory");
    btr_r = r;
}
