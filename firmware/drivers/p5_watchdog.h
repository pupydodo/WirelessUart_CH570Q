#ifndef FW_P5_WATCHDOG_H
#define FW_P5_WATCHDOG_H

#include <stdbool.h>
#include <stdint.h>

#define P5_WATCHDOG_MAGIC 0x50355744UL
#define P5_WATCHDOG_RUNNING 1U
#define P5_WATCHDOG_INIT_FAILED 2U

/* Fixed 16B debugger-only diagnostics. No bytes are sent to the UART. */
typedef struct {
    uint32_t magic;
    uint32_t reset_reason;
    uint32_t flags;
    uint32_t feeds;
} p5_watchdog_diagnostics_t;

extern volatile p5_watchdog_diagnostics_t g_p5_watchdog;

/* RF stopped. Software start only; never changes persistent option bytes. */
bool p5_watchdog_init(void);
/* Main-context RAM path, called only after successful init. No ISR feeds. */
void p5_watchdog_feed(void);

#endif
