#ifndef FW_P2_LINK_H
#define FW_P2_LINK_H

#include <stdbool.h>
#include <stdint.h>

#ifndef CORE_RAM_CODE
#if defined(__riscv)
#define CORE_RAM_CODE __attribute__((section(".highcode")))
#else
#define CORE_RAM_CODE
#endif
#endif

#define P2_LINK_VERSION 2U
#define P2_LINK_HEADER_SIZE 32U
#define P2_LINK_MAX_DATA 128U
#define P2_LINK_MAX_FRAME (P2_LINK_HEADER_SIZE + P2_LINK_MAX_DATA + 2U)
#define P2_LINK_MAX_CREDIT 16384U
#define P2_LINK_HELLO 1U
#define P2_LINK_OFFER 2U
#define P2_LINK_SYNC 3U
#define P2_LINK_EXCHANGE 4U
#define P2_LINK_MASTER_FLAG 1U
#define P2_LINK_DATA_FLAG 2U
#define P2_LINK_ACK_FLAG 4U
#define P2_LINK_REKEY_FLAG 8U

typedef struct {
    void *context;
    uint16_t (*rx_available)(void *context);
    uint16_t (*rx_read)(void *context, uint8_t *dst, uint16_t maximum);
    uint16_t (*tx_free)(void *context);
    bool (*tx_write)(void *context, const uint8_t *src, uint16_t length);
    void (*flush)(void *context);
} p2_io_t;

typedef struct {
    uint32_t tx_bytes;       /* Bytes whose matching peer ACK was accepted. */
    uint32_t rx_bytes;       /* Bytes queued to this endpoint's UART TX once. */
    uint32_t duplicates;
    uint32_t retries;        /* Repeated emission of a still-pending DATA. */
    uint32_t timeouts;
    uint32_t invalid;
    uint32_t session_changes;
    uint32_t dropped;        /* Known pending/RX bytes discarded at boundary. */
    uint32_t backpressure;
} p2_link_stats_t;

/* Access from main/IRQ must be serialized by the caller. No IRQ changes here.
 * All IO functions must be bounded and must remain in RAM on the target.
 * tx_write is atomic/all-or-nothing; rx_read never returns more than maximum.
 * flush discards both UART queues. Initial synchronization does not flush.
 */
typedef struct {
    p2_io_t io;
    p2_link_stats_t stats;
    uint32_t master_epoch;
    uint32_t slave_epoch;
    uint32_t offer_master;
    uint32_t offer_slave;
    uint32_t nonce_counter;
    uint32_t tx_seq;
    uint32_t rx_expected;
    uint32_t last_rx_ms;
    uint32_t pending_since;
    uint32_t batch_since;
    uint16_t peer_credit;
    uint8_t pending_length;
    uint8_t state;
    bool master;
    bool ever_ready;
    bool rx_ack_valid;
    bool pending_sent;
    bool offer_valid;
    bool reply_offer;
    bool batch_waiting;
    bool rekey_requested;
    uint8_t pending[P2_LINK_MAX_DATA];
#if APP_PROFILE == 3
    uint32_t pair_low;
    uint32_t pair_high;
#endif
} p2_link_t;

bool p2_link_init(p2_link_t *link, bool master,
                  uint32_t boot_nonce, const p2_io_t *io);
#if APP_PROFILE == 3
/* RF must be stopped. Call immediately after init, before exchanging frames. */
bool p2_link_bind(p2_link_t *link, uint32_t pair_low, uint32_t pair_high);
#endif
CORE_RAM_CODE uint16_t p2_link_make_frame(p2_link_t *link, uint8_t *dst,
                                          uint16_t capacity, uint32_t now_ms);
CORE_RAM_CODE bool p2_link_accept(p2_link_t *link, const uint8_t *src,
                                  uint16_t length, uint32_t now_ms);
CORE_RAM_CODE void p2_link_tick(p2_link_t *link, uint32_t now_ms);
CORE_RAM_CODE void p2_link_note_timeout(p2_link_t *link, uint32_t now_ms);
CORE_RAM_CODE bool p2_link_ready(const p2_link_t *link);
CORE_RAM_CODE uint16_t p2_link_crc16(const uint8_t *src, uint16_t length);

#endif
