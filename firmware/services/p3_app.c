#include "board_config.h"
#if APP_PROFILE == 3
#include "CH57x_common.h"
#include "board.h"
#include "config_store.h"
#include "p3_app.h"
#include "p3_button.h"
#include "p3_flash.h"
#include "p3_pairing.h"
#include "p5_watchdog.h"
#include "radio_p2.h"
#include "timebase.h"
#include "uart_port.h"
#include <string.h>
#if P3_SWD_BENCH
#include "bench_port.h"
/* SWD-only event injection. 1/2 are debounced PA2 release actions; 3 stalls
 * the main context without feeding, while normal interrupts still run. This is
 * never decoded from UART data and is absent from the business image. */
volatile uint32_t g_p3_swd_action;
/* SWD fixture only: low bits disable control attempts on39/19/0 respectively.
 * Bit31 and bits8..15 report the last accepted physical control channel.
 * Normal UART firmware has neither this object nor the disabled-path hook. */
volatile uint32_t g_p3_rendezvous_test;
static __HIGH_CODE uint8_t swd_action(uint8_t physical)
{
    uint32_t request = g_p3_swd_action;
    if(request != 0U)
    {
        g_p3_swd_action = 0U;
        if(request == 3U)
        {
            for(;;) { __asm__ volatile("nop"); }
        }
        if(request <= P3_BUTTON_CLEAR) { return (uint8_t)request; }
    }
    return physical;
}
#endif

enum { APP_UNBOUND, APP_RECONNECT, APP_PAIRING, APP_BUSINESS, APP_FAILURE };
enum { BUSINESS_RECONNECT = 3U };
typedef struct {
    config_store_io_t io;
    config_store_view_t saved;
    p3_pairing_t pairing;
    p3_rendezvous_t rendezvous;
    uint32_t generation;
    uint32_t ready_since;
    uint32_t failure_until;
    uint8_t uid[P3_UID_SIZE];
    uint8_t tx[P3_PAIR_FRAME_SIZE];
    uint8_t rx[P3_PAIR_FRAME_SIZE];
} p3_workspace_t;

#if P3_SWD_BENCH
typedef char p3_workspace_fits[(sizeof(p3_workspace_t) <= P3_BENCH_WORKSPACE_SIZE) ? 1 : -1];
#else
typedef char p3_workspace_fits[(sizeof(p3_workspace_t) <= BOARD_UART_BUFFER_SIZE) ? 1 : -1];
#endif
/* Main/control diagnostics only; never interleave them with transparent UART. */
volatile struct {
    uint32_t phase;
    uint32_t failure;
    uint32_t generation;
    uint32_t reconnects;
} g_p3_status;
static volatile bool flash_safe;
static p3_button_t button;
static uint32_t nonce_state;
/* RAM-only candidate rotation. Binding/home channel and Flash generation do
 * not change when a business link fails. The saved master selects the channel;
 * the slave follows its fresh, identity-checked proposal. */
static uint8_t channel_attempt;

static void prepare_store(void)
{
    /* Callers are in Flash only after the RAM adapter has confirmed Stop. */
    flash_safe = true;
    p3_flash_prepare();
}

static uint32_t fresh_nonce(const uint8_t uid[P3_UID_SIZE])
{
    uint8_t i;
    uint32_t value = nonce_state ^ R32_RTC_CNT_LSI ^ R32_TMR_COUNT ^ timebase_now_ms();
    /* Bounded asynchronous LSI/system-clock phase sampling, mixed with UID.
     * It supplies scheduling/challenge variation, not cryptographic entropy.
     * If LSI is disabled, every edge wait is still bounded. No option writes. */
    for(i = 0U; i < 32U; ++i)
    {
        uint16_t attempts = 0U;
        uint8_t pin = R8_LSI_CONFIG & RB_LSI_CLK_PIN;
        while((R8_LSI_CONFIG & RB_LSI_CLK_PIN) == pin && attempts < 4096U) { ++attempts; }
        value ^= R32_TMR_COUNT + ((uint32_t)attempts << (i & 15U)) + uid[i & 7U];
        value ^= value << 13U; value ^= value >> 17U; value ^= value << 5U;
    }
    nonce_state = value == 0U ? 0x59C3D47BUL : value;
    return nonce_state;
}

