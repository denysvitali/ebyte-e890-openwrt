// SPDX-License-Identifier: GPL-2.0-only
/* Opt-in Semtech UDP v2 upstream only. Never retain payloads for retries. */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <libubox/utils.h>
#include <math.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>
#include <uci.h>
#include <unistd.h>
#include "uplink.h"

#ifndef UPLINK_CONFIG
#define UPLINK_CONFIG "/etc/config/e890_forward"
#endif
#ifndef UPLINK_STATUS
#define UPLINK_STATUS "/var/run/e890-forward.json"
#endif
#define ACK_TIMEOUT 5
#define SLOTS 256

static struct {
    bool enabled, resolving;
    char host[254];
    uint8_t eui[8];
    unsigned port, crc, interval;
    pthread_t resolver;
    int fd;
    unsigned retry, report, snapshot;
    unsigned sent, acked, failed, rxnb, rxok, rxfw;
    struct { unsigned expires; uint16_t token; } pending[SLOTS];
} up = { .fd = -1 };

static unsigned seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

static unsigned number(const char *s, unsigned fallback, unsigned min, unsigned max)
{
    if (!s)
        return fallback;
    if (!*s || strlen(s) > 5 || strspn(s, "0123456789") != strlen(s))
        return 0;
    unsigned n = strtoul(s, NULL, 10);
    return n >= min && n <= max ? n : 0;
}

static void configure(struct uci_context *ctx)
{
    struct uci_package *pkg;
    /* Absolute path reads only committed UCI settings. */
    if (uci_load(ctx, UPLINK_CONFIG, &pkg) != UCI_OK)
        return;
    struct uci_section *s = uci_lookup_section(ctx, pkg, "main");
    if (!s)
        return;
    const char *enabled = uci_lookup_option_string(ctx, s, "enabled");
    const char *host = uci_lookup_option_string(ctx, s, "host");
    const char *eui = uci_lookup_option_string(ctx, s, "eui");
    if (!enabled || strcmp(enabled, "1") || !host || !*host || strlen(host) >= sizeof up.host ||
        strspn(host, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-") != strlen(host) ||
        !eui || strlen(eui) != 16 || strspn(eui, "0123456789abcdefABCDEF") != 16)
        return;
    up.port = number(uci_lookup_option_string(ctx, s, "port"), 1700, 1, 65535);
    up.crc = number(uci_lookup_option_string(ctx, s, "crc"), 1, 1, 7);
    up.interval = number(uci_lookup_option_string(ctx, s, "interval"), 30, 10, 3600);
    for (unsigned i = 0; i < 8; ++i) {
        char byte[] = { eui[i*2], eui[i*2+1], 0 };
        up.eui[i] = strtoul(byte, NULL, 16);
    }
    strcpy(up.host, host);
    up.enabled = up.port && up.crc && up.interval;
}

/* Never block concentrator polling on a DNS lookup. */
static void *resolve(void *unused)
{
    (void)unused;
    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_DGRAM };
    struct addrinfo *result = NULL;
    if (getaddrinfo(up.host, NULL, &hints, &result))
        return NULL;
    return result;
}

static int connect_to(struct in_addr addr)
{
    uint32_t ip = ntohl(addr.s_addr);
    if (!ip || ip >= 0xe0000000)
        return -1;
    struct sockaddr_in peer = { .sin_family = AF_INET, .sin_addr = addr,
                                .sin_port = htons(up.port) };
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&peer, sizeof peer)) {
        close(fd);
        return -1;
    }
    return fd;
}

static void open_socket(unsigned now)
{
    struct in_addr addr;
    if (up.resolving) {
        void *result;
        if (pthread_tryjoin_np(up.resolver, &result))
            return;
        up.resolving = false;
        if (result) {
            struct addrinfo *info = result;
            up.fd = connect_to(((struct sockaddr_in *)info->ai_addr)->sin_addr);
            freeaddrinfo(info);
        }
    } else if (inet_pton(AF_INET, up.host, &addr) == 1) {
        up.fd = connect_to(addr);
    } else if (!pthread_create(&up.resolver, NULL, resolve, NULL)) {
        up.resolving = true;
        return;
    }
    if (up.fd < 0) {
        ++up.failed;
        up.retry = now + 30;
    }
}

/* Header is version, token, PUSH_DATA, then the eight EUI octets. */
static bool push(const char *body, int size, size_t capacity)
{
    uint8_t datagram[768];
    uint16_t token;
    if (up.fd < 0 || size <= 0 || (size_t)size >= capacity ||
        (size_t)size > sizeof datagram - 12 ||
        getrandom(&token, sizeof token, GRND_NONBLOCK) != sizeof token)
        goto failed;
    unsigned i = 0;
    while (up.pending[token % SLOTS].expires) {
        ++token;
        if (++i == SLOTS)
            goto failed;
    }
    datagram[0] = 2;
    datagram[1] = token >> 8;
    datagram[2] = token;
    datagram[3] = 0;
    memcpy(datagram + 4, up.eui, 8);
    memcpy(datagram + 12, body, size);
    if (send(up.fd, datagram, size + 12, 0) != size + 12)
        goto failed;
    up.pending[token % SLOTS].token = token;
    up.pending[token % SLOTS].expires = seconds() + ACK_TIMEOUT;
    ++up.sent;
    return true;
failed:
    ++up.failed;
    return false;
}

