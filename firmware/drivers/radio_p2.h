#ifndef RADIO_P2_H
#define RADIO_P2_H

#include <stdbool.h>
#include <stdint.h>
#include "p2_link.h"
#include "uart_port.h"

typedef struct {
    uint32_t magic;
    uint32_t master;
    uint32_t initialized;
    uint32_t connected;
    uint32_t state;
#if APP_PROFILE != 3
    uint32_t uptime_ms;
#endif
    uint32_t tx_frames;
    uint32_t rx_frames;
    uint32_t crc_errors;
    uint32_t invalid_frames;
    uint32_t api_errors;
    uint32_t timeouts;
    uint32_t tx_watchdogs;
    uint32_t last_rx_ms;
    int32_t last_rssi;
#if APP_PROFILE != 3
    uint32_t last_bad_length;
    uint8_t last_bad_header[8];
#endif
#if APP_PROFILE != 3
    p2_link_stats_t link;
    uart_stats_t uart;
#endif
    uint32_t rf_recoveries;
#if APP_PROFILE != 3
    uint32_t max_poll_ticks;
    uint32_t max_lle_ticks;
    uint32_t tick_hz;
#endif
#if P2_DIAG_BUTTON
    uint32_t first_rx_overflow[10];
    uint32_t first_link_fault[10];
    uint32_t max_main_gap_ticks;
    uint32_t stack_unused_bytes;
    uint32_t rx_window_timeouts;
#endif
} p2_diagnostics_t;

extern volatile p2_diagnostics_t g_p2_diagnostics;
bool radio_p2_init(void);
void radio_p2_poll(void);
bool radio_p2_connected(void);
#if APP_PROFILE == 3
#include "p3_binding.h"
#include "p3_rendezvous.h"
/* These Flash-side configuration calls require RF already stopped. */
bool radio_p3_init(void);
bool radio_p3_business_start(const p3_binding_t *binding, uint32_t nonce);
/* Start a new stopped-RF session on a non-public runtime channel. The stored
 * binding and its channel remain unchanged; this does not retune live RF. */
bool radio_p3_business_start_on_channel(const p3_binding_t *binding,
                                       uint32_t nonce, uint8_t channel);
/* Flash-side diagnostic read; call only after RF has stopped. */
uint8_t radio_p3_active_channel(void);
/* Flash caller only: RF must already be stopped, UART paused and its TX
 * queue empty. Load control code over the dedicated UART TX workspace. */
void radio_p3_control_prepare(void);
/* P3 control payload pointers must refer to RAM. Capacity is supplied in
 * *rx_length, actual received length returned there. A valid no-packet result
 * has length zero. Buffers must not overlap the UART TX/code workspace.
 * Call prepare after every Flash-storage phase. RF is stopped and BLE IRQs
 * disabled on every return. UART must remain paused during the exchange. */
void radio_p3_control_exchange(const uint8_t *tx, uint8_t tx_length,
                               uint8_t *rx, uint8_t *rx_length,
                               uint32_t listen_us, uint8_t control_channel);
/* RAM-only lifecycle: begin before entering the business RAM loop; stop before
 * any return to Flash code. A failed hardware stop remains faulted in RAM. */
void radio_p3_business_run_begin(void);
void radio_p3_stop(void);
#endif
#if P2_DIAG_BUTTON
void radio_p2_diag_stack_init(void);
void radio_p2_diag_link_fault(const p2_link_t *context, uint8_t reason, uint32_t now);
void radio_p2_diag_rx_overflow(uint32_t now);
/* Diagnostic image only: freezes the link and repeatedly writes a binary
 * snapshot. It never returns to the transparent UART service. */
void radio_p2_diag_dump_and_halt(void) __attribute__((noreturn));
#endif
#if P2_SWD_BENCH
typedef struct {
    uint32_t ticks;
    uint32_t detail; /* event | RF state<<8 | callback flags<<16 | id<<24 */
    uint32_t sequences; /* low 16 bits TX sequence, high 16 bits RX expected */
} p2_swd_event_t;
typedef struct {
    uint32_t magic;
    uint32_t count;
    uint32_t gap_ms;
    uint32_t gap_last_rx_ms;
    uint32_t gap_pending_since;
    uint32_t gap_state;
    uint32_t gap_tx_seq;
    uint32_t gap_rx_expected;
    uint32_t timeout_before_aa;
    uint32_t timeout_after_aa;
    uint32_t timeout_tx;
    uint32_t timeout_other;
    uint32_t gap_crc_errors;
    uint32_t gap_event_count;
    p2_swd_event_t recent[8];
    p2_swd_event_t gap_events[8];
} p2_swd_trace_t;
extern volatile p2_swd_trace_t g_p2_swd_trace;
/* Terminal snapshot: disables interrupts, stops RF, and leaves RAM intact.
 * Call only from the standalone SWD bench, never from a business build. */
void radio_p2_swd_freeze(void);
#endif

#endif