static bool load_saved(p3_workspace_t *work)
{
    memset(work, 0, sizeof(*work));
    p3_flash_io_init(&work->io, &flash_safe);
    prepare_store();
    if(!p3_flash_read_uid(work->uid) || !config_store_scan(&work->io, &work->saved))
    {
        g_p3_status.failure = P3_PAIR_FAIL_STORE;
        g_p3_status.phase = APP_FAILURE;
        return false;
    }
    p3_pairing_init(&work->pairing, work->uid, fresh_nonce(work->uid));
    return true;
}

static void resume_saved(p3_workspace_t *work, uint32_t now)
{
    const p3_binding_t *binding = NULL;
    bool active = false;
    work->ready_since = 0U;
    p3_rendezvous_init(&work->rendezvous, now);
    if(work->saved.has_pending && work->saved.pending_bound)
    {
        binding = &work->saved.pending;
        work->generation = work->saved.pending_generation;
    }
    else if(work->saved.has_active && work->saved.active_bound)
    {
        binding = &work->saved.active;
        work->generation = work->saved.active_generation;
        active = true;
    }
    if(binding != NULL)
    {
        if(!p3_pairing_resume(&work->pairing, binding, active, now, fresh_nonce(work->uid)))
        {
            g_p3_status.failure = P3_PAIR_FAIL_IDENTITY;
            g_p3_status.phase = APP_FAILURE;
            return;
        }
        p3_pairing_select_channel(&work->pairing, channel_attempt);
        g_p3_status.phase = APP_RECONNECT;
        g_p3_status.generation = work->generation;
    }
    else
    {
        p3_pairing_init(&work->pairing, work->uid, fresh_nonce(work->uid));
        work->generation = 0U;
        g_p3_status.generation = 0U;
        g_p3_status.phase = APP_UNBOUND;
    }
}

static bool clear_saved(p3_workspace_t *work, uint32_t now)
{
    /* This recovery must remain reachable even when scan rejected the old
     * record. The user explicitly abandons both configuration copies. */
    prepare_store();
    if(!config_store_clear(&work->io) || !load_saved(work))
    {
        g_p3_status.failure = P3_PAIR_FAIL_STORE;
        g_p3_status.phase = APP_FAILURE;
        return false;
    }
    g_p3_status.failure = 0U;
    channel_attempt = 0U;
    resume_saved(work, now);
    work->failure_until = now + 1000U;
    return true;
}

static void begin_pairing(p3_workspace_t *work, uint32_t now)
{
    p3_pairing_begin(&work->pairing, now, fresh_nonce(work->uid));
    p3_rendezvous_init(&work->rendezvous, now);
    channel_attempt = 0U;
    p3_pairing_select_channel(&work->pairing, channel_attempt);
    work->ready_since = 0U;
    work->failure_until = 0U;
    g_p3_status.failure = 0U;
    g_p3_status.phase = APP_PAIRING;
}

/* Once RF starts, all code until Stop/return stays in permanent RAM. The RX
 * workspace is now business input, and TX is data rather than overlay code. */
__HIGH_CODE uint8_t p3_business_run(void)
{
    uint32_t disconnected_at = timebase_now_ms();
    uint32_t next_ui = disconnected_at;
    radio_p3_business_run_begin();
    for(;;)
    {
        uint32_t now;
        uint8_t action = P3_BUTTON_NONE;
        radio_p2_poll();
        now = timebase_now_ms();
#if P3_SWD_BENCH
        if(!p3_bench_poll(now, radio_p2_connected()))
        {
            radio_p3_stop();
            PFIC_DisableIRQ(TMR_IRQn);
            board_led_set(g_rf_bench.reason == BENCH_PASS);
            /* Deliberate diagnostic terminal, not an injected main hang. */
            for(;;) { p5_watchdog_feed(); }
        }
#endif
        p5_watchdog_feed();
        if(radio_p2_connected()) { disconnected_at = now; }
        else if((uint32_t)(now - disconnected_at) >= 1500U
#if P3_SWD_BENCH
                && g_p3_bench_command == 0U
#endif
               ) { action = BUSINESS_RECONNECT; }
        if(timebase_reached(now, next_ui))
        {
            uint8_t key = p3_button_poll(&button, board_button_pressed(), now);
#if P3_SWD_BENCH
            key = swd_action(key);
#endif
            next_ui = now + 5U;
            if(key != P3_BUTTON_NONE) { action = key; }
            board_led_set(radio_p2_connected() || ((now % 1000U) < 100U) ||
                          ((now % 1000U) >= 200U && (now % 1000U) < 300U));
        }
        if(action != P3_BUTTON_NONE)
        {
            radio_p3_stop();
            uart_port_p3_pause();
            return action;
        }
    }
}

