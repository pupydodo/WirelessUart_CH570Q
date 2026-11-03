#ifndef FW_P3_PAIRING_H
#define FW_P3_PAIRING_H

#include <stdbool.h>
#include <stdint.h>
#include "p3_binding.h"
#include "p3_rendezvous.h"

#define P3_PAIR_WIRE_VERSION 3U
#define P3_PAIR_FRAME_SIZE 54U
#define P3_PAIR_WINDOW_MS 30000U
#define P3_PAIR_COLLECT_MS 5000U
#define P3_PAIR_CHANNEL_COUNT P3_BUSINESS_CHANNEL_COUNT
#define P3_PAIR_CHANNEL_UNDECIDED 63U

#define P3_PAIR_HELLO 1U
#define P3_PAIR_PROPOSE 2U
#define P3_PAIR_PENDING 3U
#define P3_PAIR_ACTIVE 4U

#define P3_PAIR_IDLE 0U
#define P3_PAIR_DISCOVERING 1U
#define P3_PAIR_NEGOTIATING 2U
#define P3_PAIR_HAVE_PENDING 3U
#define P3_PAIR_HAVE_ACTIVE 4U
#define P3_PAIR_READY 5U
#define P3_PAIR_FAILED 6U

#define P3_PAIR_STORE_NONE 0U
#define P3_PAIR_STORE_PENDING 1U
#define P3_PAIR_STORE_ACTIVATE 2U

#define P3_PAIR_FAIL_NONE 0U
#define P3_PAIR_FAIL_TIMEOUT 1U
#define P3_PAIR_FAIL_COLLISION 2U
#define P3_PAIR_FAIL_STORE 3U
#define P3_PAIR_FAIL_IDENTITY 4U

/* A main-context-only engine. Call only with RF stopped; this code need not
 * occupy scarce .highcode RAM. The app owns old active/pending records and
 * executes each requested store action before reporting its durable result.
 * Never free a durable pending record merely because this engine times out.
 */
typedef struct {
    p3_binding_t binding;
    uint32_t local_challenge;
    uint32_t peer_challenge;
    uint32_t deadline;
    uint32_t collect_deadline;
    uint32_t next_tx;
    uint32_t random_state;
    uint8_t phase;
    uint8_t failure;
    uint8_t store_action;
    uint8_t peer_kind;
    uint8_t channel_attempt;
    uint8_t business_channel;
    bool explicit_window;
    bool candidate;
    bool durable_pending;
    bool durable_active;
    bool peer_echo;
    bool active_emitted;
    bool channel_confirmed;
} p3_pairing_t;

void p3_pairing_init(p3_pairing_t *pairing,
                     const uint8_t local_uid[P3_UID_SIZE], uint32_t nonce);
void p3_pairing_begin(p3_pairing_t *pairing, uint32_t now, uint32_t nonce);
bool p3_pairing_resume(p3_pairing_t *pairing, const p3_binding_t *binding,
                       bool active, uint32_t now, uint32_t fresh_nonce);
/* Select immediately after begin/resume. Changing an attempt after receiving
 * a peer challenge or emitting ACTIVE requires a new begin/resume. Selection
 * is volatile: binding.channel and the persistent v1 record remain CH39. */
bool p3_pairing_select_channel(p3_pairing_t *pairing, uint8_t attempt);
uint8_t p3_pairing_business_channel(const p3_pairing_t *pairing);
void p3_pairing_tick(p3_pairing_t *pairing, uint32_t now);
uint16_t p3_pairing_make_frame(p3_pairing_t *pairing, uint8_t *dst,
                               uint16_t capacity, uint32_t now);
bool p3_pairing_accept(p3_pairing_t *pairing, const uint8_t *src,
                       uint16_t length, uint32_t now);
uint8_t p3_pairing_action(const p3_pairing_t *pairing);
bool p3_pairing_store_result(p3_pairing_t *pairing, uint8_t action,
                             bool successful, uint32_t now);
bool p3_pairing_ready(const p3_pairing_t *pairing);
uint8_t p3_pairing_failure(const p3_pairing_t *pairing);
bool p3_pairing_binding_valid(const p3_binding_t *binding);

#endif
