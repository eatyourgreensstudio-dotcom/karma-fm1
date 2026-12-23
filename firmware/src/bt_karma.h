/* SPDX-License-Identifier: GPL-3.0-only */
/* KARMA 3.3 (KARMA_BT): between KARMA (felucca.c) and its Bluetooth unit (bt_radio.c, the stack in bt/), which is
 * built on its own at -Oz (tools/build.py build_bt): the flash is tight, and its code is the radio's, not the sound's */
#pragma once
#include <stdint.h>

#define KARMA_BT_SHARE_BYTES 32768u
extern uint8_t karma_bt_share[KARMA_BT_SHARE_BYTES];   /* slicer.c: STUT's recordings, lent while Bluetooth is on */
extern volatile uint8_t karma_bt_owns;                 /* 1: Bluetooth has it (STUT pauses, slicer.c) */

void karma_bt_boot(void);                              /* at boot, IRQs off, before CPU1 starts (main.c): the radio's
                                                        * start-up program, which wants CPU1 still, and its IRQ lines */
int karma_bt_on(int on);                               /* the radio up, listening (a known phone reconnects) -> 0 */
void karma_bt_pair(int on);                            /* the phone's list shows "FM-1" while on */
int karma_bt_pairing(void);
int karma_bt_connected(void);
void karma_bt_poll(void);                              /* the main loop: receptions, the phone's SBC decoded */
void karma_bt_mix(int32_t *out, int16_t *in_l, int16_t *in_r, uint32_t n);   /* the audio interrupt, n <= a block */
/* the pairings, kept in the settings object's fourth part (project.c): KARMA's Bluetooth address and up to 4 phones
 * with their link keys. load: at boot, before karma_bt_boot; fill: 1 = a phone is paired, the record in b; new: 1 once
 * after a pairing (or a forgotten one) changed it */
#define KARMA_BT_REC 176u
void karma_bt_rec_load(const uint8_t *b);
int karma_bt_rec_fill(uint8_t *b);
int karma_bt_rec_new(void);