static bool save_action(p3_workspace_t *work, uint32_t now)
{
    uint8_t action = p3_pairing_action(&work->pairing);
    bool ok;
    if(action == P3_PAIR_STORE_NONE) { return true; }
    prepare_store();
    if(action == P3_PAIR_STORE_PENDING)
    {
        ok = config_store_stage(&work->io, &work->pairing.binding, &work->generation);
    }
    else { ok = config_store_activate(&work->io, work->generation); }
    (void)p3_pairing_store_result(&work->pairing, action, ok, now);
    if(ok) { ok = config_store_scan(&work->io, &work->saved); }
    if(!ok)
    {
        g_p3_status.failure = P3_PAIR_FAIL_STORE;
        g_p3_status.phase = APP_FAILURE;
        return false;
    }
    g_p3_status.generation = work->generation;
    return true;
}

static void control_led(uint32_t now, uint32_t failure_until)
{
    uint32_t phase = g_p3_status.phase;
    uint32_t ms = now % 1000U;
    bool on;
    if(phase == APP_FAILURE || (failure_until != 0U && !timebase_reached(now, failure_until)))
    {
        on = ms < 80U || (ms >= 160U && ms < 240U) || (ms >= 320U && ms < 400U);
    }
    else if(phase == APP_PAIRING) { on = (now % 200U) < 100U; }
    else if(phase == APP_RECONNECT) { on = ms < 100U || (ms >= 200U && ms < 300U); }
    else { on = ms < 500U; }
    board_led_set(on);
}

