#include "p3_rendezvous.h"
#include <stddef.h>

typedef char p3_rendezvous_layout[(sizeof(p3_rendezvous_t) == 12U) ? 1 : -1];

/* Each channel's five slot positions have all15 cyclic differences. Thus
 * two copies at any integer slot phase meet on each public channel. With
 * fractional phase, one of the adjacent matches overlaps at least half a
 * slot. This proves frequency opportunities for equal-rate clocks, not RF
 * packet delivery, absence of interference, or an exact connection time. */
static const uint8_t slots[P3_RENDEZVOUS_SLOT_COUNT] = {
    39U, 39U, 39U, 39U, 19U, 19U, 0U, 39U,
    19U, 0U, 19U, 19U, 0U, 0U, 0U
};

bool p3_rendezvous_is_public(uint8_t channel)
{
    return channel == 39U || channel == 19U || channel == 0U;
}

bool p3_business_channel_valid(uint8_t channel)
{
    return channel > 0U && channel < 39U && channel != 19U;
}

uint8_t p3_business_channel_from_index(uint8_t index)
{
    if(index >= P3_BUSINESS_CHANNEL_COUNT) { return P3_RENDEZVOUS_UNDECIDED; }
    return (uint8_t)(index + 1U + (index >= 18U ? 1U : 0U));
}

void p3_rendezvous_init(p3_rendezvous_t *state, uint32_t now)
{
    if(state == NULL) { return; }
    state->started_at = now;
    state->locked_until = now;
    state->locked_channel = P3_RENDEZVOUS_UNDECIDED;
    state->reserved[0] = 0U;
    state->reserved[1] = 0U;
    state->reserved[2] = 0U;
}

uint8_t p3_rendezvous_channel(const p3_rendezvous_t *state, uint32_t now)
{
    uint32_t remaining;
    uint32_t elapsed;
    if(state == NULL) { return P3_RENDEZVOUS_UNDECIDED; }
    remaining = state->locked_until - now;
    /* A lock is only the bounded8s immediately preceding its deadline. This
     * also avoids reinterpreting an old deadline as active after2^31ms. */
    if(p3_rendezvous_is_public(state->locked_channel) &&
       remaining != 0U && remaining <= P3_RENDEZVOUS_LOCK_MS)
    {
        return state->locked_channel;
    }
    elapsed = now - state->started_at;
    return slots[(elapsed / P3_RENDEZVOUS_SLOT_MS) % P3_RENDEZVOUS_SLOT_COUNT];
}

bool p3_rendezvous_lock(p3_rendezvous_t *state, uint8_t channel, uint32_t now)
{
    if(state == NULL || !p3_rendezvous_is_public(channel)) { return false; }
    state->locked_channel = channel;
    state->locked_until = now + P3_RENDEZVOUS_LOCK_MS;
    return true;
}
