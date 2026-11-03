#include "p2_link.h"
#include <stddef.h>

enum { MASTER_HELLO, MASTER_SYNC, LINK_READY, SLAVE_LISTEN };
#define PAIR_LOW 0xA1B2C3D4UL
#define PAIR_HIGH 0x50320000UL
#define LINK_LOST_MS 500U
#define PENDING_LIMIT_MS 1000U
#define REKEY_SEQUENCE 0xFFFFFFFEUL

#if defined(P2_DIAG_BUTTON) && P2_DIAG_BUTTON
extern CORE_RAM_CODE void radio_p2_diag_link_fault(const p2_link_t *link,
                                                  uint8_t reason, uint32_t now_ms);
#endif

static CORE_RAM_CODE uint32_t get32(const uint8_t *src)
{
    return (uint32_t)src[0] | ((uint32_t)src[1] << 8U) |
           ((uint32_t)src[2] << 16U) | ((uint32_t)src[3] << 24U);
}

static CORE_RAM_CODE void put32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8U);
    dst[2] = (uint8_t)(value >> 16U);
    dst[3] = (uint8_t)(value >> 24U);
}

CORE_RAM_CODE uint16_t p2_link_crc16(const uint8_t *src, uint16_t length)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    /* Table-free byte recurrence for the MSB-first 0x1021 polynomial.
     * Equivalent update direction: avr-libc _crc_xmodem_update (BSD-3-Clause),
     * https://github.com/avrdudes/avr-libc/blob/main/include/util/crc16.h
     * Byte-fold reference: Zephyr crc16_itu_t (Apache-2.0),
     * https://github.com/zephyrproject-rtos/zephyr/blob/main/subsys/crc/crc16_sw.c
     * P2 retains its CCITT-FALSE initial value of 0xffff, not XMODEM's zero. */
    for(i = 0U; i < length; ++i)
    {
        uint8_t fold = (uint8_t)((crc >> 8U) ^ src[i]);
        fold = (uint8_t)(fold ^ (fold >> 4U));
        crc = (uint16_t)((crc << 8U) ^ ((uint16_t)fold << 12U) ^
                         ((uint16_t)fold << 5U) ^ fold);
    }
    return crc;
}

static CORE_RAM_CODE uint16_t local_credit(const p2_link_t *link)
{
    uint16_t value = link->io.tx_free(link->io.context);
    return value > P2_LINK_MAX_CREDIT ? P2_LINK_MAX_CREDIT : value;
}

static CORE_RAM_CODE uint32_t next_nonce(uint32_t value)
{
    ++value;
    return value == 0U ? 1U : value;
}

static CORE_RAM_CODE void restart_master(p2_link_t *link)
{
    link->master_epoch = next_nonce(link->master_epoch);
    link->slave_epoch = 0U;
    link->state = MASTER_HELLO;
    link->reply_offer = false;
    link->rekey_requested = false;
}

static CORE_RAM_CODE void commit_session(p2_link_t *link, uint32_t now_ms)
{
    if(link->ever_ready)
    {
        link->stats.dropped += link->pending_length;
        link->stats.dropped += link->io.rx_available(link->io.context);
        link->io.flush(link->io.context);
    }
    link->pending_length = 0U;
    link->pending_sent = false;
    link->tx_seq = 1U;
    link->rx_expected = 1U;
    link->rx_ack_valid = false;
    link->batch_waiting = false;
    link->rekey_requested = false;
    link->last_rx_ms = now_ms;
    link->ever_ready = true;
    link->state = LINK_READY;
    ++link->stats.session_changes;
}

bool p2_link_init(p2_link_t *link, bool master,
                  uint32_t boot_nonce, const p2_io_t *io)
{
    uint16_t i;
    uint8_t *clear = (uint8_t *)link;
    if(link == NULL || io == NULL || io->rx_available == NULL ||
       io->rx_read == NULL || io->tx_free == NULL || io->tx_write == NULL ||
       io->flush == NULL)
    {
        return false;
    }
    for(i = 0U; i < sizeof(*link); ++i) { clear[i] = 0U; }
    link->io.context = io->context;
    link->io.rx_available = io->rx_available;
    link->io.rx_read = io->rx_read;
    link->io.tx_free = io->tx_free;
    link->io.tx_write = io->tx_write;
    link->io.flush = io->flush;
    link->master = master;
    link->master_epoch = boot_nonce == 0U ? 1U : boot_nonce;
    link->nonce_counter = link->master_epoch;
    link->state = master ? MASTER_HELLO : SLAVE_LISTEN;
    link->tx_seq = 1U;
    link->rx_expected = 1U;
    return true;
}

