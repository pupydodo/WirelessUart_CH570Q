#include "board_config.h"
#if P2_DIAG_BUTTON
#include "board.h"
#endif
#if APP_PROFILE == 2 || APP_PROFILE == 3
#include "CH57x_common.h"
#include "CH572rf.h"
#include "irq_guard.h"
#include "radio_p2.h"
#include "timebase.h"

enum { P2_RF_IDLE, P2_RF_LISTEN, P2_RF_TX, P2_RF_WAIT, P2_RF_RECOVER, P2_RF_ERROR };
static uint8_t rx_dma[264] __attribute__((aligned(4)));
static uint8_t tx_dma[2U + P2_LINK_MAX_FRAME] __attribute__((aligned(4)));
static rfipRx_t rx_params;
static rfipTx_t tx_params;
static p2_link_t link;
static volatile uint32_t state;
static volatile uint32_t response_deadline;
static volatile uint32_t tx_deadline;
static uint32_t next_exchange;
#if !P2_DIAG_BUTTON && APP_PROFILE != 3
static uint32_t next_snapshot;
#endif
#if P2_ROLE_MASTER || APP_PROFILE == 3
static uint32_t next_rf_recovery;
#endif
volatile p2_diagnostics_t g_p2_diagnostics;
#if APP_PROFILE == 3
static volatile uint32_t control_flags;
static volatile uint8_t control_mode;
#endif
#if P2_SWD_BENCH
volatile p2_swd_trace_t g_p2_swd_trace;

static __HIGH_CODE void swd_event(uint32_t event, uint8_t flags, uint8_t id)
{
    uint32_t index = g_p2_swd_trace.count++ & 7U;
    g_p2_swd_trace.recent[index].ticks = SysTick->CNTL;
    g_p2_swd_trace.recent[index].detail = event | (state << 8U) |
        ((uint32_t)flags << 16U) | ((uint32_t)id << 24U);
    g_p2_swd_trace.recent[index].sequences =
        (link.tx_seq & 0xFFFFU) | (link.rx_expected << 16U);
}

static __HIGH_CODE void swd_check_gap(uint32_t now)
{
    uint8_t i;
    if(g_p2_swd_trace.gap_ms != 0U || !link.ever_ready ||
       link.pending_length == 0U || (int32_t)(now - link.last_rx_ms) < 20)
    {
        return;
    }
    g_p2_swd_trace.gap_last_rx_ms = link.last_rx_ms;
    g_p2_swd_trace.gap_pending_since = link.pending_since;
    g_p2_swd_trace.gap_state = state;
    g_p2_swd_trace.gap_tx_seq = link.tx_seq;
    g_p2_swd_trace.gap_rx_expected = link.rx_expected;
    g_p2_swd_trace.gap_crc_errors = g_p2_diagnostics.crc_errors;
    g_p2_swd_trace.gap_event_count = g_p2_swd_trace.count;
    for(i = 0U; i < 8U; ++i)
    {
        g_p2_swd_trace.gap_events[i].ticks = g_p2_swd_trace.recent[i].ticks;
        g_p2_swd_trace.gap_events[i].detail = g_p2_swd_trace.recent[i].detail;
        g_p2_swd_trace.gap_events[i].sequences = g_p2_swd_trace.recent[i].sequences;
    }
    g_p2_swd_trace.gap_ms = now;
}
#endif

typedef char p2_dma_bound[(P2_LINK_MAX_FRAME + 4U < sizeof(rx_dma)) ? 1 : -1];
#if APP_PROFILE == 3
typedef char p3_diag_layout[(sizeof(p2_diagnostics_t) == 60U) ? 1 : -1];
#else
typedef char p2_diag_layout[(sizeof(p2_diagnostics_t) == (P2_DIAG_BUTTON ? 268U : 164U)) ? 1 : -1];
#endif

#if P2_DIAG_BUTTON
static uint32_t last_main_ticks;
extern uint8_t __stack_bottom;

void radio_p2_diag_stack_init(void)
{
    volatile uint8_t *byte = &__stack_bottom;
    uintptr_t sp = __get_SP();
    if(sp < (uintptr_t)byte + 32U) { return; }
    while((uintptr_t)byte < sp - 32U) { *byte++ = 0xA5U; }
}

/* The MMIO counter is readable in the application's execution mode. Avoid a
 * privileged mcycle CSR and keep the active-path sample itself in RAM. */
static inline __attribute__((always_inline)) uint32_t diag_ticks(void)
{
    return SysTick->CNTL;
}

