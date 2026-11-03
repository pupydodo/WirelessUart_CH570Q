#ifndef FW_P3_BUTTON_H
#define FW_P3_BUTTON_H

#include <stdbool.h>
#include <stdint.h>
#include "p2_link.h"

#define P3_BUTTON_NONE 0U
#define P3_BUTTON_PAIR 1U
#define P3_BUTTON_CLEAR 2U

typedef struct {
    uint32_t changed_at;
    uint32_t pressed_at;
    bool candidate;
    bool stable;
} p3_button_t;

/* Call frequently with a monotonic millisecond clock. Exactly one action on
 * debounced release; an eight-second hold never first triggers pairing. */
CORE_RAM_CODE uint8_t p3_button_poll(p3_button_t *button, bool pressed,
                                    uint32_t now);

#endif
