#include "CH57x_common.h"
#include "board_config.h"
#include "irq_guard.h"
#include "ring_buffer.h"
#include "uart_port.h"
#if P2_DIAG_BUTTON
#include "radio_p2.h"
#include "timebase.h"
#endif

#if APP_PROFILE == 3
static uint8_t rx_storage[BOARD_UART_BUFFER_SIZE] __attribute__((aligned(4)));
static uint8_t tx_storage[BOARD_UART_BUFFER_SIZE]
    __attribute__((section(".p3_uart_tx_storage"), aligned(4)));
#else
static uint8_t rx_storage[BOARD_UART_BUFFER_SIZE];
static uint8_t tx_storage[BOARD_UART_BUFFER_SIZE];
#endif
static ring_buffer_t rx_ring;
static ring_buffer_t tx_ring;
static volatile uart_stats_t counters;

static __HIGH_CODE void update_rx_high_water(void)
{
    uint16_t count = ring_count(&rx_ring);
    if(count > counters.rx_high_water) { counters.rx_high_water = count; }
}

static __HIGH_CODE void record_line_status(uint8_t status)
{
    if(status & RB_LSR_OVER_ERR) { ++counters.overrun_errors; }
    if(status & RB_LSR_FRAME_ERR) { ++counters.frame_errors; }
    if(status & RB_LSR_PAR_ERR) { ++counters.parity_errors; }
    if(status & RB_LSR_BREAK_ERR) { ++counters.break_errors; }
}

static __HIGH_CODE void drain_rx_fifo(void)
{
    /* RF session reset may discard the queues from a higher-priority IRQ.
     * Keep each bounded FIFO transfer atomic with respect to that reset. */
    uint32_t saved = irq_save();
    /* Bound each pass. A later pending IRQ handles bytes arriving meanwhile. */
    uint8_t available = R8_UART_RFC;
    if(available > UART_FIFO_SIZE) { available = UART_FIFO_SIZE; }
    while(available-- != 0U)
    {
        uint8_t value = R8_UART_RBR;
        ++counters.rx_bytes;
        if(!ring_push(&rx_ring, value))
        {
            ++counters.rx_dropped;
#if P2_DIAG_BUTTON
            radio_p2_diag_rx_overflow(timebase_now_ms());
#endif
        }
    }
    update_rx_high_water();
    irq_restore(saved);
}

static __HIGH_CODE void fill_tx_fifo(void)
{
    uint32_t saved = irq_save();
    uint8_t used = R8_UART_TFC;
    uint8_t slots = used <= UART_FIFO_SIZE ? (uint8_t)(UART_FIFO_SIZE - used) : (uint8_t)0;
    uint8_t value;
    while(slots-- != 0U && ring_pop(&tx_ring, &value))
    {
        R8_UART_THR = value;
        ++counters.tx_bytes;
    }
    if(ring_count(&tx_ring) == 0U)
    {
        R8_UART_IER &= (uint8_t)~RB_IER_THR_EMPTY;
    }
    /* Also protects the empty-check/disable pair from an RF producer kick. */
    irq_restore(saved);
}

void uart_port_init(void)
{
    PFIC_DisableIRQ(UART_IRQn);
    (void)ring_init(&rx_ring, rx_storage, sizeof(rx_storage));
    (void)ring_init(&tx_ring, tx_storage, sizeof(tx_storage));
    UART_DefInit();
    UART_BaudRateCfg(BOARD_UART_BAUD);
#if APP_PROFILE == 2 || APP_PROFILE == 3
    /* Prefer the slightly faster divisor at the fixed 100MHz clock. Nearest
     * rounding gives 114679baud (109), slower than a continuously fed host.
     * Divisor108 gives 115741baud (+0.47%), preventing steady queue drift. */
    R16_UART_DL = (uint16_t)(GetSysClock() / 8U / BOARD_UART_BAUD);
    UART_ByteTrigCfg(UART_1BYTE_TRIG);
#else
    UART_ByteTrigCfg(UART_4BYTE_TRIG);
#endif
    /* FIFO clear bits are not declared by this SDK; drain stale input instead. */
    while(R8_UART_RFC != 0U) { (void)R8_UART_RBR; }
    (void)R8_UART_LSR;
    UART_INTCfg(ENABLE, RB_IER_RECV_RDY | RB_IER_LINE_STAT);
    PFIC_SetPriority(UART_IRQn, 0x80);
    PFIC_ClearPendingIRQ(UART_IRQn);
    PFIC_EnableIRQ(UART_IRQn);
}