static void diag_clock_init(void)
{
    uint32_t before;
    uint8_t i;
    PFIC_DisableIRQ(SysTick_IRQn);
    SysTick->CTLR = 0U;
    SysTick->SR = 0U;
    SysTick->CMP = UINT32_MAX;
    SysTick->CNTL = 0U;
    SysTick->CTLR = SysTick_CTLR_STE | SysTick_CTLR_STCLK;
    before = diag_ticks();
    for(i = 0U; i < 32U; ++i) { __asm__ volatile("nop"); }
    g_p2_diagnostics.tick_hz = diag_ticks() != before ? BOARD_SYS_CLOCK_HZ : 0U;
}

static __HIGH_CODE void diag_record(volatile uint32_t *record,
                                    const p2_link_t *context,
                                    uint8_t reason, uint32_t now)
{
    if(record[0] != 0U) { return; }
    record[1] = now;
    record[2] = context->last_rx_ms;
    record[3] = context->pending_since;
    record[4] = context->tx_seq;
    record[5] = context->rx_expected;
    record[6] = uart_port_rx_total();
    record[7] = (uint32_t)context->peer_credit | ((uint32_t)uart_port_rx_count() << 16U);
    record[8] = BOARD_UART_BUFFER_SIZE - uart_port_tx_free();
    record[9] = diag_ticks() - last_main_ticks;
    __asm__ volatile("" ::: "memory");
    record[0] = (uint32_t)reason | ((state & 0xFFU) << 8U) |
                ((uint32_t)context->state << 16U) | ((uint32_t)context->pending_length << 24U);
}

__HIGH_CODE void radio_p2_diag_rx_overflow(uint32_t now)
{
    diag_record(g_p2_diagnostics.first_rx_overflow, &link, 1U, now);
}

__HIGH_CODE void radio_p2_diag_link_fault(const p2_link_t *context, uint8_t reason, uint32_t now)
{
    /* The core invokes this hook only for an established active business
     * session. Keep its predicate there, before mutating the old state. */
    diag_record(g_p2_diagnostics.first_link_fault, context, reason, now);
}
#endif

static __HIGH_CODE uint16_t io_available(void *context)
{
    (void)context; return uart_port_rx_count();
}
static __HIGH_CODE uint16_t io_read(void *context, uint8_t *destination, uint16_t maximum)
{
    (void)context; return uart_port_read_buffer(destination, maximum);
}
static __HIGH_CODE uint16_t io_free(void *context)
{
    (void)context; return uart_port_tx_free();
}
static __HIGH_CODE bool io_write(void *context, const uint8_t *source, uint16_t length)
{
    (void)context; return uart_port_write(source, length);
}
static __HIGH_CODE void io_flush(void *context)
{
    (void)context; uart_port_discard_queues();
}

static __HIGH_CODE void p2_set_state(uint32_t value)
{
    state = value;
    g_p2_diagnostics.state = value;
}

static __HIGH_CODE void recover_later(void)
{
    next_exchange = timebase_now_ms() + 1U;
    p2_set_state(P2_RF_RECOVER);
}

static __HIGH_CODE bool p2_start_rx(uint32_t microseconds, uint32_t next_state)
{
#if APP_PROFILE == 3
    if(!link.master && microseconds == 0U) { microseconds = 20000U; }
#elif !P2_ROLE_MASTER
    /* Periodically rearm the slave listener through its existing timeout
     * callback. Preserve explicit windows and all master RX timing. */
    if(microseconds == 0U) { microseconds = 20000U; }
#endif
    rx_params.timeOut = microseconds * 2U;
    p2_set_state(next_state);
#if P2_SWD_BENCH
    swd_event(1U, 0U, 0U);
#endif
    if(RFIP_SetRx(&rx_params) != 0U)
    {
        ++g_p2_diagnostics.api_errors;
        recover_later();
        return false;
    }
    return true;
}

static __HIGH_CODE void response_timeout(uint32_t now)
{
    ++g_p2_diagnostics.timeouts;
    p2_link_note_timeout(&link, now);
    next_exchange = now + 1U;
    p2_set_state(P2_RF_IDLE);
}

#if P2_ROLE_MASTER || APP_PROFILE == 3
static __HIGH_CODE void rearm_response(uint32_t now)
{
    int32_t remaining = (int32_t)(response_deadline - now);
    if(remaining <= 0) { response_timeout(now); }
    else { (void)p2_start_rx((uint32_t)remaining * 1000U, P2_RF_WAIT); }
}
#endif

