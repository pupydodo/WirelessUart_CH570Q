#include "ring_buffer.h"

#include <stddef.h>

#if defined(__GNUC__) || defined(__clang__)
#define RING_COMPILER_BARRIER() __asm__ __volatile__("" ::: "memory")
#else
#error "Define an appropriate compiler memory barrier for this toolchain"
#endif

RING_INIT_CODE bool ring_init(ring_buffer_t *ring, uint8_t *storage,
                             uint16_t capacity)
{
    if (ring == NULL || storage == NULL || capacity == 0U ||
        capacity > 16384U || (capacity & (uint16_t)(capacity - 1U)) != 0U) {
        return false;
    }
    ring->storage = storage;
    ring->capacity = capacity;
    ring->head = 0U;
    ring->tail = 0U;
    return true;
}

CORE_RAM_CODE uint16_t ring_count(const ring_buffer_t *ring)
{
    const uint16_t head = ring->head;
    const uint16_t tail = ring->tail;
    return (uint16_t)(head - tail);
}

CORE_RAM_CODE uint16_t ring_free(const ring_buffer_t *ring)
{
    return (uint16_t)(ring->capacity - ring_count(ring));
}

CORE_RAM_CODE bool ring_push(ring_buffer_t *ring, uint8_t value)
{
    const uint16_t head = ring->head;
    const uint16_t tail = ring->tail;
    if ((uint16_t)(head - tail) >= ring->capacity) {
        return false;
    }
    RING_COMPILER_BARRIER();
    ring->storage[head & (uint16_t)(ring->capacity - 1U)] = value;
    RING_COMPILER_BARRIER();
    ring->head = (uint16_t)(head + 1U);
    return true;
}

CORE_RAM_CODE bool ring_pop(ring_buffer_t *ring, uint8_t *value)
{
    const uint16_t tail = ring->tail;
    const uint16_t head = ring->head;
    if (value == NULL || tail == head) {
        return false;
    }
    RING_COMPILER_BARRIER();
    *value = ring->storage[tail & (uint16_t)(ring->capacity - 1U)];
    RING_COMPILER_BARRIER();
    ring->tail = (uint16_t)(tail + 1U);
    return true;
}
