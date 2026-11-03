#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>

#define BOARD_FAULT_CLOCK 1U
#define BOARD_FAULT_LED_RESET 2U

void board_init(void);
void board_led_set(bool on);
bool board_button_pressed(void);
uint32_t board_faults(void);
uint32_t board_clock_hz(void);
uint8_t board_reset_reason(void);
uint8_t board_hse_tune(void);
#if defined(APP_PROFILE) && APP_PROFILE == 3
/* Latched during board_init; releasing PA2 cannot leave maintenance mode.
 * Always false in P3_SWD_BENCH so PA2 can perform runtime pairing. */
bool board_p3_debug_boot(void);
#endif

#endif