static __HIGH_CODE bool p2_start_tx(uint32_t now)
{
    uint16_t length = p2_link_make_frame(&link, tx_dma + 2U, P2_LINK_MAX_FRAME, now);
    if(length == 0U) { return false; }
    tx_dma[0] = 0x02U;
    tx_dma[1] = (uint8_t)length;
    tx_params.txDMA = (uint32_t)tx_dma;
    tx_params.waitTime = P2_RF_TX_SETTLE_US * 2U;
    tx_deadline = now + P2_TX_WATCHDOG_MS;
    p2_set_state(P2_RF_TX);
#if P2_SWD_BENCH
    swd_event(2U, 0U, 0U);
#endif
    if(RFIP_StartTx(&tx_params) != 0U)
    {
        ++g_p2_diagnostics.api_errors;
        recover_later();
        return false;
    }
    return true;
}

static __HIGH_CODE bool accept_dma(uint32_t now)
{
    uint8_t length;
#if APP_PROFILE != 3
    uint8_t i;
#endif
    __asm__ volatile("" ::: "memory");
    length = rx_dma[1];
    if(length < P2_LINK_HEADER_SIZE + 2U || length > P2_LINK_MAX_FRAME ||
       !p2_link_accept(&link, rx_dma + 2U, length, now))
    {
        ++g_p2_diagnostics.invalid_frames;
#if APP_PROFILE != 3
        g_p2_diagnostics.last_bad_length = length;
        for(i = 0U; i < sizeof(g_p2_diagnostics.last_bad_header); ++i)
        {
            g_p2_diagnostics.last_bad_header[i] = rx_dma[2U + i];
        }
#endif
        return false;
    }
    ++g_p2_diagnostics.rx_frames;
    g_p2_diagnostics.last_rx_ms = now;
    g_p2_diagnostics.last_rssi = (int8_t)rx_dma[(uint16_t)length + 4U];
    return true;
}

static __HIGH_CODE void p2_rf_callback(rfRole_States_t flags, uint8_t id)
{
    uint32_t previous = state;
    uint32_t now = timebase_now_ms();
#if APP_PROFILE == 3
    if(control_mode)
    {
        /* Leave the DMA untouched for the RAM control caller. No pairing
         * state machine, Flash access or storage operation runs in this ISR. */
        control_flags |= flags;
        return;
    }
#endif
#if P2_SWD_BENCH
    swd_event(3U, (uint8_t)flags, id);
    if(flags & RF_STATE_TIMEOUT)
    {
        if(id == 1U) { ++g_p2_swd_trace.timeout_before_aa; }
        else if(id == 2U) { ++g_p2_swd_trace.timeout_after_aa; }
        else if(id == 16U) { ++g_p2_swd_trace.timeout_tx; }
        else { ++g_p2_swd_trace.timeout_other; }
    }
#else
    (void)id;
#endif
    if(previous == P2_RF_TX)
    {
        if(flags & RF_STATE_TX_FINISH)
        {
            ++g_p2_diagnostics.tx_frames;
#if APP_PROFILE == 3
            if(link.master)
            {
                response_deadline = now + P2_ACK_TIMEOUT_MS;
                rearm_response(now);
            }
            else { (void)p2_start_rx(0U, P2_RF_LISTEN); }
#elif P2_ROLE_MASTER
            response_deadline = now + P2_ACK_TIMEOUT_MS;
            rearm_response(now);
#else
            (void)p2_start_rx(0U, P2_RF_LISTEN);
#endif
        }
        else if(flags & RF_STATE_TIMEOUT) { recover_later(); }
        return;
    }
    if(previous != P2_RF_WAIT && previous != P2_RF_LISTEN) { return; }
    if(flags & RF_STATE_RX)
    {
        if(accept_dma(now))
        {
#if APP_PROFILE == 3
            if(link.master) { p2_set_state(P2_RF_IDLE); }
            else if(!p2_start_tx(now) && state != P2_RF_RECOVER)
            {
                (void)p2_start_rx(0U, P2_RF_LISTEN);
            }
#elif P2_ROLE_MASTER
            p2_set_state(P2_RF_IDLE);
#else
            if(!p2_start_tx(now) && state != P2_RF_RECOVER)
            {
                (void)p2_start_rx(0U, P2_RF_LISTEN);
            }
#endif
            return;
        }
    }
    else if(flags & RF_STATE_RX_CRCERR) { ++g_p2_diagnostics.crc_errors; }
    else if(flags & RF_STATE_TIMEOUT)
    {
#if APP_PROFILE == 3
        if(link.master) { response_timeout(now); }
        else { (void)p2_start_rx(0U, P2_RF_LISTEN); }
#elif P2_ROLE_MASTER
        response_timeout(now);
#else
#if P2_DIAG_BUTTON
        ++g_p2_diagnostics.rx_window_timeouts;
#endif
        (void)p2_start_rx(0U, P2_RF_LISTEN);
#endif
        return;
    }
#if APP_PROFILE == 3
    if(link.master) { rearm_response(now); }
    else { (void)p2_start_rx(0U, P2_RF_LISTEN); }
#elif P2_ROLE_MASTER
    rearm_response(now);
#else
    (void)p2_start_rx(0U, P2_RF_LISTEN);
#endif
}

