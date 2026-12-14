#ifndef GOBT_FINGERPRINT_H
#define GOBT_FINGERPRINT_H
#include <stdint.h>

enum fp_group { FP_HID, FP_AUDIO, FP_RADIO, FP_ROUTE, FP_PAIR, FP_TABLE, FP_DIMP, FP_DBS };
/* Reads are bounded by the module size. Only a full digest authorizes use.
 * For a tag collision bad_off may identify the start of the failing block. */
int fp_check(enum fp_group group, uint32_t size, uint32_t delta,
             uint32_t (*read32)(void *, uint32_t), void *ctx, uint32_t *bad_off);
int fp_fits(enum fp_group group, uint32_t size);
#ifdef GOBT_HOST_TEST
int fp_word_ok(uint32_t orig, uint32_t live, uint32_t delta);
#endif
#endif
