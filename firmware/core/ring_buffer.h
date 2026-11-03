#ifndef FW_RING_BUFFER_H
#define FW_RING_BUFFER_H

#include <stdbool.h>
#include <stdint.h>

#ifndef CORE_RAM_CODE
#if defined(__riscv)
#define CORE_RAM_CODE __attribute__((section(".highcode")))
#else
#define CORE_RAM_CODE
#endif
#endif

/*
 * Single producer / single consumer byte queue for one CPU core.
 * Each index is written by exactly one endpoint. Storage and the queue object
 * must outlive all users. Capacity is a power of two in [1, 16384].
 *
 * The producer may call ring_push/ring_free; the consumer may call
 * ring_pop/ring_count. Queries from either endpoint are snapshots; a third,
 * asynchronous observer must protect its snapshot externally. No function
 * changes interrupt state. Compiler barriers order byte access and publication
 * of the naturally aligned 16-bit indices on CH570Q. This is not an SMP queue.
 */
typedef struct {
    uint8_t *storage;
    uint16_t capacity;
    volatile uint16_t head;
    volatile uint16_t tail;
} ring_buffer_t;

#if defined(APP_PROFILE) && APP_PROFILE == 3
#define RING_INIT_CODE
#else
#define RING_INIT_CODE CORE_RAM_CODE
#endif

RING_INIT_CODE bool ring_init(ring_buffer_t *ring, uint8_t *storage,
                             uint16_t capacity);
CORE_RAM_CODE uint16_t ring_count(const ring_buffer_t *ring);
CORE_RAM_CODE uint16_t ring_free(const ring_buffer_t *ring);
CORE_RAM_CODE bool ring_push(ring_buffer_t *ring, uint8_t value);
CORE_RAM_CODE bool ring_pop(ring_buffer_t *ring, uint8_t *value);

#endif