static bool p2_version_matches(void)
{
    const char expected[] = P1_RF_LIBRARY_VERSION;
    uint16_t i;
    for(i = 0U; i < sizeof(expected); ++i)
    {
        if((uint8_t)expected[i] != VER_RF_LIB[i]) { return false; }
    }
    return true;
}

#if APP_PROFILE == 2
bool radio_p2_init(void)
{
    rfRoleConfig_t config;
    p2_io_t io;
    uint32_t cycle;
    g_p2_diagnostics.magic = 0x50324449UL;
    g_p2_diagnostics.master = P2_ROLE_MASTER;
#if P2_SWD_BENCH
    g_p2_swd_trace.magic = 0x50325452UL;
#endif
#if P2_DIAG_BUTTON
    diag_clock_init();
#endif
    if(!p2_version_matches()) { p2_set_state(P2_RF_ERROR); return false; }
    /* Use the documented memory-mapped counter, not a privileged mcycle CSR. */
    cycle = SYS_GetSysTickCnt();
    io.context = 0;
    io.rx_available = io_available;
    io.rx_read = io_read;
    io.tx_free = io_free;
    io.tx_write = io_write;
    io.flush = io_flush;
    /* This is session freshness, not a cryptographic random source. The peer
     * also contributes a challenge and handles a repeated boot nonce. */
    if(!p2_link_init(&link, P2_ROLE_MASTER != 0,
                     cycle ^ R32_TMR_COUNT ^ 0x5702A55AUL, &io))
    {
        p2_set_state(P2_RF_ERROR); return false;
    }
    PFIC_DisableIRQ(BLEB_IRQn);
    PFIC_DisableIRQ(BLEL_IRQn);
    sys_safe_access_enable();
    R32_MISC_CTRL = (R32_MISC_CTRL & ~(0x3FUL << 24)) | (0x0EUL << 24);
    R32_MISC_CTRL = (R32_MISC_CTRL & ~(7UL << 6)) | (5UL << 6);
    sys_safe_access_disable();
    *((PUINT32V)0x4000C120) = 0x3FUL;
    config.rfProcessCB = p2_rf_callback;
    config.processMask = RF_STATE_RX | RF_STATE_RX_CRCERR | RF_STATE_TX_FINISH | RF_STATE_TIMEOUT;
    if(RFRole_BasicInit(&config) != 0U)
    {
        ++g_p2_diagnostics.api_errors; p2_set_state(P2_RF_ERROR); return false;
    }
    tx_params.accessAddress = P2_RF_ACCESS_ADDRESS;
    tx_params.crcInit = P1_RF_CRC_INIT;
    tx_params.crcPoly = P1_RF_CRC_POLY;
    tx_params.frequency = P2_RF_CHANNEL;
    tx_params.properties = P2_RF_PHY_PROPERTY;
    tx_params.txPowerVal = LL_TX_PWR_0_DBM;
    tx_params.waitTime = P2_RF_TX_SETTLE_US * 2U;
    rx_params.accessAddress = P2_RF_ACCESS_ADDRESS;
    rx_params.crcInit = P1_RF_CRC_INIT;
    rx_params.crcPoly = P1_RF_CRC_POLY;
    rx_params.frequency = P2_RF_CHANNEL;
    rx_params.properties = P2_RF_PHY_PROPERTY;
    rx_params.rxDMA = (uint32_t)rx_dma;
    rx_params.rxMaxLen = P2_LINK_MAX_FRAME;
    PFIC_ClearPendingIRQ(BLEB_IRQn);
    PFIC_ClearPendingIRQ(BLEL_IRQn);
    PFIC_SetPriority(BLEB_IRQn, 0U);
    PFIC_SetPriority(BLEL_IRQn, 0U);
    PFIC_EnableIRQ(BLEB_IRQn);
    PFIC_EnableIRQ(BLEL_IRQn);
    g_p2_diagnostics.initialized = 1U;
    next_exchange = timebase_now_ms() + 5U;
#if P2_ROLE_MASTER
    p2_set_state(P2_RF_IDLE);
#else
    (void)p2_start_rx(0U, P2_RF_LISTEN);
#endif
    return true;
}
#endif

