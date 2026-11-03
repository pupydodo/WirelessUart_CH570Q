#ifndef IRQ_GUARD_H
#define IRQ_GUARD_H

#include <stdint.h>

/* WCH core_riscv.h uses CSR 0x800 bit3 for the global interrupt enable.
 * Restore the entire previous state, including when called inside an ISR.
 * The memory clobbers also prevent queue accesses moving across the guard.
 */
static inline __attribute__((always_inline)) uint32_t irq_save(void)
{
    uint32_t previous;
    __asm__ volatile("csrrci %0, 0x800, 8" : "=r"(previous) :: "memory");
    return previous;
}

static inline __attribute__((always_inline)) void irq_restore(uint32_t previous)
{
    __asm__ volatile("csrw 0x800, %0" :: "r"(previous) : "memory");
}

#endif
