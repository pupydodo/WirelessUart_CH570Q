/* Flash SPI sequences adapted from WCH CH57x_flash.c V1.2, 2021/11/17.
 * Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
 * This software (modified or not) and binary are used for microcontrollers
 * manufactured by Nanjing Qinheng Microelectronics. Original SDK is preserved.
 *
 * This subset permits only two reserved 4 KiB configuration pages and the
 * factory MAC read. It never writes option bytes, bootloader, or application.
 * All code executing while Flash I/O is enabled is in one explicit RAM
 * overlay. Normal wrappers execute only with RF stopped and UART paused.
 */
#include "board_config.h"
#if APP_PROFILE == 3
#include "p3_flash.h"
#include "CH57x_common.h"
#include "irq_guard.h"
#include <stddef.h>
#include <string.h>

#ifndef P3_FLASH_RAM_SECTION
#define P3_FLASH_RAM_SECTION ".p3_flashcode"
#endif
#define FLASH_RAM __attribute__((section(P3_FLASH_RAM_SECTION), noinline))
#define FLASH_ENABLE 0x01U
#define FLASH_READ_ACTIVE 0x04U
#define FLASH_SHIFT 0x10U
#define FLASH_BUSY 0x80U
#define OP_ERASE 0U
#define OP_PROGRAM 1U
#define OP_MAC 2U
#define OP_READ 3U

static const volatile bool *safe_gate;
volatile uint16_t FlashLockFlag;
extern uint32_t __p3_flash_start[], __p3_flash_end[], __p3_flash_lma[];

void FlashLock(void) { FlashLockFlag = 0U; }
void FlashUnlock(void) { FlashLockFlag = FLASH_UNLOCK_KEY; }

static bool safe(const void *context)
{
    const volatile bool *gate = context;
    return gate != NULL && *gate;
}

static FLASH_RAM void spi_wait_shift(void)
{
    while((R8_FLASH_CTRL & FLASH_BUSY) != 0U) { }
}

static FLASH_RAM void spi_begin(uint8_t value)
{
    R8_FLASH_CTRL = 0U;
    R8_FLASH_CTRL = FLASH_ENABLE | FLASH_READ_ACTIVE;
    __asm__ volatile("c.nop\nc.nop");
    R8_FLASH_DATA = value;
}

static FLASH_RAM void spi_end(void)
{
    spi_wait_shift(); R8_FLASH_CTRL = 0U;
}

static FLASH_RAM uint8_t spi_in(void)
{
    spi_wait_shift(); return R8_FLASH_DATA;
}

static FLASH_RAM void spi_out(uint8_t value)
{
    spi_wait_shift(); R8_FLASH_DATA = value;
}

static FLASH_RAM void spi_address(uint8_t command, uint32_t address)
{
    uint8_t count = command == 0x0BU ? 5U : 3U;
    if(command != 0x0BU) { spi_begin(0x06U); spi_end(); }
    spi_begin(command);
    while(count-- != 0U) { spi_out((uint8_t)(address >> 16)); address <<= 8; }
}

static FLASH_RAM bool spi_wait_ready(void)
{
    uint32_t busy_polls = 0U;
    bool timed_out = false;
    spi_end();
    for(;;)
    {
        uint8_t status;
        spi_begin(0x05U); (void)spi_in(); status = spi_in(); spi_end();
        if((status & 1U) == 0U) return !timed_out;
        if(busy_polls != 0x80000UL) ++busy_polls;
        if(busy_polls == 0x80000UL) timed_out = true;
    }
    /* A timeout latches failure but never authorizes a return to Flash while
     * WIP remains set. An indefinitely busy device stays here in RAM with the
     * saved IRQ state still held; only WIP=0 permits restore/return. */
}

/* Every call and literal used between enabling Flash I/O and restoring the
 * control register stays in this section, including the error exit. */
