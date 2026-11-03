#include "p3_pairing.h"
#include "p2_link.h"
#include <stddef.h>
#include <string.h>

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8U) |
           ((uint32_t)p[2] << 16U) | ((uint32_t)p[3] << 24U);
}

static void put32(uint8_t *p, uint32_t n)
{
    p[0] = (uint8_t)n;
    p[1] = (uint8_t)(n >> 8U);
    p[2] = (uint8_t)(n >> 16U);
    p[3] = (uint8_t)(n >> 24U);
}

static bool reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static bool uid_valid(const uint8_t *uid)
{
    uint8_t any = 0U, all = 0xFFU, i;
    for(i = 0U; i < P3_UID_SIZE; ++i) { any |= uid[i]; all &= uid[i]; }
    return any != 0U && all != 0xFFU;
}

bool p3_pairing_binding_valid(const p3_binding_t *b)
{
    return b != NULL && uid_valid(b->local_uid) && uid_valid(b->peer_uid) &&
           memcmp(b->local_uid, b->peer_uid, P3_UID_SIZE) != 0 &&
           b->version == P3_BINDING_VERSION && b->reserved == 0U &&
           b->channel == P3_DISCOVERY_CHANNEL && b->master <= 1U &&
           b->master == (uint8_t)(memcmp(b->local_uid, b->peer_uid, P3_UID_SIZE) < 0) &&
           (b->pair_low != 0U || b->pair_high != 0U) &&
           (b->access_address & 0xFF0000FFUL) == 0x6E0000B6UL &&
           b->access_address != P3_DISCOVERY_ACCESS_ADDRESS &&
           b->local_nonce != 0U && b->peer_nonce != 0U;
}

static uint32_t random_next(uint32_t value)
{
    value ^= value << 13U;
    value ^= value >> 17U;
    value ^= value << 5U;
    return value == 0U ? 0xA5366B4DUL : value;
}

/* FNV-1a only disperses identifiers; pairing is isolation, not authenticated
 * encryption. Distinct domains form the 64-bit pair ID and RF address bits. */
static uint32_t hash_byte(uint32_t hash, uint8_t value)
{
    return (hash ^ value) * 16777619UL;
}

static uint32_t transcript_hash(const p3_pairing_t *p, uint8_t domain)
{
    const uint8_t *first = p->binding.master ? p->binding.local_uid : p->binding.peer_uid;
    const uint8_t *second = p->binding.master ? p->binding.peer_uid : p->binding.local_uid;
    uint32_t n1 = p->binding.master ? p->binding.local_nonce : p->binding.peer_nonce;
    uint32_t n2 = p->binding.master ? p->binding.peer_nonce : p->binding.local_nonce;
    uint32_t hash = hash_byte(2166136261UL, domain);
    uint8_t i;
    for(i = 0U; i < P3_UID_SIZE; ++i) { hash = hash_byte(hash, first[i]); }
    for(i = 0U; i < P3_UID_SIZE; ++i) { hash = hash_byte(hash, second[i]); }
    for(i = 0U; i < 4U; ++i) { hash = hash_byte(hash, (uint8_t)(n1 >> (8U * i))); }
    for(i = 0U; i < 4U; ++i) { hash = hash_byte(hash, (uint8_t)(n2 >> (8U * i))); }
    return hash_byte(hash, P3_DISCOVERY_CHANNEL);
}

static void select_business_channel(p3_pairing_t *p)
{
    p->business_channel = p->binding.master ?
        p3_business_channel_from_index((uint8_t)(
            ((p->binding.pair_low ^ p->binding.pair_high) % P3_PAIR_CHANNEL_COUNT +
             5U * (p->channel_attempt % P3_PAIR_CHANNEL_COUNT)) % P3_PAIR_CHANNEL_COUNT)) :
        P3_PAIR_CHANNEL_UNDECIDED;
    p->channel_confirmed = false;
}

static void derive_binding(p3_pairing_t *p)
{
    p->binding.master = (uint8_t)(memcmp(p->binding.local_uid, p->binding.peer_uid, P3_UID_SIZE) < 0);
    p->binding.version = P3_BINDING_VERSION;
    p->binding.reserved = 0U;
    p->binding.channel = P3_DISCOVERY_CHANNEL;
    p->binding.local_nonce = p->local_challenge;
    p->binding.peer_nonce = p->peer_challenge;
    p->binding.pair_low = transcript_hash(p, 1U);
    p->binding.pair_high = transcript_hash(p, 2U);
    if(p->binding.pair_low == 0U && p->binding.pair_high == 0U) { p->binding.pair_high = 1U; }
    p->binding.access_address = 0x6E0000B6UL | ((transcript_hash(p, 3U) & 0xFFFFU) << 8U);
    if(p->binding.access_address == P3_DISCOVERY_ACCESS_ADDRESS) { p->binding.access_address ^= 0x100U; }
    select_business_channel(p);
}

