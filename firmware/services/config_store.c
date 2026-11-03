#include "config_store.h"
#include <stddef.h>
#include <string.h>

#define STORE_MAGIC 0x42413350UL
#define STORE_VERSION 1U
#define STORE_BINDING 1UL
#define STORE_EMPTY 2UL
#define STORE_SEAL 0x3CC35AA5UL
#define STORE_ACTIVE 0UL

typedef union {
    uint32_t words[CONFIG_STORE_RECORD_SIZE / 4U];
    uint8_t bytes[CONFIG_STORE_RECORD_SIZE];
} record_bytes_t;

typedef struct {
    p3_binding_t binding;
    uint32_t generation;
    bool valid;
    bool bound;
    bool active;
} decoded_t;

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value; p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16); p[3] = (uint8_t)(value >> 24);
}

static uint32_t erased_word(const config_store_io_t *io)
{
    return io->erased_word == 0U ? UINT32_MAX : io->erased_word;
}

static bool record_erased(const record_bytes_t *record, const config_store_io_t *io)
{
    uint32_t blank = erased_word(io);
    for(uint8_t i = 0U; i < CONFIG_STORE_RECORD_SIZE; i += 4U)
        if(get32(record->bytes + i) != blank) return false;
    return true;
}

static uint32_t crc32(const uint8_t *p, uint16_t length)
{
    uint32_t value = UINT32_MAX;
    while(length-- != 0U)
    {
        value ^= *p++;
        for(uint8_t bit = 0U; bit != 8U; ++bit)
            value = (value >> 1) ^ (0xEDB88320UL & (0U - (value & 1U)));
    }
    return ~value;
}

static bool newer(uint32_t a, uint32_t b)
{
    return a != b && (uint32_t)(a - b) < 0x80000000UL;
}

static bool uid_valid(const uint8_t *uid)
{
    uint8_t any = 0U, non_ff = 0U;
    for(uint8_t i = 0U; i != P3_UID_SIZE; ++i)
    { any |= uid[i]; non_ff |= (uint8_t)~uid[i]; }
    return any != 0U && non_ff != 0U;
}

static bool binding_valid(const p3_binding_t *b)
{
    int order;
    if(!b || !uid_valid(b->local_uid) || !uid_valid(b->peer_uid)) return false;
    order = memcmp(b->local_uid, b->peer_uid, P3_UID_SIZE);
    return order != 0 && b->master == (uint8_t)(order < 0) &&
           b->version == P3_BINDING_VERSION && b->reserved == 0U &&
           b->channel <= 39U && (b->pair_low != 0U || b->pair_high != 0U) &&
           b->access_address != 0U && b->access_address != UINT32_MAX &&
           b->access_address != P3_DISCOVERY_ACCESS_ADDRESS &&
           b->local_nonce != 0U && b->peer_nonce != 0U;
}

static bool equal_binding(const p3_binding_t *a, const p3_binding_t *b)
{
    return memcmp(a->local_uid, b->local_uid, P3_UID_SIZE) == 0 &&
           memcmp(a->peer_uid, b->peer_uid, P3_UID_SIZE) == 0 &&
           a->pair_low == b->pair_low && a->pair_high == b->pair_high &&
           a->access_address == b->access_address &&
           a->local_nonce == b->local_nonce && a->peer_nonce == b->peer_nonce &&
           a->channel == b->channel && a->master == b->master &&
           a->version == b->version && a->reserved == b->reserved;
}

static void encode(record_bytes_t *raw, const p3_binding_t *b, uint32_t generation,
                    uint32_t blank)
{
    uint8_t *p = raw->bytes;
    memset(p, 0, CONFIG_STORE_RECORD_SIZE);
    put32(p, STORE_MAGIC);
    p[4] = STORE_VERSION; p[6] = CONFIG_STORE_RECORD_SIZE;
    put32(p + 8, generation);
    put32(p + 12, b ? STORE_BINDING : STORE_EMPTY);
    if(b)
    {
        memcpy(p + 16, b->local_uid, P3_UID_SIZE);
        memcpy(p + 24, b->peer_uid, P3_UID_SIZE);
        put32(p + 32, b->pair_low); put32(p + 36, b->pair_high);
        put32(p + 40, b->access_address);
        put32(p + 44, b->local_nonce); put32(p + 48, b->peer_nonce);
        p[52] = b->channel; p[53] = b->master;
        p[54] = b->version; p[55] = b->reserved;
    }
    put32(p + 56, crc32(p, 56U));
    put32(p + 60, STORE_SEAL);
    put32(p + 64, blank);
}