void uplink_receive(const struct lgw_pkt_rx_s *pkt)
{
    if (!up.enabled || pkt->modulation != MOD_LORA)
        return;
    int crc;
    switch (pkt->status) {
    case STAT_CRC_OK: crc = 1; ++up.rxok; break;
    case STAT_CRC_BAD: crc = -1; break;
    case STAT_NO_CRC: crc = 0; break;
    default: return;
    }
    ++up.rxnb;
    if (!(up.crc & (crc == 1 ? 1 : crc == -1 ? 2 : 4)))
        return;
    static const char *const rates[] = { "OFF", "4/5", "4/6", "4/7", "4/8" };
    unsigned bw = pkt->bandwidth == BW_125KHZ ? 125 : pkt->bandwidth == BW_250KHZ ? 250 :
                  pkt->bandwidth == BW_500KHZ ? 500 : 0;
    char data[B64_ENCODE_LEN(sizeof pkt->payload)], body[720];
    if (pkt->size > sizeof pkt->payload || !bw || pkt->coderate > CR_LORA_4_8 ||
        pkt->datarate < 5 || pkt->datarate > 12 || !isfinite(pkt->snr) ||
        !isfinite(pkt->rssic) || !isfinite(pkt->rssis) ||
        b64_encode(pkt->payload, pkt->size, data, sizeof data) < 0) {
        ++up.failed;
        return;
    }
    int n = snprintf(body, sizeof body,
        "{\"rxpk\":[{\"tmst\":%u,\"freq\":%u.%06u,\"chan\":%u,\"rfch\":%u,\"mid\":%u,"
        "\"stat\":%d,\"modu\":\"LORA\",\"datr\":\"SF%uBW%u\",\"codr\":\"%s\","
        "\"rssi\":%.0f,\"rssis\":%.0f,\"lsnr\":%.1f,\"foff\":%d,\"size\":%u,\"data\":\"%s\"}]}",
        pkt->count_us, pkt->freq_hz / 1000000, pkt->freq_hz % 1000000,
        pkt->if_chain, pkt->rf_chain, pkt->modem_id, crc, pkt->datarate, bw,
        rates[pkt->coderate], pkt->rssic, pkt->rssis, pkt->snr, pkt->freq_offset, pkt->size, data);
    if (push(body, n, sizeof body))
        ++up.rxfw;
}

static void report(void)
{
    char body[256], stamp[32];
    time_t t = time(NULL);
    struct tm utc;
    if (!gmtime_r(&t, &utc) || !strftime(stamp, sizeof stamp, "%F %T GMT", &utc))
        return;
    int n = snprintf(body, sizeof body,
        "{\"stat\":{\"time\":\"%s\",\"rxnb\":%u,\"rxok\":%u,\"rxfw\":%u,"
        "\"ackr\":%.1f,\"dwnb\":0,\"txnb\":0}}",
        stamp, up.rxnb, up.rxok, up.rxfw, up.sent ? 100.0 * up.acked / up.sent : 0.);
    if (push(body, n, sizeof body))
        up.rxnb = up.rxok = up.rxfw = 0;
}

static void snapshot(void)
{
    char tmp[] = UPLINK_STATUS ".XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0)
        return;
    int n = dprintf(fd, "{\"active\":%s,\"sent\":%u,\"acked\":%u,\"failed\":%u}\n",
                    up.fd >= 0 ? "true" : "false", up.sent, up.acked, up.failed);
    if (close(fd) || n < 0 || rename(tmp, UPLINK_STATUS))
        unlink(tmp);
}

void uplink_init(void)
{
    struct uci_context *ctx = uci_alloc_context();
    if (ctx) {
        configure(ctx);
        uci_free_context(ctx);
    }
    uplink_poll();
}

void uplink_poll(void)
{
    if (!up.enabled)
        return;
    unsigned now = seconds();
    if (up.fd < 0 && now >= up.retry)
        open_socket(now);
    /* Only exact PUSH_ACK responses from the connected peer are accepted. */
    for (int i = 0; up.fd >= 0 && i < 32; ++i) {
        uint8_t ack[5];
        ssize_t n = recv(up.fd, ack, sizeof ack, 0);
        if (n < 0)
            break;
        if (n != 4 || ack[0] != 2 || ack[3] != 1)
            continue;
        uint16_t token = (ack[1] << 8) | ack[2];
        unsigned slot = token % SLOTS;
        if (up.pending[slot].token == token && up.pending[slot].expires > now) {
            ++up.acked;
            up.pending[slot].expires = 0;
        }
    }
    for (unsigned i = 0; i < SLOTS; ++i) {
        if (up.pending[i].expires && up.pending[i].expires <= now) {
            up.pending[i].expires = 0;
            ++up.failed;
        }
    }
    if (up.fd >= 0 && now >= up.report) {
        report();
        up.report = now + up.interval;
    }
    if (now >= up.snapshot) {
        snapshot();
        up.snapshot = now + 2;
    }
}