FLASH_RAM bool p3_flash_transfer(uint8_t operation, uint32_t address,
                                 uint32_t *words, uint16_t length)
{
    bool result = true;
    uint32_t previous = irq_save();
    R8_SAFE_ACCESS_SIG = 0x57U; R8_SAFE_ACCESS_SIG = 0xA8U;
    R8_GLOB_ROM_CFG |= RB_ROM_CODE_WE | RB_ROM_CTRL_EN;
    R8_FLASH_CTRL = FLASH_READ_ACTIVE;
    /* SDK FLASH_ROM_BEG_FF: output FF twice to release the mapped-read mode. */
    spi_begin(0xFFU); spi_out(0xFFU); spi_end();
    if(operation == OP_ERASE)
    {
        spi_address(0x20U, address); result = spi_wait_ready();
    }
    else if(operation == OP_PROGRAM)
    {
        /* Public writer restricts this to the first 68 bytes of one page,
         * so a write never crosses the Flash's 256-byte program boundary. */
        spi_address(0x02U, address);
        for(uint16_t i = 0U; i < length / 4U; ++i)
        {
            R32_FLASH_DATA = words[i];
            for(uint8_t j = 0U; j != 4U; ++j)
            {
                spi_wait_shift();
                R8_FLASH_CTRL = FLASH_ENABLE | FLASH_READ_ACTIVE | FLASH_SHIFT;
            }
        }
        result = spi_wait_ready();
    }
    else if(operation == OP_MAC || operation == OP_READ)
    {
        spi_address(0x0BU, operation == OP_MAC ? ROM_CFG_MAC_ADDR : address);
        /* Same DWORD collection as SDK FLASH_CMD_ROM_VERIFY: after each
         * group of four IN operations, R32_FLASH_DATA holds that word. */
        for(uint16_t i = 0U; i < length; ++i)
        {
            (void)spi_in();
            if((i & 3U) == 3U) *words++ = R32_FLASH_DATA;
        }
    }
    else result = false;
    spi_end();
    R8_SAFE_ACCESS_SIG = 0x57U; R8_SAFE_ACCESS_SIG = 0xA8U;
    R8_GLOB_ROM_CFG &= RB_ROM_CODE_OFS;
    irq_restore(previous);
    return result;
}

static bool record_range(uint32_t address, uint16_t length)
{
    uint32_t page = address & ~(CONFIG_STORE_PAGE_SIZE - 1UL);
    return (page == CONFIG_STORE_PAGE_A || page == CONFIG_STORE_PAGE_B) &&
           (address & 3U) == 0U && length != 0U && (length & 3U) == 0U &&
           address - page < CONFIG_STORE_RECORD_SIZE &&
           length <= CONFIG_STORE_RECORD_SIZE - (address - page);
}

static bool ram_buffer(const void *buffer, uint16_t length)
{
    uint32_t address = (uint32_t)buffer;
    return buffer != NULL && (address & 3U) == 0U &&
           address >= 0x20000000UL && address < 0x20003000UL &&
           length <= 0x20003000UL - address;
}

#if defined(P3_SWD_BENCH) && P3_SWD_BENCH
volatile p3_flash_diag_t g_p3_flash_diag;
typedef char flash_diag_fits[(sizeof(p3_flash_diag_t) == 172U) ? 1 : -1];
static void diag_begin(uint8_t operation, uint32_t address, uint16_t length)
{
    g_p3_flash_diag.sequence = (g_p3_flash_diag.sequence + 1U) | 1U;
    g_p3_flash_diag.operation = operation;
    g_p3_flash_diag.address = address;
    g_p3_flash_diag.length = (uint8_t)length;
    g_p3_flash_diag.result = P3_FLASH_DIAG_BUSY;
    g_p3_flash_diag.flags = R32_SAFE_ACCESS_SIG2;
    g_p3_flash_diag.mapped_first = safe((const void *)safe_gate) && record_range(address, 4U) ?
        *(const volatile uint32_t *)address : 0U;
    g_p3_flash_diag.spi_first = 0U;
}
static void diag_end(uint8_t result)
{
    g_p3_flash_diag.result = result;
    __asm__ volatile("" ::: "memory");
    ++g_p3_flash_diag.sequence;
}
static void diag_invalidate(uint32_t address)
{
    if((address & ~(CONFIG_STORE_PAGE_SIZE - 1UL)) == CONFIG_STORE_PAGE_A)
        g_p3_flash_diag.coverage_a = 0U;
    else g_p3_flash_diag.coverage_b = 0U;
}
static void diag_mirror(uint32_t address, const uint32_t *words, uint16_t length)
{
    uint32_t offset = (address & (CONFIG_STORE_PAGE_SIZE - 1UL)) / 4U;
    uint32_t count = length / 4U, mask;
    bool page_a = (address & ~(CONFIG_STORE_PAGE_SIZE - 1UL)) == CONFIG_STORE_PAGE_A;
    volatile uint32_t *dst = page_a ? g_p3_flash_diag.page_a : g_p3_flash_diag.page_b;
    for(uint32_t i = 0U; i < count; ++i) dst[offset + i] = words[i];
    mask = ((1UL << count) - 1U) << offset;
    __asm__ volatile("" ::: "memory");
    if(page_a) g_p3_flash_diag.coverage_a |= mask;
    else g_p3_flash_diag.coverage_b |= mask;
}
#define DIAG_BEGIN(op,addr,len) diag_begin(op,addr,len)
#define DIAG_END(result) diag_end(result)
#define DIAG_INVALIDATE(addr) diag_invalidate(addr)
#define DIAG_MIRROR(addr,words,len) diag_mirror(addr,words,len)
#define DIAG_SPI_FIRST(value) (g_p3_flash_diag.spi_first = (value))
#else
#define DIAG_BEGIN(op,addr,len) ((void)0)
#define DIAG_END(result) ((void)0)
#define DIAG_INVALIDATE(addr) ((void)0)
#define DIAG_MIRROR(addr,words,len) ((void)0)
#define DIAG_SPI_FIRST(value) ((void)0)
#endif

