#include "CH57x_common.h"
#include "board.h"
#include "board_config.h"

static uint32_t faults;
static uint32_t clock_hz;
static uint8_t reset_reason;
static uint8_t hse_tune;
static bool led_available;
#if APP_PROFILE == 3
static bool debug_boot;

static void p3_keep_debug_pins(void)
{
    uint16_t mapping = R16_PIN_ALTERNATE_H;
    uint16_t tx = (mapping & RB_UART_TXD) >> 3U;
    uint16_t rx = mapping & RB_UART_RXD;
    /* This SDK has separate TX/RX selector fields, not RB_PIN_UART_TX_RX.
     * Remove only an existing PA0/PA1 selection; preserve unrelated muxes. */
    if(tx == UART_TX_REMAP_PA0 || tx == UART_TX_REMAP_PA1)
        mapping &= (uint16_t)~RB_UART_TXD;
    if(rx == UART_RX_REMAP_PA0 || rx == UART_RX_REMAP_PA1)
        mapping &= (uint16_t)~RB_UART_RXD;
    R16_PIN_ALTERNATE_H = mapping;
    R16_PIN_ALTERNATE = (R16_PIN_ALTERNATE & (uint16_t)~RB_PIN_USB_EN) | RB_PIN_DEBUG_EN;
    sys_safe_access_enable();
    R8_SLP_CLK_OFF2 &= (uint8_t)~RB_CLK_OFF_DEBUG;
    sys_safe_access_disable();
}
#endif

void board_init(void)
{
    uint8_t option_info;
    reset_reason = SYS_GetLastResetSta();
    /* Do not write ROM option bytes or change the ISP boot selection. */
    FlashLock();
#if APP_PROFILE == 3
    /* Sample once, before touching PA0/PA1. Holding PA2 during power-up is a
     * maintenance request, not an eight-second runtime pairing clear. */
    GPIOA_ModeCfg(BOARD_BUTTON_PIN, GPIO_ModeIN_PU);
    /* Let the internal pull-up settle before classifying a released pin.
     * RF is not initialized; exact microsecond accuracy is unnecessary. */
    mDelayuS(20U);
#if P3_SWD_BENCH
    /* In the SWD bench, PA2 remains a runtime pairing key. Never latch it
     * into the maintenance loop; the bench supplies the UART substitute. */
    debug_boot = false;
#else
    debug_boot = (R32_PA_PIN & BOARD_BUTTON_PIN) == 0U;
#endif
    if(debug_boot || P3_SWD_BENCH) { p3_keep_debug_pins(); }
    else
    {
#endif
#if BOARD_RELEASE_DEBUG_PINS
    R16_PIN_ALTERNATE &= (uint16_t)~RB_PIN_DEBUG_EN;
#endif
#if APP_PROFILE == 3
    }
#endif
#if BOARD_HSE_CAP >= 0
    HSECFG_Capacitance((HSECapTypeDef)BOARD_HSE_CAP);
#endif
    SetSysClock(CLK_SOURCE_HSE_PLL_100MHz);
    clock_hz = GetSysClock();
    hse_tune = R8_XT32M_TUNE;
    if(clock_hz != BOARD_SYS_CLOCK_HZ)
    {
        faults |= BOARD_FAULT_CLOCK;
    }

#if APP_PROFILE != 3
    GPIOA_ModeCfg(BOARD_BUTTON_PIN, GPIO_ModeIN_PU);
#endif
#if APP_PROFILE == 3
    if(!debug_boot && !P3_SWD_BENCH)
    {
#endif
    GPIOA_SetBits(BOARD_UART_TX_PIN);
    GPIOA_ModeCfg(BOARD_UART_TX_PIN, GPIO_ModeOut_PP_5mA);
    GPIOA_ModeCfg(BOARD_UART_RX_PIN, GPIO_ModeIN_PU);
    UART_Remap(ENABLE, UART_TX_REMAP_PA1, UART_RX_REMAP_PA0);
#if APP_PROFILE == 3
    }
#endif

    /* Reset-pin option bits are in CFG_INFO, not the ROM control/status alias. */
    option_info = R8_GLOB_CFG_INFO;
    led_available = !((option_info & RB_CFG_RESET_EN) &&
                      (option_info & RB_CFG_RST_PIN));
    if(led_available)
    {
        GPIOA_ResetBits(BOARD_LED_PIN);
        GPIOA_ModeCfg(BOARD_LED_PIN, GPIO_ModeOut_PP_5mA);
    }
    else
    {
        /* Driving an enabled active-low reset pin low would reset the MCU. */
        faults |= BOARD_FAULT_LED_RESET;
    }
}

APP_RAM_CODE void board_led_set(bool on)
{
    if(!led_available)
    {
        return;
    }
    if(on)
    {
        GPIOA_SetBits(BOARD_LED_PIN);
    }
    else
    {
        GPIOA_ResetBits(BOARD_LED_PIN);
    }
}

APP_RAM_CODE bool board_button_pressed(void)
{
    return (R32_PA_PIN & BOARD_BUTTON_PIN) == 0U;
}

uint32_t board_faults(void) { return faults; }
uint32_t board_clock_hz(void) { return clock_hz; }
uint8_t board_reset_reason(void) { return reset_reason; }
uint8_t board_hse_tune(void) { return hse_tune; }
#if APP_PROFILE == 3
bool board_p3_debug_boot(void) { return debug_boot; }
#endif