#if APP_PROFILE == 3
bool p2_link_bind(p2_link_t *link, uint32_t pair_low, uint32_t pair_high)
{
    if(link == NULL || (pair_low | pair_high) == 0U ||
       (link->pair_low | link->pair_high) != 0U ||
       link->ever_ready || link->offer_valid || link->pending_length != 0U)
    {
        return false;
    }
    link->pair_low = pair_low;
    link->pair_high = pair_high;
    return true;
}
#endif

CORE_RAM_CODE bool p2_link_ready(const p2_link_t *link)
{
    return link->state == LINK_READY;
}

CORE_RAM_CODE void p2_link_tick(p2_link_t *link, uint32_t now_ms)
{
    /* A caller's sampled clock may precede an intervening receive callback.
     * Treat a timestamp a little in the future as unexpired, including wrap. */
    if(link->pending_length != 0U &&
       (int32_t)(now_ms - link->pending_since) >= (int32_t)PENDING_LIMIT_MS)
    {
#if defined(P2_DIAG_BUTTON) && P2_DIAG_BUTTON
        /* pending_length is already nonzero here. Observe before discarding. */
        if(link->ever_ready) { radio_p2_diag_link_fault(link, 3U, now_ms); }
#endif
        link->stats.dropped += link->pending_length;
        link->pending_length = 0U;
        link->pending_sent = false;
        if(link->master) { restart_master(link); }
        else { link->state = SLAVE_LISTEN; }
    }
    if((link->state == LINK_READY || link->state == MASTER_SYNC) &&
       (int32_t)(now_ms - link->last_rx_ms) >= (int32_t)LINK_LOST_MS)
    {
#if defined(P2_DIAG_BUTTON) && P2_DIAG_BUTTON
        /* Exclude startup and idle peer shutdown from the business trace. */
        if(link->ever_ready && (link->pending_length != 0U ||
                               link->io.rx_available(link->io.context) != 0U))
        {
            radio_p2_diag_link_fault(link, 2U, now_ms);
        }
#endif
        if(link->master) { restart_master(link); }
        else { link->state = SLAVE_LISTEN; }
    }
    if(link->tx_seq >= REKEY_SEQUENCE) { link->rekey_requested = true; }
}

CORE_RAM_CODE void p2_link_note_timeout(p2_link_t *link, uint32_t now_ms)
{
    ++link->stats.timeouts;
    p2_link_tick(link, now_ms);
}

static CORE_RAM_CODE void load_payload(p2_link_t *link, uint16_t room, uint32_t now_ms)
{
    uint16_t available = link->io.rx_available(link->io.context);
    uint16_t length;
    if(available == 0U) { link->batch_waiting = false; return; }
    if(!link->batch_waiting) { link->batch_since = now_ms; link->batch_waiting = true; }
    if(link->pending_length != 0U || link->peer_credit == 0U ||
       link->rekey_requested || (available < 64U && (int32_t)(now_ms - link->batch_since) < 2))
    {
        return;
    }
    length = available;
    if(length > P2_LINK_MAX_DATA) { length = P2_LINK_MAX_DATA; }
    if(length > link->peer_credit) { length = link->peer_credit; }
    if(length > room) { length = room; }
    if(length == 0U) { return; }
    length = link->io.rx_read(link->io.context, link->pending, length);
    if(length > P2_LINK_MAX_DATA || length > room) { ++link->stats.invalid; return; }
    link->pending_length = (uint8_t)length;
    link->pending_since = now_ms;
    link->pending_sent = false;
    link->batch_waiting = false;
}

