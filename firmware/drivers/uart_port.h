#ifndef UART_PORT_H
#define UART_PORT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_dropped;
    uint32_t tx_rejected;
    uint32_t overrun_errors;
    uint32_t frame_errors;
    uint32_t parity_errors;
    uint32_t break_errors;
    uint32_t rx_high_water;
    uint32_t tx_high_water;
#if P2_DIAG_BUTTON
    uint32_t irq_entries;
    uint32_t no_source_irqs;
    uint32_t software_kicks;
#endif
} uart_stats_t;

void uart_port_init(void);
bool uart_port_read(uint8_t *value);
uint16_t uart_port_rx_count(void);
uint16_t uart_port_tx_free(void);
/* Nonblocking bounded refill when FIFO space exists, independent of THRE.
 * Safe from serialized main/RF callers; preserves the caller's IRQ state. */
void uart_port_tx_service(void);
/* One logical producer, serialized between main and RF callbacks. Enqueue is
 * all-or-nothing and nonblocking, with saved/restored IRQ state. */
bool uart_port_write(const uint8_t *data, uint16_t length);
void uart_port_snapshot(uart_stats_t *stats);
#if P2_DIAG_BUTTON
uint32_t uart_port_rx_total(void);
#endif
/* P2 engine owns the producer/consumer calls under its IRQ guard. */
uint16_t uart_port_read_buffer(uint8_t *data, uint16_t maximum);
void uart_port_discard_queues(void);

/* P3 only. Pause before entering the control phase or borrowing RX storage. */
void uart_port_p3_pause(void);
void *uart_port_p3_workspace(void);

#endif