#if APP_PROFILE == 3
static __HIGH_CODE void p3_rf_enable(void)
{
    PFIC_ClearPendingIRQ(BLEB_IRQn);
    PFIC_ClearPendingIRQ(BLEL_IRQn);
    PFIC_EnableIRQ(BLEB_IRQn);
    PFIC_EnableIRQ(BLEL_IRQn);
}

__HIGH_CODE void radio_p3_stop(void)
{
    uint32_t saved = irq_save();
    if(RFRole_Stop() != 0U)
    {
        /* Returning to a Flash caller without a confirmed RF stop would
         * violate the execution contract. Keep the fault inspectable in RAM. */
        ++g_p2_diagnostics.api_errors;
        p2_set_state(P2_RF_ERROR);
        PFIC_DisableIRQ(BLEB_IRQn);
        PFIC_DisableIRQ(BLEL_IRQn);
        for(;;) { __asm__ volatile("nop"); }
    }
    PFIC_DisableIRQ(BLEB_IRQn);
    PFIC_DisableIRQ(BLEL_IRQn);
    PFIC_ClearPendingIRQ(BLEB_IRQn);
    PFIC_ClearPendingIRQ(BLEL_IRQn);
    control_mode = 0U;
    p2_set_state(P2_RF_IDLE);
    irq_restore(saved);
}

bool radio_p3_init(void)
{
    rfRoleConfig_t config;
    PFIC_DisableIRQ(BLEB_IRQn);
    PFIC_DisableIRQ(BLEL_IRQn);
    g_p2_diagnostics.magic = 0x50335246UL;
    if(!p2_version_matches()) { p2_set_state(P2_RF_ERROR); return false; }
    /* P3 needs a free-running, memory-mapped timeout source while RAM control
     * exchanges are active; no SysTick interrupt or privileged CSR is used. */
    PFIC_DisableIRQ(SysTick_IRQn);
    SysTick->CTLR = 0U;
    SysTick->SR = 0U;
    SysTick->CMP = UINT32_MAX;
    SysTick->CNTL = 0U;
    SysTick->CTLR = SysTick_CTLR_STE | SysTick_CTLR_STCLK;
    sys_safe_access_enable();
    R32_MISC_CTRL = (R32_MISC_CTRL & ~(0x3FUL << 24)) | (0x0EUL << 24);
    R32_MISC_CTRL = (R32_MISC_CTRL & ~(7UL << 6)) | (5UL << 6);
    sys_safe_access_disable();
    *((PUINT32V)0x4000C120) = 0x3FUL;
    config.rfProcessCB = p2_rf_callback;
    config.processMask = RF_STATE_RX | RF_STATE_RX_CRCERR | RF_STATE_TX_FINISH | RF_STATE_TIMEOUT;
    if(RFRole_BasicInit(&config) != 0U)
    {
        ++g_p2_diagnostics.api_errors;
        p2_set_state(P2_RF_ERROR);
        return false;
    }
    tx_params.accessAddress = P3_DISCOVERY_ACCESS_ADDRESS;
    tx_params.crcInit = P1_RF_CRC_INIT;
    tx_params.crcPoly = P1_RF_CRC_POLY;
    tx_params.frequency = P3_DISCOVERY_CHANNEL;
    tx_params.properties = PHY_MODE_PHY_1M;
    tx_params.txPowerVal = LL_TX_PWR_0_DBM;
    tx_params.waitTime = P2_RF_TX_SETTLE_US * 2U;
    tx_params.txDMA = (uint32_t)tx_dma;
    rx_params.accessAddress = P3_DISCOVERY_ACCESS_ADDRESS;
    rx_params.crcInit = P1_RF_CRC_INIT;
    rx_params.crcPoly = P1_RF_CRC_POLY;
    rx_params.frequency = P3_DISCOVERY_CHANNEL;
    rx_params.properties = PHY_MODE_PHY_1M;
    rx_params.rxDMA = (uint32_t)rx_dma;
    rx_params.rxMaxLen = P2_LINK_MAX_FRAME;
    PFIC_SetPriority(BLEB_IRQn, 0U);
    PFIC_SetPriority(BLEL_IRQn, 0U);
    g_p2_diagnostics.initialized = 1U;
    radio_p3_stop();
    return true;
}