static void fail(p3_pairing_t *p, uint8_t reason)
{
    p->failure = reason;
    p->phase = P3_PAIR_FAILED;
    p->store_action = P3_PAIR_STORE_NONE;
}

static void progress(p3_pairing_t *p)
{
    if(!p->peer_echo || p->phase == P3_PAIR_FAILED) { return; }
    if(p->durable_active)
    {
        if(p->peer_kind == P3_PAIR_ACTIVE && p->active_emitted && p->channel_confirmed)
        {
            p->phase = P3_PAIR_READY;
        }
    }
    else if(p->durable_pending)
    {
        if(p->peer_kind >= P3_PAIR_PENDING) { p->store_action = P3_PAIR_STORE_ACTIVATE; }
    }
    else if(p->phase == P3_PAIR_NEGOTIATING && p->peer_kind >= P3_PAIR_PROPOSE)
    {
        p->store_action = P3_PAIR_STORE_PENDING;
    }
}

void p3_pairing_init(p3_pairing_t *p, const uint8_t uid[P3_UID_SIZE], uint32_t nonce)
{
    memset(p, 0, sizeof(*p));
    memcpy(p->binding.local_uid, uid, P3_UID_SIZE);
    p->local_challenge = nonce == 0U ? 1U : nonce;
    p->random_state = p->local_challenge;
    p->business_channel = P3_PAIR_CHANNEL_UNDECIDED;
    if(!uid_valid(uid)) { fail(p, P3_PAIR_FAIL_IDENTITY); }
}

void p3_pairing_begin(p3_pairing_t *p, uint32_t now, uint32_t nonce)
{
    uint8_t uid[P3_UID_SIZE];
    memcpy(uid, p->binding.local_uid, sizeof(uid));
    p3_pairing_init(p, uid, nonce);
    if(p->failure != P3_PAIR_FAIL_NONE) { return; }
    p->phase = P3_PAIR_DISCOVERING;
    p->explicit_window = true;
    p->deadline = now + P3_PAIR_WINDOW_MS;
    p->next_tx = now;
    p->random_state ^= get32(uid) ^ get32(uid + 4U);
}

bool p3_pairing_resume(p3_pairing_t *p, const p3_binding_t *binding,
                       bool active, uint32_t now, uint32_t fresh_nonce)
{
    p3_binding_t copy;
    if(binding == NULL || !p3_pairing_binding_valid(binding) ||
       memcmp(binding->local_uid, p->binding.local_uid, P3_UID_SIZE) != 0)
    {
        fail(p, P3_PAIR_FAIL_IDENTITY);
        return false;
    }
    copy = *binding;
    p3_pairing_init(p, copy.local_uid, fresh_nonce);
    p->binding = copy;
    p->candidate = true;
    p->durable_pending = true;
    p->durable_active = active;
    p->phase = active ? P3_PAIR_HAVE_ACTIVE : P3_PAIR_HAVE_PENDING;
    p->deadline = now + P3_PAIR_WINDOW_MS;
    p->next_tx = now;
    p->random_state ^= copy.pair_low ^ copy.pair_high;
    select_business_channel(p);
    return true;
}

bool p3_pairing_select_channel(p3_pairing_t *p, uint8_t attempt)
{
    if(p == NULL || p->phase == P3_PAIR_FAILED || p->phase == P3_PAIR_IDLE) { return false; }
    if(p->channel_attempt == attempt) { return true; }
    if(p->peer_challenge != 0U || p->active_emitted) { return false; }
    p->channel_attempt = attempt;
    if(p->phase != P3_PAIR_DISCOVERING) { select_business_channel(p); }
    return true;
}

uint8_t p3_pairing_business_channel(const p3_pairing_t *p)
{
    return p == NULL ? P3_PAIR_CHANNEL_UNDECIDED : p->business_channel;
}

void p3_pairing_tick(p3_pairing_t *p, uint32_t now)
{
    if(p->phase == P3_PAIR_IDLE || p->phase == P3_PAIR_FAILED || p->phase == P3_PAIR_READY) { return; }
    if(reached(now, p->deadline)) { fail(p, P3_PAIR_FAIL_TIMEOUT); return; }
    if(p->phase == P3_PAIR_DISCOVERING && p->candidate && reached(now, p->collect_deadline))
    {
        derive_binding(p);
        p->phase = P3_PAIR_NEGOTIATING;
        p->next_tx = now;
    }
    progress(p);
}