#if APP_PROFILE == 3
#define UART_INACTIVE_CODE
#else
#define UART_INACTIVE_CODE APP_RAM_CODE
#endif
UART_INACTIVE_CODE bool uart_port_read(uint8_t *value) { return ring_pop(&rx_ring, value); }
APP_RAM_CODE uint16_t uart_port_rx_count(void) { return ring_count(&rx_ring); }
APP_RAM_CODE uint16_t uart_port_tx_free(void) { return ring_free(&tx_ring); }

APP_RAM_CODE void uart_port_tx_service(void)
{
    /* These are only hints: an IRQ may change the queue/FIFO before entry.
     * fill_tx_fifo samples both again with IRQs saved and moves at most 8B. */
    if(ring_count(&tx_ring) != 0U && R8_UART_TFC < UART_FIFO_SIZE)
    {
        fill_tx_fifo();
    }
}

APP_RAM_CODE bool uart_port_write(const uint8_t *data, uint16_t length)
{
    uint32_t saved;
    uint16_t i;
    uint16_t count;
    if(data == 0 && length != 0U) { return false; }
    /* TX has one logical producer, serialized between main and RF callbacks.
     * Preserve the caller's IRQ state around enqueue, IRQ enable and kick. */
    saved = irq_save();
    if(ring_free(&tx_ring) < length)
    {
        ++counters.tx_rejected;
        irq_restore(saved);
        return false;
    }
    for(i = 0U; i < length; ++i) { (void)ring_push(&tx_ring, data[i]); }
    count = ring_count(&tx_ring);
    if(count > counters.tx_high_water) { counters.tx_high_water = count; }
    if(count != 0U)
    {
        R8_UART_IER |= RB_IER_THR_EMPTY;
        PFIC_SetPendingIRQ(UART_IRQn);
    }
    irq_restore(saved);
    return true;
}

UART_INACTIVE_CODE void uart_port_snapshot(uart_stats_t *stats)
{
    uint32_t saved = irq_save();
    *stats = counters;
    irq_restore(saved);
}

#if P2_DIAG_BUTTON
APP_RAM_CODE uint32_t uart_port_rx_total(void) { return counters.rx_bytes; }
#endif

APP_RAM_CODE uint16_t uart_port_read_buffer(uint8_t *data, uint16_t maximum)
{
    uint16_t count = 0U;
    while(count < maximum && ring_pop(&rx_ring, &data[count])) { ++count; }
    return count;
}

APP_RAM_CODE void uart_port_discard_queues(void)
{
    uint32_t saved = irq_save();
    counters.rx_dropped += ring_count(&rx_ring);
    rx_ring.tail = rx_ring.head;
    tx_ring.head = tx_ring.tail;
    R8_UART_IER &= (uint8_t)~RB_IER_THR_EMPTY;
    irq_restore(saved);
    /* Already-shifting hardware bytes cannot be recalled after a new session. */
}

#if APP_PROFILE == 3
/* P3 callers must finish radio_p3_stop() in RAM before this Flash boundary. */
void uart_port_p3_pause(void)
{
    uint8_t remaining = UART_FIFO_SIZE;
    PFIC_DisableIRQ(UART_IRQn);
    R8_UART_IER = 0U;
    uart_port_discard_queues();
    while(remaining-- != 0U && R8_UART_RFC != 0U) { (void)R8_UART_RBR; }
    PFIC_ClearPendingIRQ(UART_IRQn);
}

/* RF stopped, UART paused: RX memory holds the control state; the linker
 * overlays TX storage with the mutually exclusive control/Flash RAM code. */
void *uart_port_p3_workspace(void) { return rx_storage; }
#endif

__INTERRUPT __HIGH_CODE void UART_IRQHandler(void)
{
    uint8_t passes;
    for(passes = 0U; passes < 8U; ++passes)
    {
        uint8_t cause = UART_GetITFlag();
        if(cause == UART_II_LINE_STAT)
        {
            record_line_status(R8_UART_LSR);
            drain_rx_fifo();
        }
        else if(cause == UART_II_RECV_RDY || cause == UART_II_RECV_TOUT)
        {
            record_line_status(R8_UART_LSR);
            drain_rx_fifo();
        }
        else if(cause == UART_II_THR_EMPTY)
        {
            fill_tx_fifo();
        }
        else
        {
            /* Includes software kick when THRE is below its hardware trigger. */
            if((R8_UART_IER & RB_IER_THR_EMPTY) != 0U) { fill_tx_fifo(); }
            break;
        }
    }
}
