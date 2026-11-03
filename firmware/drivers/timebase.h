#ifndef TIMEBASE_H
#define TIMEBASE_H

#include <stdbool.h>
#include <stdint.h>

void timebase_init(uint32_t system_hz);
uint32_t timebase_now_ms(void);

static inline bool timebase_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

#endif