uint16_t p3_pairing_make_frame(p3_pairing_t *p, uint8_t *dst, uint16_t capacity, uint32_t now)
{
    uint8_t kind;
    uint16_t crc;
    p3_pairing_tick(p, now);
    if(dst == NULL || capacity < P3_PAIR_FRAME_SIZE || p->phase == P3_PAIR_IDLE ||
       p->phase == P3_PAIR_FAILED || !reached(now, p->next_tx)) { return 0U; }
    kind = p->durable_active ? P3_PAIR_ACTIVE : p->durable_pending ? P3_PAIR_PENDING :
           p->phase == P3_PAIR_DISCOVERING ? P3_PAIR_HELLO : P3_PAIR_PROPOSE;
    memset(dst, 0, P3_PAIR_FRAME_SIZE);
    dst[0] = 'P'; dst[1] = '3'; dst[2] = P3_PAIR_WIRE_VERSION; dst[3] = kind;
    memcpy(dst + 4U, p->binding.local_uid, P3_UID_SIZE);
    put32(dst + 20U, p->local_challenge);
    if(kind != P3_PAIR_HELLO)
    {
        memcpy(dst + 12U, p->binding.peer_uid, P3_UID_SIZE);
        put32(dst + 24U, p->peer_challenge);
        put32(dst + 28U, p->binding.pair_low);
        put32(dst + 32U, p->binding.pair_high);
        put32(dst + 36U, p->binding.access_address);
        put32(dst + 40U, p->binding.local_nonce);
        put32(dst + 44U, p->binding.peer_nonce);
        dst[49] = p->binding.master;
        dst[50] = p->binding.version;
    }
    dst[48] = P3_DISCOVERY_CHANNEL;
    dst[51] = p->business_channel;
    crc = p2_link_crc16(dst, P3_PAIR_FRAME_SIZE - 2U);
    dst[52] = (uint8_t)crc; dst[53] = (uint8_t)(crc >> 8U);
    p->random_state = random_next(p->random_state);
    p->next_tx = now + 20U + p->random_state % 36U;
    if(kind == P3_PAIR_ACTIVE) { p->active_emitted = true; progress(p); }
    return P3_PAIR_FRAME_SIZE;
}

static bool matching_binding(const p3_pairing_t *p, const uint8_t *src)
{
    const p3_binding_t *b = &p->binding;
    return get32(src + 28U) == b->pair_low && get32(src + 32U) == b->pair_high &&
           get32(src + 36U) == b->access_address &&
           get32(src + 40U) == b->peer_nonce && get32(src + 44U) == b->local_nonce &&
           src[48] == b->channel && src[49] == (uint8_t)!b->master && src[50] == b->version;
}