static bool spi_record_read(uint32_t address, uint32_t *dst, uint16_t length)
{
    bool result;
    if(!record_range(address, length) || !ram_buffer(dst, length)) return false;
    FlashUnlock(); result = p3_flash_transfer(OP_READ, address, dst, length); FlashLock();
    if(result) DIAG_MIRROR(address, dst, length);
    return result;
}

static bool read_config(void *context, uint32_t address, void *dst,
                        uint16_t length)
{
    DIAG_BEGIN(P3_FLASH_DIAG_READ, address, length);
    if(!safe(context) || !record_range(address, length) || !ram_buffer(dst, length))
    { DIAG_END(P3_FLASH_DIAG_GUARD); return false; }
    if(!spi_record_read(address, dst, length))
    { DIAG_END(P3_FLASH_DIAG_TRANSFER); return false; }
    DIAG_SPI_FIRST(*(const uint32_t *)dst);
    DIAG_END(P3_FLASH_DIAG_OK);
    return true;
}

static bool erase_config(void *context, uint32_t address)
{
    bool result;
    DIAG_BEGIN(P3_FLASH_DIAG_ERASE, address, 0U);
    if(!safe(context) || (address != CONFIG_STORE_PAGE_A && address != CONFIG_STORE_PAGE_B))
    { DIAG_END(P3_FLASH_DIAG_GUARD); return false; }
    DIAG_INVALIDATE(address);
    FlashUnlock(); result = p3_flash_transfer(OP_ERASE, address, NULL, 0U); FlashLock();
    DIAG_END(result ? P3_FLASH_DIAG_OK : P3_FLASH_DIAG_TRANSFER);
    return result;
}