static bool decode(const record_bytes_t *raw, decoded_t *r)
{
    const uint8_t *p = raw->bytes;
    *r = (decoded_t){0};
    if(get32(p) != STORE_MAGIC || p[4] != STORE_VERSION || p[5] != 0U ||
       p[6] != CONFIG_STORE_RECORD_SIZE || p[7] != 0U ||
       get32(p + 56) != crc32(p, 56U) || get32(p + 60) != STORE_SEAL)
        return false;
    if(get32(p + 12) == STORE_BINDING)
    {
        p3_binding_t *b = &r->binding;
        memcpy(b->local_uid, p + 16, P3_UID_SIZE);
        memcpy(b->peer_uid, p + 24, P3_UID_SIZE);
        b->pair_low = get32(p + 32); b->pair_high = get32(p + 36);
        b->access_address = get32(p + 40);
        b->local_nonce = get32(p + 44); b->peer_nonce = get32(p + 48);
        b->channel = p[52]; b->master = p[53];
        b->version = p[54]; b->reserved = p[55];
        if(!binding_valid(b)) return false;
        r->bound = true;
    }
    else if(get32(p + 12) == STORE_EMPTY)
    {
        for(uint8_t i = 16U; i != 56U; ++i) if(p[i] != 0U) return false;
    }
    else return false;
    r->generation = get32(p + 8);
    /* Any nonzero activation word is pending, including the target's logical
     * erased value. The target adapter defines which write retries are safe. */
    r->active = get32(p + 64) == STORE_ACTIVE;
    r->valid = true;
    return true;
}

static uint32_t page_address(uint8_t index)
{
    return index == 0U ? CONFIG_STORE_PAGE_A : CONFIG_STORE_PAGE_B;
}

static bool load(const config_store_io_t *io, decoded_t records[2])
{
    record_bytes_t raw;
    if(!io || !io->read) return false;
    for(uint8_t i = 0U; i != 2U; ++i)
    {
        if(!io->read(io->context, page_address(i), raw.bytes, sizeof(raw))) return false;
        if(!decode(&raw, &records[i]) && get32(raw.bytes) == STORE_MAGIC &&
           get32(raw.bytes + 60U) == STORE_SEAL &&
           get32(raw.bytes + 56U) == crc32(raw.bytes, 56U))
            return false; /* A sealed incompatible record must fail closed. */
    }
    if(records[0].valid && records[1].valid)
    {
        uint32_t difference = records[0].generation - records[1].generation;
        if(difference == 0x80000000UL) return false;
        if(difference == 0U &&
           (records[0].bound != records[1].bound ||
            (records[0].bound && !equal_binding(&records[0].binding, &records[1].binding))))
            return false;
    }
    return true;
}

bool config_store_scan(const config_store_io_t *io, config_store_view_t *view)
{
    decoded_t r[2];
    int active = -1, pending = -1;
    if(!view) return false;
    *view = (config_store_view_t){0};
    if(!load(io, r)) return false;
    for(int i = 0; i != 2; ++i)
    {
        if(!r[i].valid) continue;
        if(r[i].active)
        { if(active < 0 || newer(r[i].generation, r[active].generation)) active = i; }
        else
        { if(pending < 0 || newer(r[i].generation, r[pending].generation)) pending = i; }
    }
    if(active >= 0)
    {
        view->has_active = true; view->active_bound = r[active].bound;
        view->active_page = (uint8_t)active;
        view->active_generation = r[active].generation;
        view->active = r[active].binding;
    }
    if(pending >= 0 && (active < 0 || newer(r[pending].generation, r[active].generation)))
    {
        view->has_pending = true; view->pending_bound = r[pending].bound;
        view->pending_page = (uint8_t)pending;
        view->pending_generation = r[pending].generation;
        view->pending = r[pending].binding;
    }
    return true;
}