bool p3_pairing_accept(p3_pairing_t *p, const uint8_t *src, uint16_t length, uint32_t now)
{
    uint8_t kind;
    uint32_t challenge, echo;
    uint16_t crc;
    p3_pairing_tick(p, now);
    if(src == NULL || length != P3_PAIR_FRAME_SIZE || p->phase == P3_PAIR_IDLE ||
       p->phase == P3_PAIR_FAILED || src[0] != 'P' || src[1] != '3' ||
       src[2] != P3_PAIR_WIRE_VERSION || src[3] < P3_PAIR_HELLO || src[3] > P3_PAIR_ACTIVE ||
       src[48] != P3_DISCOVERY_CHANNEL ||
       (!p3_business_channel_valid(src[51]) && src[51] != P3_PAIR_CHANNEL_UNDECIDED)) { return false; }
    crc = p2_link_crc16(src, P3_PAIR_FRAME_SIZE - 2U);
    if(src[52] != (uint8_t)crc || src[53] != (uint8_t)(crc >> 8U) ||
       !uid_valid(src + 4U)) { return false; }
    if(memcmp(src + 4U, p->binding.local_uid, P3_UID_SIZE) == 0)
    {
        if(p->explicit_window) { fail(p, P3_PAIR_FAIL_IDENTITY); }
        return false;
    }
    challenge = get32(src + 20U); echo = get32(src + 24U); kind = src[3];
    if(challenge == 0U) { return false; }
    if(kind == P3_PAIR_HELLO)
    {
        uint8_t i;
        if(!p->explicit_window || p->durable_pending || p->phase == P3_PAIR_READY) { return false; }
        for(i = 12U; i < 20U; ++i) { if(src[i] != 0U) { return false; } }
        for(i = 24U; i < 48U; ++i) { if(src[i] != 0U) { return false; } }
        if(src[49] != 0U || src[50] != 0U || src[51] != P3_PAIR_CHANNEL_UNDECIDED) { return false; }
        if(p->candidate && memcmp(src + 4U, p->binding.peer_uid, P3_UID_SIZE) != 0)
        {
            fail(p, P3_PAIR_FAIL_COLLISION); return false;
        }
        if(p->candidate && p->peer_challenge != challenge)
        {
            /* A selected device restarted or two advertisements claim one UID.
             * Do not combine challenges from separate pairing attempts. */
            fail(p, P3_PAIR_FAIL_COLLISION); return false;
        }
        if(!p->candidate)
        {
            memcpy(p->binding.peer_uid, src + 4U, P3_UID_SIZE);
            p->peer_challenge = challenge;
            p->candidate = true;
            p->collect_deadline = now + P3_PAIR_COLLECT_MS;
        }
        return true;
    }
    if(!p->candidate || memcmp(src + 4U, p->binding.peer_uid, P3_UID_SIZE) != 0 ||
       memcmp(src + 12U, p->binding.local_uid, P3_UID_SIZE) != 0 || src[49] > 1U ||
       src[50] != P3_BINDING_VERSION) { return false; }
    if(p->phase == P3_PAIR_DISCOVERING) { return false; }
    if(!p->explicit_window && kind < P3_PAIR_PENDING) { return false; }
    if(!matching_binding(p, src)) { return false; }
    if(p->explicit_window && !p->durable_pending && challenge != p->peer_challenge) { return false; }
    if(echo != 0U && echo != p->local_challenge) { return false; }
    if(p->binding.master)
    {
        if(src[51] != P3_PAIR_CHANNEL_UNDECIDED && src[51] != p->business_channel) { return false; }
    }
    else if(src[51] == P3_PAIR_CHANNEL_UNDECIDED ||
            (challenge == p->peer_challenge && p->channel_confirmed && src[51] != p->business_channel))
    {
        return false;
    }
    if(challenge != p->peer_challenge)
    {
        /* A saved peer rebooted. Its new challenge supersedes the old proof;
         * neither an old ACTIVE nor old echo can make this boot ready. */
        p->peer_challenge = challenge;
        p->peer_echo = false;
        p->peer_kind = 0U;
        p->active_emitted = false;
        p->channel_confirmed = false;
        if(!p->binding.master) { p->business_channel = P3_PAIR_CHANNEL_UNDECIDED; }
        if(p->phase == P3_PAIR_READY) { p->phase = P3_PAIR_HAVE_ACTIVE; }
    }
    if(echo == p->local_challenge)
    {
        if(!p->binding.master)
        {
            if(p->business_channel != src[51]) { p->active_emitted = false; }
            p->business_channel = src[51];
            p->channel_confirmed = true;
        }
        else if(src[51] == p->business_channel) { p->channel_confirmed = true; }
        p->peer_echo = true;
        if(kind > p->peer_kind) { p->peer_kind = kind; }
    }
    progress(p);
    return true;
}

uint8_t p3_pairing_action(const p3_pairing_t *p)
{
    return p->store_action;
}

bool p3_pairing_store_result(p3_pairing_t *p, uint8_t action, bool successful, uint32_t now)
{
    if(action == P3_PAIR_STORE_NONE || action != p->store_action || p->phase == P3_PAIR_FAILED) { return false; }
    p->store_action = P3_PAIR_STORE_NONE;
    if(!successful) { fail(p, P3_PAIR_FAIL_STORE); return true; }
    if(action == P3_PAIR_STORE_PENDING)
    {
        p->durable_pending = true;
        p->phase = P3_PAIR_HAVE_PENDING;
    }
    else if(action == P3_PAIR_STORE_ACTIVATE)
    {
        p->durable_active = true;
        p->phase = P3_PAIR_HAVE_ACTIVE;
        p->active_emitted = false;
    }
    else { fail(p, P3_PAIR_FAIL_STORE); return false; }
    p->next_tx = now;
    progress(p);
    return true;
}

bool p3_pairing_ready(const p3_pairing_t *p)
{
    return p->phase == P3_PAIR_READY;
}

uint8_t p3_pairing_failure(const p3_pairing_t *p)
{
    return p->failure;
}