void p3_app_run(void)
{
    p3_workspace_t *work;
    bool valid;
    uart_port_p3_pause();
    work = uart_port_p3_workspace();
    if(!p5_watchdog_init())
    {
        g_p3_status.phase = APP_FAILURE;
        g_p3_status.failure = P3_APP_FAIL_WATCHDOG;
        for(;;) { control_led(timebase_now_ms(), 0U); }
    }
    valid = load_saved(work);
    if(!radio_p3_init())
    {
        g_p3_status.failure = P3_PAIR_FAIL_IDENTITY;
        g_p3_status.phase = APP_FAILURE;
        /* A configuration clear must never turn an RF-init failure into an
         * apparently valid session. Recovery here requires a clean restart. */
        for(;;) { control_led(timebase_now_ms(), 0U); }
    }
    if(valid) { resume_saved(work, timebase_now_ms()); }
    for(;;)
    {
        uint32_t now = timebase_now_ms();
        p5_watchdog_feed();
        uint8_t action = p3_button_poll(&button, board_button_pressed(), now);
#if P3_SWD_BENCH
        if(g_p3_flash_probe_request != 0U)
        {
            uint32_t request = g_p3_flash_probe_request;
            g_p3_flash_probe_request = 0U;
            if(request == 1U && valid && g_p3_status.phase == APP_UNBOUND &&
               !work->saved.has_active && !work->saved.has_pending)
            {
                /* A bounded diagnostic of reserved page B only. Remain in
                 * this stopped-RF phase for the debugger after cleanup.
                 * A clear tombstone is still an active record: erasing it
                 * could revive an older binding, so reject that state. */
                prepare_store();
                (void)p3_flash_probe_once();
                board_led_set(false);
                /* Keep this explicit SWD probe terminal available to read. */
                for(;;) { p5_watchdog_feed(); }
            }
        }
        action = swd_action(action);
#endif
        if(action == P3_BUTTON_CLEAR)
        {
            valid = clear_saved(work, now);
        }
        else if(action == P3_BUTTON_PAIR)
        {
            if(!valid) { valid = clear_saved(work, now); }
            if(valid) { begin_pairing(work, now); }
        }
        control_led(now, work->failure_until);
        if(!valid || g_p3_status.phase == APP_UNBOUND || g_p3_status.phase == APP_FAILURE) { continue; }
        if(work->failure_until != 0U)
        {
            if(!timebase_reached(now, work->failure_until)) { continue; }
            work->failure_until = 0U;
            valid = load_saved(work);
            if(valid) { resume_saved(work, now); }
            continue;
        }
        p3_pairing_tick(&work->pairing, now);
        if(p3_pairing_failure(&work->pairing) != 0U)
        {
            g_p3_status.failure = p3_pairing_failure(&work->pairing);
            if(g_p3_status.failure == P3_PAIR_FAIL_TIMEOUT && work->pairing.durable_pending)
            {
                /* The peer may already have committed. Preserve prepared
                 * state and recover it instead of silently rolling back. */
                prepare_store();
                valid = config_store_scan(&work->io, &work->saved);
                if(valid) { resume_saved(work, now); }
                else { g_p3_status.phase = APP_FAILURE; g_p3_status.failure = P3_PAIR_FAIL_STORE; }
                continue;
            }
            work->failure_until = now + 2000U;
            continue;
        }
        if(!save_action(work, now)) { valid = false; continue; }
        {
            uint8_t length = (uint8_t)p3_pairing_make_frame(&work->pairing, work->tx, sizeof(work->tx), now);
            uint8_t received = 0U;
            uint8_t control_channel = p3_rendezvous_channel(&work->rendezvous, timebase_now_ms());
            flash_safe = false;
#if P3_SWD_BENCH
            if((g_p3_rendezvous_test & (control_channel == 39U ? 1U :
                                      control_channel == 19U ? 2U : 4U)) == 0U)
#endif
            {
                received = sizeof(work->rx);
                radio_p3_control_prepare();
                radio_p3_control_exchange(work->tx, length, work->rx, &received, 12000U, control_channel);
            }
            if(received != 0U &&
               p3_pairing_accept(&work->pairing, work->rx, received, timebase_now_ms()))
            {
                /* Only a fully accepted peer frame pins this physical control
                 * channel. A failed rendezvous lease expires back to scanning. */
                (void)p3_rendezvous_lock(&work->rendezvous, control_channel, timebase_now_ms());
#if P3_SWD_BENCH
                g_p3_rendezvous_test = (g_p3_rendezvous_test & 7U) |
                    0x80000000UL | ((uint32_t)control_channel << 8U);
#endif
            }
        }
        if(p3_pairing_ready(&work->pairing))
        {
            now = timebase_now_ms();
            if(work->ready_since == 0U) { work->ready_since = now; }
            /* Repeat ACTIVE over several opportunities before leaving common
             * discovery. Lost final packets are recovered by the business
             * timeout returning both saved peers to directed RESUME. */
            if((uint32_t)(now - work->ready_since) >= 500U)
            {
                uint32_t nonce = fresh_nonce(work->uid);
                if(!radio_p3_business_start_on_channel(&work->pairing.binding, nonce,
                        p3_pairing_business_channel(&work->pairing)))
                {
                    g_p3_status.failure = P3_PAIR_FAIL_IDENTITY;
                    g_p3_status.phase = APP_FAILURE;
                    valid = false;
                    continue;
                }
                flash_safe = false;
#if P3_SWD_BENCH
                p3_bench_configure(work->pairing.binding.master != 0U);
#endif
                uart_port_init();
                g_p3_status.phase = APP_BUSINESS;
                action = p3_business_run();
                ++g_p3_status.reconnects;
                /* This is recovery through a new P2 session, not a seamless
                 * retune. UART is already paused and the workspace is free. */
                if(action == BUSINESS_RECONNECT)
                {
                    channel_attempt = (uint8_t)((channel_attempt + 1U) % P3_PAIR_CHANNEL_COUNT);
                }
                valid = load_saved(work);
                now = timebase_now_ms();
                if(action == P3_BUTTON_CLEAR) { valid = clear_saved(work, now); }
                else if(action == P3_BUTTON_PAIR)
                {
                    if(!valid) { valid = clear_saved(work, now); }
                    if(valid) { begin_pairing(work, now); }
                }
                else if(valid) { resume_saved(work, now); }
            }
        }
        else { work->ready_since = 0U; }
    }
}
#endif