CORE_RAM_CODE uint16_t p2_link_make_frame(p2_link_t *link, uint8_t *dst,
                                          uint16_t capacity, uint32_t now_ms)
{
    uint8_t type;
    uint8_t flags = link->master ? P2_LINK_MASTER_FLAG : 0U;
    uint16_t length = 0U;
    uint16_t i;
    uint16_t crc;
    uint32_t master;
    uint32_t slave;
    uint16_t credit;
#if APP_PROFILE == 3
    if((link->pair_low | link->pair_high) == 0U) { return 0U; }
#endif
    if(dst == NULL || capacity < P2_LINK_HEADER_SIZE + 2U) { return 0U; }
    p2_link_tick(link, now_ms);
    if(link->master && link->state == LINK_READY && link->rekey_requested &&
       link->pending_length == 0U)
    {
        restart_master(link);
    }
    master = link->master_epoch;
    slave = link->slave_epoch;
    if(link->master)
    {
        type = link->state == MASTER_HELLO ? P2_LINK_HELLO :
               (link->state == MASTER_SYNC ? P2_LINK_SYNC : P2_LINK_EXCHANGE);
    }
    else if(link->reply_offer)
    {
        type = P2_LINK_OFFER;
        master = link->offer_master;
        slave = link->offer_slave;
        link->reply_offer = false;
    }
    else
    {
        if(link->state != LINK_READY) { return 0U; }
        type = P2_LINK_EXCHANGE;
    }
    if(type == P2_LINK_EXCHANGE)
    {
        load_payload(link, (uint16_t)(capacity - P2_LINK_HEADER_SIZE - 2U), now_ms);
        length = link->pending_length;
        if(length + P2_LINK_HEADER_SIZE + 2U > capacity) { return 0U; }
        if(length != 0U)
        {
            flags |= P2_LINK_DATA_FLAG;
            if(link->pending_sent) { ++link->stats.retries; }
            link->pending_sent = true;
        }
        if(link->rx_ack_valid) { flags |= P2_LINK_ACK_FLAG; }
        if(link->rekey_requested) { flags |= P2_LINK_REKEY_FLAG; }
    }
    dst[0] = P2_LINK_VERSION;
    dst[1] = type;
    dst[2] = flags;
    dst[3] = 0U;
#if APP_PROFILE == 3
    put32(dst + 4U, link->pair_low);
    put32(dst + 8U, link->pair_high);
#else
    put32(dst + 4U, PAIR_LOW);
    put32(dst + 8U, PAIR_HIGH);
#endif
    put32(dst + 12U, master);
    put32(dst + 16U, slave);
    put32(dst + 20U, length != 0U ? link->tx_seq : 0U);
    put32(dst + 24U, (flags & P2_LINK_ACK_FLAG) ? link->rx_expected - 1U : 0U);
    credit = local_credit(link);
    dst[28] = (uint8_t)credit;
    dst[29] = (uint8_t)(credit >> 8U);
    dst[30] = (uint8_t)length;
    dst[31] = 0U;
    for(i = 0U; i < length; ++i) { dst[P2_LINK_HEADER_SIZE + i] = link->pending[i]; }
    length = (uint16_t)(length + P2_LINK_HEADER_SIZE);
    crc = p2_link_crc16(dst, length);
    dst[length] = (uint8_t)crc;
    dst[length + 1U] = (uint8_t)(crc >> 8U);
    return (uint16_t)(length + 2U);
}

