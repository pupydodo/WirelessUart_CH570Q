#ifndef FW_P3_FLASH_H
#define FW_P3_FLASH_H

#include <stdbool.h>
#include <stdint.h>
#include "config_store.h"

/* R5 single-word probes on both CH570Q boards observed this logical value
 * after erase, then correctly wrote/read a different DWORD and erased again. */
#define P3_FLASH_ERASED_WORD 0xF3F9BDA9UL

/* gate must outlive the adapter. The application may set it true only after
 * RF is completely stopped and the business UART is paused. Every callback,
 * including mapped reads, rejects a false/null gate. This does not stop RF. */
void p3_flash_io_init(config_store_io_t *io, const volatile bool *gate);

/* Restore the Flash SPI member of the UART-TX phase overlay. A false/null
 * safe gate leaves RAM untouched. Call after leaving a control-code phase
 * before any UID read, erase or program operation. */
void p3_flash_prepare(void);

/* Requires prior io_init and the safe gate. Uses the SDK MAC read sequence,
 * rejects blank identities, then appends the SDK's 16-bit MAC checksum. */
bool p3_flash_read_uid(uint8_t uid[P3_UID_SIZE]);

#if defined(P3_SWD_BENCH) && P3_SWD_BENCH
#define P3_FLASH_DIAG_MAGIC 0x50334631UL /* P3F1, layout version 1. */
#define P3_FLASH_DIAG_COMPLETE 0x0001FFFFUL
enum { P3_FLASH_DIAG_READ = 1U, P3_FLASH_DIAG_ERASE, P3_FLASH_DIAG_PROGRAM };
enum { P3_FLASH_DIAG_BUSY, P3_FLASH_DIAG_OK, P3_FLASH_DIAG_GUARD,
       P3_FLASH_DIAG_TRANSFER, P3_FLASH_DIAG_BIT_CONFLICT, P3_FLASH_DIAG_VERIFY };
typedef struct {
    uint32_t magic, sequence, address, flags, mapped_first, spi_first;
    uint32_t coverage_a, coverage_b;
    uint8_t operation, length, result, reserved;
    uint32_t page_a[17], page_b[17];
} p3_flash_diag_t;
/* 172B. Odd sequence = incomplete operation; even = completed. Coverage is
 * per DWORD since io_init, invalidated before mutation and replenished by
 * successful SPI reads. A complete record has all 17 bits set. */
extern volatile p3_flash_diag_t g_p3_flash_diag;

enum { P3_FLASH_PROBE_BEGIN = 1U, P3_FLASH_PROBE_ERASE, P3_FLASH_PROBE_BLANK,
       P3_FLASH_PROBE_WRITE, P3_FLASH_PROBE_READ, P3_FLASH_PROBE_CLEANUP,
       P3_FLASH_PROBE_DONE };
#define P3_FLASH_PROBE_FAILED 0x80000000UL
enum { P3_FLASH_PROBE_NOT_RUN, P3_FLASH_PROBE_OK, P3_FLASH_PROBE_ERROR };
typedef struct {
    uint32_t phase, flags, erase_result, blank_before, write_result;
    uint32_t read_value, mapped_value, cleanup_result, blank_after;
} p3_flash_probe_t;
extern volatile uint32_t g_p3_flash_probe_request; /* App consumes 1 once. */
extern volatile p3_flash_probe_t g_p3_flash_probe;
/* SWD-only, once per boot. Safe gate + caller's prepare are required. Only
 * 0x3B000/4B is raw-programmed between two exact 4KiB erases of that page.
 * phase high bit means completed failure; low bits identify its first step.
 * *_result: 0 not run, 1 successful, 2 failed. Blank is observed, not assumed. */
bool p3_flash_probe_once(void);
#endif

#endif
