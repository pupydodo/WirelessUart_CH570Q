#ifndef FW_CONFIG_STORE_H
#define FW_CONFIG_STORE_H

#include <stdbool.h>
#include <stdint.h>
#include "p3_binding.h"

#define CONFIG_STORE_PAGE_A 0x0003A000UL
#define CONFIG_STORE_PAGE_B 0x0003B000UL
#define CONFIG_STORE_PAGE_SIZE 4096U
#define CONFIG_STORE_RECORD_SIZE 68U

/* Call only with RF stopped and the business UART paused. All callbacks are
 * synchronous. program() receives a four-byte aligned RAM source and all
 * offsets/lengths passed by this module are multiples of four. */
typedef struct {
    void *context;
    bool (*read)(void *context, uint32_t address, void *dst, uint16_t length);
    bool (*erase)(void *context, uint32_t page_address);
    bool (*program)(void *context, uint32_t address, const void *src,
                    uint16_t length);
    /* Logical DWORD read after erase. Zero preserves the legacy 0xFFFFFFFF
     * default. Program/retry legality belongs to the target adapter; logical
     * readback need not expose the underlying physical NOR bit transitions. */
    uint32_t erased_word;
} config_store_io_t;

typedef struct {
    bool has_active;       /* Includes an active empty-binding tombstone. */
    bool active_bound;
    bool has_pending;      /* Only a generation newer than the active one. */
    bool pending_bound;
    uint8_t active_page;
    uint8_t pending_page;
    uint32_t active_generation;
    uint32_t pending_generation;
    p3_binding_t active;
    p3_binding_t pending;
} config_store_view_t;

/* Invalid/torn pages are ignored. I/O failure, a sealed incompatible record,
 * or ambiguous generations return false; do not open a link on failure. */
bool config_store_scan(const config_store_io_t *io, config_store_view_t *view);
bool config_store_stage(const config_store_io_t *io,
                        const p3_binding_t *binding, uint32_t *generation);
bool config_store_activate(const config_store_io_t *io, uint32_t generation);
bool config_store_discard_pending(const config_store_io_t *io,
                                  uint32_t generation);
/* Explicit user recovery: erase A and B and verify their 68-byte record areas.
 * Never parses damaged records or programs an activation word. An interrupted
 * clear can leave old data; repeat clear after power returns. Legacy sealed
 * empty/tombstone records remain readable but new clear creates no tombstone. */
bool config_store_clear(const config_store_io_t *io);

#endif