CORE_RAM_CODE bool p2_link_accept(p2_link_t *link, const uint8_t *src,
                                  uint16_t length, uint32_t now_ms)
{
    uint8_t type;
    uint8_t flags;
    uint8_t payload;
    uint16_t credit;
    uint16_t crc;
    uint32_t master;
    uint32_t slave;
    uint32_t seq;
    uint32_t ack;
    if(src == NULL || length < P2_LINK_HEADER_SIZE + 2U || length > P2_LINK_MAX_FRAME)
    {
        goto invalid;
    }
    type = src[1]; flags = src[2]; payload = src[30];
    if(src[0] != P2_LINK_VERSION || src[3] != 0U || src[31] != 0U ||
       (flags & 0xF0U) != 0U || ((flags & P2_LINK_MASTER_FLAG) != 0U) == link->master ||
#if APP_PROFILE == 3
       (link->pair_low | link->pair_high) == 0U ||
       get32(src + 4U) != link->pair_low || get32(src + 8U) != link->pair_high ||
#else
       get32(src + 4U) != PAIR_LOW || get32(src + 8U) != PAIR_HIGH ||
#endif
       type < P2_LINK_HELLO || type > P2_LINK_EXCHANGE || payload > P2_LINK_MAX_DATA ||
       length != P2_LINK_HEADER_SIZE + payload + 2U)
    {
        goto invalid;
    }
    crc = (uint16_t)src[length - 2U] | (uint16_t)((uint16_t)src[length - 1U] << 8U);
    if(p2_link_crc16(src, (uint16_t)(length - 2U)) != crc) { goto invalid; }
    master = get32(src + 12U); slave = get32(src + 16U);
    seq = get32(src + 20U); ack = get32(src + 24U);
    credit = (uint16_t)src[28] | (uint16_t)((uint16_t)src[29] << 8U);
    if(master == 0U || credit > P2_LINK_MAX_CREDIT ||
       ((flags & P2_LINK_DATA_FLAG) != 0U) != (payload != 0U) ||
       ((flags & P2_LINK_DATA_FLAG) ? seq == 0U : seq != 0U) ||
       ((flags & P2_LINK_ACK_FLAG) ? ack == 0U : ack != 0U))
    {
        goto invalid;
    }
    if(type != P2_LINK_EXCHANGE && ((flags & ~P2_LINK_MASTER_FLAG) != 0U || payload != 0U))
    {
        goto invalid;
    }
    if(type == P2_LINK_HELLO)
    {
        if(link->master || slave != 0U) { goto invalid; }
        if(!link->offer_valid || master != link->offer_master)
        {
            link->nonce_counter = next_nonce(link->nonce_counter);
            link->offer_master = master;
            link->offer_slave = link->nonce_counter;
            link->offer_valid = true;
        }
        link->reply_offer = true;
        return true;
    }
    if(slave == 0U) { goto invalid; }
    if(type == P2_LINK_OFFER)
    {
        if(!link->master || link->state != MASTER_HELLO || master != link->master_epoch)
        {
            goto invalid;
        }
        link->slave_epoch = slave;
        link->peer_credit = credit;
        link->state = MASTER_SYNC;
        link->last_rx_ms = now_ms;
        return true;
    }
    if(type == P2_LINK_SYNC)
    {
        if(link->master) { goto invalid; }
        if(link->state == LINK_READY && master == link->master_epoch && slave == link->slave_epoch)
        {
            link->peer_credit = credit;
            link->last_rx_ms = now_ms;
            return true;
        }
        if(!link->offer_valid || master != link->offer_master || slave != link->offer_slave)
        {
            goto invalid;
        }
        link->master_epoch = master;
        link->slave_epoch = slave;
        link->offer_valid = false;
        link->reply_offer = false;
        commit_session(link, now_ms);
        link->peer_credit = credit;
        return true;
    }
    if(master != link->master_epoch || slave != link->slave_epoch) { goto invalid; }
    if(link->master && link->state == MASTER_SYNC) { commit_session(link, now_ms); }
    if(link->state != LINK_READY) { goto invalid; }
    link->peer_credit = credit;
    link->last_rx_ms = now_ms;
    if((flags & P2_LINK_ACK_FLAG) && link->pending_length != 0U && ack == link->tx_seq)
    {
        link->stats.tx_bytes += link->pending_length;
        link->pending_length = 0U;
        link->pending_sent = false;
        ++link->tx_seq;
    }
    if(flags & P2_LINK_REKEY_FLAG) { link->rekey_requested = true; }
    if(payload != 0U)
    {
        if(seq == link->rx_expected)
        {
            if(local_credit(link) >= payload &&
               link->io.tx_write(link->io.context, src + P2_LINK_HEADER_SIZE, payload))
            {
                link->stats.rx_bytes += payload;
                ++link->rx_expected;
                link->rx_ack_valid = true;
            }
            else { ++link->stats.backpressure; }
        }
        else if(link->rx_ack_valid && seq == link->rx_expected - 1U)
        {
            ++link->stats.duplicates;
        }
        else
        {
            ++link->stats.invalid;
            link->rekey_requested = true;
        }
    }
    return true;
invalid:
    ++link->stats.invalid;
    return false;
}