bool radio_p3_business_start_on_channel(const p3_binding_t *binding,
                                       uint32_t nonce, uint8_t channel)
{
    p2_io_t io;
    if(binding == 0 || binding->version != P3_BINDING_VERSION || binding->reserved != 0U ||
       binding->master > 1U || binding->channel > 39U || !p3_business_channel_valid(channel) ||
       binding->access_address == 0U || binding->access_address == UINT32_MAX ||
       binding->access_address == P3_DISCOVERY_ACCESS_ADDRESS ||
       (binding->pair_low | binding->pair_high) == 0U || !g_p2_diagnostics.initialized)
    {
        return false;
    }
    io.context = 0;
    io.rx_available = io_available;
    io.rx_read = io_read;
    io.tx_free = io_free;
    io.tx_write = io_write;
    io.flush = io_flush;
    if(!p2_link_init(&link, binding->master != 0U, nonce, &io) ||
       !p2_link_bind(&link, binding->pair_low, binding->pair_high))
    {
        return false;
    }
    g_p2_diagnostics.master = binding->master;
    g_p2_diagnostics.connected = 0U;
    g_p2_diagnostics.last_rx_ms = 0U;
    tx_params.accessAddress = binding->access_address;
    rx_params.accessAddress = binding->access_address;
    tx_params.frequency = channel;
    rx_params.frequency = channel;
    next_exchange = timebase_now_ms() + 5U;
    next_rf_recovery = 0U;
    return true;
}

bool radio_p3_business_start(const p3_binding_t *binding, uint32_t nonce)
{
    return binding != 0 && radio_p3_business_start_on_channel(binding, nonce,
        p3_business_channel_from_index((uint8_t)(
            (binding->pair_low ^ binding->pair_high) % P3_BUSINESS_CHANNEL_COUNT)));
}

uint8_t radio_p3_active_channel(void) { return tx_params.frequency; }

__HIGH_CODE void radio_p3_business_run_begin(void)
{
    control_mode = 0U;
    p3_rf_enable();
    if(link.master) { p2_set_state(P2_RF_IDLE); }
    else { (void)p2_start_rx(0U, P2_RF_LISTEN); }
}

extern uint8_t __p3_control_start;
extern uint8_t __p3_control_end;
extern const uint8_t __p3_control_lma;

void radio_p3_control_prepare(void)
{
    volatile uint8_t *to = &__p3_control_start;
    const uint8_t *from = &__p3_control_lma;
    while(to < &__p3_control_end) { *to++ = *from++; }
    __asm__ volatile("fence.i" ::: "memory");
}

__attribute__((section(".p3_controlcode"), noinline, noclone))
void radio_p3_control_exchange(const uint8_t *tx, uint8_t tx_length,
                                           uint8_t *rx, uint8_t *rx_length,
                                           uint32_t listen_us, uint8_t control_channel)
{
    uint32_t before;
    uint32_t limit;
    uint8_t capacity;
    uint16_t i;
    bool tx_ok = true;
    radio_p3_stop();
    if(rx_length == 0) { return; }
    capacity = *rx_length;
    *rx_length = 0U;
    if(!g_p2_diagnostics.initialized || tx_length > P2_LINK_MAX_FRAME ||
       (tx_length != 0U && tx == 0) || (capacity != 0U && rx == 0) ||
       (control_channel != 0U && control_channel != 19U && control_channel != 39U))
    {
        return;
    }
    if(listen_us > 20000U) { listen_us = 20000U; }
    tx_params.accessAddress = P3_DISCOVERY_ACCESS_ADDRESS;
    rx_params.accessAddress = P3_DISCOVERY_ACCESS_ADDRESS;
    tx_params.frequency = control_channel;
    rx_params.frequency = control_channel;
    control_mode = 1U;
    control_flags = 0U;
    if(tx_length != 0U)
    {
        tx_dma[0] = 0x02U;
        tx_dma[1] = tx_length;
        for(i = 0U; i < tx_length; ++i) { tx_dma[2U + i] = tx[i]; }
        tx_params.waitTime = P2_RF_TX_SETTLE_US * 2U;
        p3_rf_enable();
        before = SysTick->CNTL;
        if(RFIP_StartTx(&tx_params) != 0U) { tx_ok = false; }
        else
        {
            limit = P2_TX_WATCHDOG_MS * (BOARD_SYS_CLOCK_HZ / 1000U);
            while(control_flags == 0U && (uint32_t)(SysTick->CNTL - before) < limit)
            {
                __asm__ volatile("nop");
            }
            tx_ok = (control_flags & RF_STATE_TX_FINISH) != 0U;
        }
        radio_p3_stop();
        control_mode = 1U;
    }
    if(tx_ok && listen_us != 0U)
    {
        control_flags = 0U;
        rx_params.timeOut = listen_us * 2U;
        p3_rf_enable();
        before = SysTick->CNTL;
        if(RFIP_SetRx(&rx_params) == 0U)
        {
            limit = (listen_us + 1000U) * (BOARD_SYS_CLOCK_HZ / 1000000U);
            while(control_flags == 0U && (uint32_t)(SysTick->CNTL - before) < limit)
            {
                __asm__ volatile("nop");
            }
        }
        else { ++g_p2_diagnostics.api_errors; }
        radio_p3_stop();
        if((control_flags & RF_STATE_RX) != 0U)
        {
            uint8_t length = rx_dma[1];
            if(length != 0U && length <= P2_LINK_MAX_FRAME && length <= capacity)
            {
                for(i = 0U; i < length; ++i) { rx[i] = rx_dma[2U + i]; }
                *rx_length = length;
            }
        }
    }
    radio_p3_stop();
}
#endif