static bool program_config(void *context, uint32_t address, const void *src,
                           uint16_t length)
{
    uint32_t current[CONFIG_STORE_RECORD_SIZE / 4U];
    uint32_t page_address = address & ~(CONFIG_STORE_PAGE_SIZE - 1UL);
    uint32_t page_offset = address & (CONFIG_STORE_PAGE_SIZE - 1UL);
    const uint32_t *wanted = src;
    uint32_t first = page_offset / 4U;
    bool changed = false;
    DIAG_BEGIN(P3_FLASH_DIAG_PROGRAM, address, length);
    if(!safe(context) || !record_range(address, length) || !ram_buffer(src, length))
    { DIAG_END(P3_FLASH_DIAG_GUARD); return false; }
    if(!spi_record_read(page_address, current, sizeof(current)))
    { DIAG_END(P3_FLASH_DIAG_TRANSFER); return false; }
    DIAG_SPI_FIRST(current[page_offset / 4U]);
    /* The logical read value does not expose physical NOR bit transitions.
     * R5 verified first writes from P3_FLASH_ERASED_WORD. Permit only virgin
     * DWORDs or equal-value retries; never infer legality using bitwise AND.
     * A torn, unequal nonblank activation word fails closed: reprogramming
     * such a word has not been verified on hardware and is not promised to
     * recover automatically. The sealed pending record remains available. */
    for(uint16_t i = 0U; i < length / 4U; ++i)
    {
        if(current[first + i] != P3_FLASH_ERASED_WORD && current[first + i] != wanted[i])
        { DIAG_END(P3_FLASH_DIAG_BIT_CONFLICT); return false; }
        if(current[first + i] != wanted[i]) changed = true;
    }
    if(!changed) { DIAG_END(P3_FLASH_DIAG_OK); return true; }
    DIAG_INVALIDATE(address);
    for(uint16_t i = 0U; i < length / 4U; ++i)
    {
        bool result;
        if(current[first + i] == wanted[i]) continue;
        FlashUnlock();
        result = p3_flash_transfer(OP_PROGRAM, address + (uint32_t)i * 4U,
                                    (uint32_t *)wanted + i, 4U);
        FlashLock();
        if(!result) { DIAG_END(P3_FLASH_DIAG_TRANSFER); return false; }
    }
    if(!spi_record_read(page_address, current, sizeof(current)))
    { DIAG_END(P3_FLASH_DIAG_TRANSFER); return false; }
    DIAG_SPI_FIRST(current[page_offset / 4U]);
    for(uint16_t i = 0U; i < length / 4U; ++i)
        if(current[first + i] != wanted[i]) { DIAG_END(P3_FLASH_DIAG_VERIFY); return false; }
    DIAG_END(P3_FLASH_DIAG_OK);
    return true;
}

void p3_flash_io_init(config_store_io_t *io, const volatile bool *gate)
{
    safe_gate = gate;
    FlashLock();
#if defined(P3_SWD_BENCH) && P3_SWD_BENCH
    memset((void *)&g_p3_flash_diag, 0, sizeof(g_p3_flash_diag));
    g_p3_flash_diag.magic = P3_FLASH_DIAG_MAGIC;
#endif
    if(io)
    {
        io->context = (void *)gate;
        io->read = read_config; io->erase = erase_config; io->program = program_config;
        io->erased_word = P3_FLASH_ERASED_WORD;
    }
}

void p3_flash_prepare(void)
{
    uint32_t *to = __p3_flash_start;
    const uint32_t *from = __p3_flash_lma;
    if(!safe((const void *)safe_gate)) return;
    while(to < __p3_flash_end) *to++ = *from++;
    __asm__ volatile("fence.i" ::: "memory");
}

/* The legacy system driver references this symbol. Limit it to the checked
 * factory MAC read, and reject erase/write/reset/option commands explicitly.
 * Config writes go through the narrower page/range checked adapter above. */
uint32_t FLASH_EEPROM_CMD(uint8_t cmd, uint32_t address, void *buffer,
                         uint32_t length)
{
    uint32_t at = (uint32_t)buffer;
    if(FlashLockFlag != FLASH_UNLOCK_KEY || !safe((const void *)safe_gate) ||
       cmd != CMD_GET_ROM_INFO || address != ROM_CFG_MAC_ADDR || length != 0U ||
       buffer == NULL || (at & 3U) != 0U || at < 0x20000000UL || at > 0x20002FF8UL)
        return UINT32_MAX;
    if(!p3_flash_transfer(OP_MAC, address, buffer, 8U)) return UINT32_MAX;
    ((uint32_t *)buffer)[1] &= 0xFFFFU; /* SDK MAC API publishes six bytes. */
    return 0U;
}

bool p3_flash_read_uid(uint8_t uid[P3_UID_SIZE])
{
    uint32_t words[2] = {0U, 0U};
    uint8_t *bytes = (uint8_t *)words;
    uint8_t any = 0U, non_ff = 0U;
    uint16_t sum;
    uint32_t status;
    if(!uid || !safe((const void *)safe_gate)) return false;
    FlashUnlock(); status = GetMACAddress(words); FlashLock();
    if(status != 0U) return false;
    for(uint8_t i = 0U; i != 6U; ++i) { any |= bytes[i]; non_ff |= (uint8_t)~bytes[i]; }
    if(any == 0U || non_ff == 0U) return false;
    sum = (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8));
    sum = (uint16_t)(sum + ((uint16_t)bytes[2] | ((uint16_t)bytes[3] << 8)));
    sum = (uint16_t)(sum + ((uint16_t)bytes[4] | ((uint16_t)bytes[5] << 8)));
    bytes[6] = (uint8_t)sum; bytes[7] = (uint8_t)(sum >> 8);
    for(uint8_t i = 0U; i != P3_UID_SIZE; ++i) uid[i] = bytes[i];
    return true;
}

