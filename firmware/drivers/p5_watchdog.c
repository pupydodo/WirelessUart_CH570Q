#include "board_config.h"
#if APP_PROFILE == 3
#include "CH57x_common.h"
#include "board.h"
#include "p5_watchdog.h"

volatile p5_watchdog_diagnostics_t g_p5_watchdog;
typedef char p5_watchdog_layout[(sizeof(g_p5_watchdog) == 16U) ? 1 : -1];

bool p5_watchdog_init(void)
{
    /* CH572/CH570 datasheet chapter13: LSI24..42kHz, PR32/RLR4095
     * gives approximately3.12..5.46s. 4.096s is nominal, not measured.
     * STOP_EN freezes only an intentional debugger halt, not a CPU loop.
     * Software start resets disabled, preserving the PA2 maintenance boot. */
    const uint32_t mask = 0xA0007FFFUL; /* EN, STOP_EN, PR, RLR; not count/PVU. */
    const uint32_t expected = 0xA0003FFFUL;
    g_p5_watchdog.magic = P5_WATCHDOG_MAGIC;
    g_p5_watchdog.reset_reason = board_reset_reason();
    g_p5_watchdog.flags = 0U;
    g_p5_watchdog.feeds = 0U;
    LClk_Cfg(ENABLE);
    IWDG_KR_Set(KEY_UNPROTECT);
    if(IWDG_FollowCoreStop(ENABLE) == 0U &&
       IWDG_Enable(IWDG_PR_32, 4095U) == 0U)
    {
        /* The SDK does not document a reliable PVU wait polarity. Verify
         * relevant readback fields with a bounded delay instead. */
        for(uint16_t attempt = 0U; attempt < 2000U; ++attempt)
        {
            if((R32_IWDG_CFG & mask) == expected)
            {
                g_p5_watchdog.flags = P5_WATCHDOG_RUNNING;
                p5_watchdog_feed();
                return true;
            }
            mDelayuS(1U);
        }
    }
    g_p5_watchdog.flags = P5_WATCHDOG_INIT_FAILED;
    return false;
}

__HIGH_CODE void p5_watchdog_feed(void)
{
    /* SDK IWDG_Feed() is Flash code. Keep this complete active-RF closure
     * in permanent RAM: ordinary write-only KR register, no SAM sequence. */
    R32_IWDG_KR = KEY_RELOADING_COUNT;
    ++g_p5_watchdog.feeds;
}
#endif
