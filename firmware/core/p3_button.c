#include "p3_button.h"

CORE_RAM_CODE uint8_t p3_button_poll(p3_button_t *b, bool sample, uint32_t now)
{
    uint32_t held;
    if(sample != b->candidate) { b->candidate = sample; b->changed_at = now; }
    if(sample == b->stable || (uint32_t)(now - b->changed_at) < 20U)
    {
        return P3_BUTTON_NONE;
    }
    b->stable = sample;
    if(sample) { b->pressed_at = now; return P3_BUTTON_NONE; }
    held = now - b->pressed_at;
    if(held >= 8000U) { return P3_BUTTON_CLEAR; }
    return held >= 2000U ? P3_BUTTON_PAIR : P3_BUTTON_NONE;
}
