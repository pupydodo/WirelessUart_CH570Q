#ifndef FW_P3_RENDEZVOUS_H
#define FW_P3_RENDEZVOUS_H

#include <stdbool.h>
#include <stdint.h>

#define P3_RENDEZVOUS_CHANNEL_COUNT 3U
#define P3_RENDEZVOUS_SLOT_MS 240U
#define P3_RENDEZVOUS_SLOT_COUNT 15U
#define P3_RENDEZVOUS_LOCK_MS 8000U
#define P3_RENDEZVOUS_UNDECIDED 63U
#define P3_BUSINESS_CHANNEL_COUNT 37U

/* Control-workspace state only; no permanent writable RAM is allocated by
 * this module. The caller uses these Flash functions with RF stopped. */
typedef struct {
    uint32_t started_at;
    uint32_t locked_until;
    uint8_t locked_channel;
    uint8_t reserved[3];
} p3_rendezvous_t;

void p3_rendezvous_init(p3_rendezvous_t *state, uint32_t now);
uint8_t p3_rendezvous_channel(const p3_rendezvous_t *state, uint32_t now);
/* Call only after the caller has accepted the peer's complete control frame.
 * Invalid channels leave all state unchanged. Valid frames may renew a lock;
 * expiry resumes the original scan phase without changing a saved binding. */
bool p3_rendezvous_lock(p3_rendezvous_t *state, uint8_t channel, uint32_t now);
bool p3_rendezvous_is_public(uint8_t channel);
bool p3_business_channel_valid(uint8_t channel);
/* Candidate index0..36 maps to channel1..18,20..38. Invalid indices return63. */
uint8_t p3_business_channel_from_index(uint8_t index);

#endif