#if defined(P3_SWD_BENCH) && P3_SWD_BENCH
volatile uint32_t g_p3_flash_probe_request;
volatile p3_flash_probe_t g_p3_flash_probe;
typedef char flash_probe_fits[(sizeof(p3_flash_probe_t) == 36U) ? 1 : -1];

bool p3_flash_probe_once(void)
{
    uint32_t words[17], value = 0x13579BDFUL;
    uint32_t failed = 0U;
    bool write_ok, cleanup_ok;
    void *context = (void *)safe_gate;
    if(!safe(context) || g_p3_flash_probe.phase != 0U) return false;
    g_p3_flash_probe.phase = P3_FLASH_PROBE_BEGIN;
    g_p3_flash_probe.flags = R32_SAFE_ACCESS_SIG2;
    g_p3_flash_probe.phase = P3_FLASH_PROBE_ERASE;
    if(!erase_config(context, CONFIG_STORE_PAGE_B))
    {
        g_p3_flash_probe.erase_result = P3_FLASH_PROBE_ERROR;
        failed = P3_FLASH_PROBE_ERASE;
        goto cleanup;
    }
    g_p3_flash_probe.erase_result = P3_FLASH_PROBE_OK;
    g_p3_flash_probe.phase = P3_FLASH_PROBE_BLANK;
    if(!read_config(context, CONFIG_STORE_PAGE_B, words, sizeof(words)))
    { failed = P3_FLASH_PROBE_BLANK; goto cleanup; }
    g_p3_flash_probe.blank_before = words[0];
    g_p3_flash_probe.phase = P3_FLASH_PROBE_WRITE;
    DIAG_BEGIN(P3_FLASH_DIAG_PROGRAM, CONFIG_STORE_PAGE_B, 4U);
    DIAG_INVALIDATE(CONFIG_STORE_PAGE_B);
    /* This one diagnostic write is intentionally not program_config(): the
     * target blank logical value and physical coding are under test. The
     * address, RAM word, length and fresh erase are fixed here, not supplied
     * by a command or by the pairing protocol. No other range is reachable. */
    FlashUnlock();
    write_ok = p3_flash_transfer(OP_PROGRAM, CONFIG_STORE_PAGE_B, &value, 4U);
    FlashLock();
    DIAG_END(write_ok ? P3_FLASH_DIAG_OK : P3_FLASH_DIAG_TRANSFER);
    g_p3_flash_probe.write_result = write_ok ? P3_FLASH_PROBE_OK : P3_FLASH_PROBE_ERROR;
    if(!write_ok) { failed = P3_FLASH_PROBE_WRITE; goto cleanup; }
    g_p3_flash_probe.phase = P3_FLASH_PROBE_READ;
    if(!read_config(context, CONFIG_STORE_PAGE_B, words, sizeof(words)))
    { failed = P3_FLASH_PROBE_READ; goto cleanup; }
    g_p3_flash_probe.read_value = words[0];
    g_p3_flash_probe.mapped_value = *(const volatile uint32_t *)CONFIG_STORE_PAGE_B;
    if(words[0] != value) failed = P3_FLASH_PROBE_READ;
cleanup:
    g_p3_flash_probe.phase = P3_FLASH_PROBE_CLEANUP;
    cleanup_ok = erase_config(context, CONFIG_STORE_PAGE_B);
    if(cleanup_ok)
    {
        cleanup_ok = read_config(context, CONFIG_STORE_PAGE_B, words, sizeof(words));
        if(cleanup_ok) g_p3_flash_probe.blank_after = words[0];
    }
    g_p3_flash_probe.cleanup_result = cleanup_ok ? P3_FLASH_PROBE_OK : P3_FLASH_PROBE_ERROR;
    if(!cleanup_ok && failed == 0U) failed = P3_FLASH_PROBE_CLEANUP;
    g_p3_flash_probe.phase = failed == 0U ? P3_FLASH_PROBE_DONE : P3_FLASH_PROBE_FAILED | failed;
    return failed == 0U;
}
#endif
#endif