__HIGH_CODE void radio_p2_poll(void)
{
    uint32_t saved = irq_save();
#if P2_DIAG_BUTTON
    uint32_t before = diag_ticks();
    uint32_t gap = before - last_main_ticks;
    if(last_main_ticks != 0U && gap > g_p2_diagnostics.max_main_gap_ticks)
    {
        g_p2_diagnostics.max_main_gap_ticks = gap;
    }
    last_main_ticks = before;
#endif
    /* Sample after serialization: an RF IRQ may have just advanced the
     * protocol timestamps. A caller's earlier sample can precede them. */
    uint32_t now = timebase_now_ms();
#if P2_SWD_BENCH
    swd_check_gap(now);
#endif
    /* THRE fires only once the FIFO is empty. Keep it topped up before RF
     * work so a higher-priority callback cannot consume the last-byte margin. */
    uart_port_tx_service();
    if(!g_p2_diagnostics.initialized) { goto poll_done; }
    p2_link_tick(&link, now);
#if P2_ROLE_MASTER || APP_PROFILE == 3
    /* A bounded PHY recovery does not discard the protocol's pending DATA.
     * Leave one quiet millisecond and resume through the existing RECOVER
     * path on a later poll, never transmitting in this recovery iteration. */
    if(
#if APP_PROFILE == 3
       link.master &&
#endif
       g_p2_diagnostics.last_rx_ms != 0U &&
       (int32_t)(now - g_p2_diagnostics.last_rx_ms) >= 20 &&
       timebase_reached(now, next_rf_recovery))
    {
        (void)RFRole_Stop();
        ++g_p2_diagnostics.rf_recoveries;
        next_rf_recovery = now + 20U;
        recover_later();
        goto poll_done;
    }
#endif
    if(state == P2_RF_TX && timebase_reached(now, tx_deadline))
    {
        ++g_p2_diagnostics.tx_watchdogs;
        (void)RFRole_Stop(); recover_later();
    }
    if(state == P2_RF_WAIT && timebase_reached(now, response_deadline))
    {
        (void)RFRole_Stop(); response_timeout(now);
    }
    if(state == P2_RF_RECOVER && timebase_reached(now, next_exchange))
    {
        (void)RFRole_Stop();
#if APP_PROFILE == 3
        if(link.master) { p2_set_state(P2_RF_IDLE); }
        else { (void)p2_start_rx(0U, P2_RF_LISTEN); }
#elif P2_ROLE_MASTER
        p2_set_state(P2_RF_IDLE);
#else
        (void)p2_start_rx(0U, P2_RF_LISTEN);
#endif
    }
#if P2_ROLE_MASTER || APP_PROFILE == 3
    if(
#if APP_PROFILE == 3
       link.master &&
#endif
       state == P2_RF_IDLE && timebase_reached(now, next_exchange))
    {
        next_exchange = now + P2_EXCHANGE_PERIOD_MS;
        (void)p2_start_tx(now);
    }
#endif
#if !P2_DIAG_BUTTON && APP_PROFILE != 3
    if(timebase_reached(now, next_snapshot))
    {
        next_snapshot = now + 100U;
        g_p2_diagnostics.uptime_ms = now;
        g_p2_diagnostics.connected = p2_link_ready(&link) ? 1U : 0U;
        g_p2_diagnostics.link = link.stats;
        {
            uart_stats_t uart;
            uart_port_snapshot(&uart);
            g_p2_diagnostics.uart = uart;
        }
    }
#endif
poll_done:
    uart_port_tx_service();
    irq_restore(saved);
}

