#ifndef FW_P3_BINDING_H
#define FW_P3_BINDING_H

#include <stdint.h>

#define P3_BINDING_VERSION 1U
#define P3_UID_SIZE 8U
#define P3_DISCOVERY_CHANNEL 39U
#define P3_DISCOVERY_ACCESS_ADDRESS 0x6E5033B6UL

/* Local orientation in RAM; persistent and RF encoders are explicit. The
 * original two nonces identify a binding. Fresh boot/window challenges are
 * exchanged separately and never silently rewrite this descriptor. */
typedef struct {
    uint8_t local_uid[P3_UID_SIZE];
    uint8_t peer_uid[P3_UID_SIZE];
    uint32_t pair_low;
    uint32_t pair_high;
    uint32_t access_address;
    uint32_t local_nonce;
    uint32_t peer_nonce;
    uint8_t channel;
    uint8_t master;
    uint8_t version;
    uint8_t reserved;
} p3_binding_t;

#endif
