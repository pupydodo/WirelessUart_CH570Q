#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H

#include <stdint.h>

#ifndef APP_PROFILE
#define APP_PROFILE 0
#endif
#ifndef P1_ROLE_TX
#define P1_ROLE_TX 1
#endif
#ifndef P1_ACK_ENABLED
#define P1_ACK_ENABLED 1
#endif
#ifndef P1_RF_CHANNEL
#define P1_RF_CHANNEL 16
#endif
#ifndef BOARD_HSE_CAP
/* -1 preserves the boot loader's crystal capacitance setting. */
#define BOARD_HSE_CAP (-1)
#endif
#ifndef P2_ROLE_MASTER
#define P2_ROLE_MASTER 1
#endif
#ifndef P2_RF_CHANNEL
#define P2_RF_CHANNEL 16
#endif
#ifndef P2_DIAG_BUTTON
/* Dedicated bench builds only: freeze and dump after a 1s button hold. */
#define P2_DIAG_BUTTON 0
#endif
#ifndef P2_SWD_BENCH
#define P2_SWD_BENCH 0
#endif
#ifndef P3_SWD_BENCH
/* P3 RF/Flash bench keeps PA0/PA1 available to WCH-LinkE. */
#define P3_SWD_BENCH 0
#endif
#ifndef P2_RF_TX_SETTLE_US
#define P2_RF_TX_SETTLE_US 80U
#endif
#ifndef P2_RF_PHY_PROPERTY
#define P2_RF_PHY_PROPERTY PHY_MODE_PHY_1M
#endif
#ifndef BOARD_RELEASE_DEBUG_PINS
/* Serial ISP is used; release the runtime two-wire debug GPIO function. */
#define BOARD_RELEASE_DEBUG_PINS 1
#endif

#if APP_PROFILE != 0 && APP_PROFILE != 1 && APP_PROFILE != 2 && APP_PROFILE != 3
#error Unsupported APP_PROFILE
#endif
#if P2_RF_CHANNEL < 0 || P2_RF_CHANNEL > 39
#error P2_RF_CHANNEL must be a BLE logical channel in 0..39
#endif
#if P2_DIAG_BUTTON != 0 && P2_DIAG_BUTTON != 1
#error P2_DIAG_BUTTON must be 0 or 1
#endif
#if P3_SWD_BENCH != 0 && P3_SWD_BENCH != 1
#error P3_SWD_BENCH must be 0 or 1
#endif
#if P1_RF_CHANNEL < 0 || P1_RF_CHANNEL > 39
#error P1_RF_CHANNEL must be a BLE logical channel in 0..39
#endif
#if BOARD_HSE_CAP < -1 || BOARD_HSE_CAP > 7
#error BOARD_HSE_CAP must be -1 or a WCH HSECap enum value in 0..7
#endif

#define BOARD_SYS_CLOCK_HZ 100000000UL
#define BOARD_UART_BAUD 115200UL
#define BOARD_UART_RX_PIN (1U << 0)
#define BOARD_UART_TX_PIN (1U << 1)
#define BOARD_BUTTON_PIN (1U << 2)
#define BOARD_LED_PIN (1U << 7)
#define BOARD_UART_BUFFER_SIZE 1024U
#define BOARD_BUTTON_DEBOUNCE_MS 20U
#define P1_PROBE_INTERVAL_MS 100U
#define P1_ACK_TIMEOUT_MS 5U
#define P1_TX_WATCHDOG_MS 20U
#define P1_MAX_RETRIES 3U
#define P1_RF_ACCESS_ADDRESS 0x71762345UL
#define P1_RF_CRC_INIT 0x555555UL
#define P1_RF_CRC_POLY 0x80032DUL
#define P1_RF_TX_SETTLE_US 80U
/* The supplied header advertises V1.2; its paired binary reports V1.2.0. */
#define P1_RF_LIBRARY_VERSION "CH57x_RF_BASIC_LIB_V1.2.0"

#define P2_RF_ACCESS_ADDRESS 0x5725A2D1UL
#define P2_ACK_TIMEOUT_MS 5U
#define P2_TX_WATCHDOG_MS 20U
#define P2_EXCHANGE_PERIOD_MS 1U

#if APP_PROFILE == 2 || APP_PROFILE == 3
#define APP_RAM_CODE __attribute__((section(".highcode")))
#else
#define APP_RAM_CODE
#endif

#endif