__HIGH_CODE bool radio_p2_connected(void) { return p2_link_ready(&link); }
__INTERRUPT __HIGH_CODE void LLE_IRQHandler(void)
{
#if P2_DIAG_BUTTON
    uint32_t before = diag_ticks();
    uint32_t elapsed;
#endif
    LLE_LibIRQHandler();
#if P2_DIAG_BUTTON
    elapsed = diag_ticks() - before;
    if(elapsed > g_p2_diagnostics.max_lle_ticks)
    {
        g_p2_diagnostics.max_lle_ticks = elapsed;
    }
#endif
}
__INTERRUPT __HIGH_CODE void BB_IRQHandler(void) { BB_LibIRQHandler(); }

#if P2_SWD_BENCH
void radio_p2_swd_freeze(void)
{
    uart_stats_t uart;
    volatile const uint8_t *byte = &__stack_bottom;
    uintptr_t sp;
    (void)irq_save();
    g_p2_diagnostics.uptime_ms = timebase_now_ms();
    g_p2_diagnostics.connected = p2_link_ready(&link) ? 1U : 0U;
    g_p2_diagnostics.link = link.stats;
    uart_port_snapshot(&uart);
    g_p2_diagnostics.uart = uart;
    sp = __get_SP();
    while((uintptr_t)byte < sp && *byte == 0xA5U) { ++byte; }
    g_p2_diagnostics.stack_unused_bytes = (uint32_t)((uintptr_t)byte - (uintptr_t)&__stack_bottom);
    (void)RFRole_Stop();
    PFIC_DisableIRQ(BLEB_IRQn);
    PFIC_DisableIRQ(BLEL_IRQn);
    PFIC_DisableIRQ(TMR_IRQn);
    PFIC_DisableIRQ(UART_IRQn);
}
#endif

#if P2_DIAG_BUTTON
void radio_p2_diag_dump_and_halt(void)
{
    uint8_t frame[8U + sizeof(p2_diagnostics_t) + 2U];
    uart_stats_t uart;
    uint16_t i;
    uint16_t crc;
    bool led = false;

    /* Freeze the business counters before stopping RF or sending diagnostics.
     * This terminal branch deliberately does not restore any interrupt. */
    (void)irq_save();
    g_p2_diagnostics.uptime_ms = timebase_now_ms();
    g_p2_diagnostics.connected = p2_link_ready(&link) ? 1U : 0U;
    g_p2_diagnostics.link = link.stats;
    uart_port_snapshot(&uart);
    g_p2_diagnostics.uart = uart;
    (void)RFRole_Stop();
    PFIC_DisableIRQ(BLEB_IRQn);
    PFIC_DisableIRQ(BLEL_IRQn);
    PFIC_DisableIRQ(TMR_IRQn);
    PFIC_DisableIRQ(UART_IRQn);

    {
        volatile const uint8_t *byte = &__stack_bottom;
        uintptr_t sp = __get_SP();
        /* Clamp at the current allocated frame even if a byte in it has not
         * yet been written. This includes the export frame conservatively. */
        while((uintptr_t)byte < sp && *byte == 0xA5U) { ++byte; }
        g_p2_diagnostics.stack_unused_bytes = (uint32_t)((uintptr_t)byte - (uintptr_t)&__stack_bottom);
    }

    frame[0] = 'P'; frame[1] = '2'; frame[2] = 'D'; frame[3] = '3';
    frame[4] = 4U; frame[5] = 0U;
    frame[6] = (uint8_t)sizeof(p2_diagnostics_t);
    frame[7] = (uint8_t)(sizeof(p2_diagnostics_t) >> 8U);
    for(i = 0U; i < sizeof(p2_diagnostics_t); ++i)
    {
        frame[8U + i] = ((volatile const uint8_t *)&g_p2_diagnostics)[i];
    }
    crc = p2_link_crc16(frame, (uint16_t)(sizeof(frame) - 2U));
    frame[sizeof(frame) - 2U] = (uint8_t)crc;
    frame[sizeof(frame) - 1U] = (uint8_t)(crc >> 8U);

    for(;;)
    {
        uint32_t before;
        /* Any bytes already in the hardware FIFO precede the magic. Do not
         * drain the software queue: it belongs to the frozen business state. */
        while(R8_UART_TFC != 0U) { }
        for(i = 0U; i < sizeof(frame); ++i)
        {
            while(R8_UART_TFC >= UART_FIFO_SIZE) { }
            R8_UART_THR = frame[i];
        }
        led = !led;
        board_led_set(led);
        before = diag_ticks();
        if(g_p2_diagnostics.tick_hz != 0U)
        {
            while((uint32_t)(diag_ticks() - before) < g_p2_diagnostics.tick_hz / 2U) { }
        }
        else
        {
            /* A failed counter check must not prevent the first/next dump. */
            mDelaymS(500U);
        }
    }
}
#endif
#endif