static bool stage(const config_store_io_t *io, const p3_binding_t *binding,
                  uint32_t *generation)
{
    decoded_t r[2];
    record_bytes_t raw, check;
    uint8_t target = 0U;
    int latest = -1, active = -1;
    uint32_t next;
    if(!generation || !io || !io->erase || !io->program || !load(io, r)) return false;
    for(int i = 0; i != 2; ++i)
    {
        if(!r[i].valid) continue;
        if(latest < 0 || newer(r[i].generation, r[latest].generation)) latest = i;
        if(r[i].active && (active < 0 || newer(r[i].generation, r[active].generation))) active = i;
    }
    /* Retries of one transaction never erase/rewrite its pending record. */
    if(latest >= 0 && r[latest].bound == (binding != NULL) &&
       (!binding || equal_binding(binding, &r[latest].binding)))
    { *generation = r[latest].generation; return true; }
    next = latest < 0 ? 1U : r[latest].generation + 1U;
    if(active >= 0) target = (uint8_t)(1 - active);
    else if(latest >= 0) target = (uint8_t)(1 - latest);
    if(!io->erase(io->context, page_address(target)) ||
       !io->read(io->context, page_address(target), check.bytes, sizeof(check))) return false;
    if(!record_erased(&check, io)) return false;
    encode(&raw, binding, next, erased_word(io));
    /* Seal is a separate last write; an interrupted body is never pending. */
    if(!io->program(io->context, page_address(target), raw.bytes, 60U) ||
       !io->read(io->context, page_address(target), check.bytes, 60U) ||
       memcmp(check.bytes, raw.bytes, 60U) != 0 ||
       !io->program(io->context, page_address(target) + 60U, raw.bytes + 60U, 4U) ||
       !io->read(io->context, page_address(target), check.bytes, sizeof(check)) ||
       memcmp(check.bytes, raw.bytes, sizeof(raw)) != 0) return false;
    *generation = next;
    return true;
}

bool config_store_stage(const config_store_io_t *io,
                        const p3_binding_t *binding, uint32_t *generation)
{
    return binding_valid(binding) && stage(io, binding, generation);
}

bool config_store_activate(const config_store_io_t *io, uint32_t generation)
{
    decoded_t r[2];
    const uint32_t mark = STORE_ACTIVE;
    uint32_t check;
    int target = -1;
    if(!io || !io->program || !load(io, r)) return false;
    for(int i = 0; i != 2; ++i)
    {
        if(r[i].valid && newer(r[i].generation, generation)) return false;
        if(r[i].valid && r[i].generation == generation)
        { if(target < 0 || r[i].active) target = i; }
    }
    if(target < 0) return false;
    if(r[target].active) return true;
    return io->program(io->context, page_address((uint8_t)target) + 64U, &mark, 4U) &&
           io->read(io->context, page_address((uint8_t)target) + 64U, &check, 4U) &&
           check == STORE_ACTIVE;
}

bool config_store_discard_pending(const config_store_io_t *io, uint32_t generation)
{
    config_store_view_t view;
    record_bytes_t check;
    if(!io || !io->erase || !config_store_scan(io, &view)) return false;
    if(!view.has_pending || view.pending_generation != generation) return false;
    if(!io->erase(io->context, page_address(view.pending_page)) ||
       !io->read(io->context, page_address(view.pending_page), check.bytes, sizeof(check))) return false;
    return record_erased(&check, io);
}

bool config_store_clear(const config_store_io_t *io)
{
    record_bytes_t check;
    /* User-requested recovery must work even when no record can be decoded.
     * This is deliberately not atomic: an interrupted erase may leave an old
     * record, and the user can repeat clear after power is stable. */
    if(!io || !io->erase || !io->read) return false;
    for(uint8_t page = 0U; page != 2U; ++page)
    {
        if(!io->erase(io->context, page_address(page)) ||
           !io->read(io->context, page_address(page), check.bytes, sizeof(check)) ||
           !record_erased(&check, io)) return false;
    }
    return true;
}
