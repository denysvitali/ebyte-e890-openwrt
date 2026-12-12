// SPDX-License-Identifier: GPL-2.0-only
/* One outstanding, timestamped EU868 packet. Called under the radio lock. */
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <uci.h>
#include <unistd.h>
#include "downlink.h"
#include "txparse.h"

#ifndef TX_CONFIG
#define TX_CONFIG "/etc/config/e890_tx"
#endif
#ifndef TX_HOLDOFF
#define TX_HOLDOFF "/var/run/e890-tx.until"
#endif

struct profile {
    struct lgw_tx_gain_lut_s gain;
    int antenna, limit, duty;
    unsigned count;
    uint32_t hz[9];
};

static struct profile tx;
static bool armed, pending;
static unsigned sent;
static uint32_t scheduled;

static int number(const char *s, int max)
{
    if (!s || !*s || strlen(s) > 9 || strspn(s, "0123456789") != strlen(s))
        return -1;
    int n = strtol(s, NULL, 10);
    return n <= max ? n : -1;
}

static bool read_profile(struct uci_context *ctx, struct profile *p)
{
    struct uci_package *pkg;
    if (uci_load(ctx, TX_CONFIG, &pkg) != UCI_OK)
        return false;
    struct uci_section *s = uci_lookup_section(ctx, pkg, "main");
    if (!s || strcmp(s->type, "transmitter"))
        return false;
    const char *enabled = uci_lookup_option_string(ctx, s, "enabled");
    const char *region = uci_lookup_option_string(ctx, s, "region");
    if (!enabled || strcmp(enabled, "1") || !region || strcmp(region, "EU868"))
        return false;
    p->antenna = number(uci_lookup_option_string(ctx, s, "antenna_gain"), 14);
    p->limit = number(uci_lookup_option_string(ctx, s, "max_eirp"), 14);
    p->duty = number(uci_lookup_option_string(ctx, s, "duty_permille"), 10);
    if (p->antenna < 0 || p->limit < p->antenna || p->duty < 1)
        return false;
    struct uci_option *freq = uci_lookup_option(ctx, s, "frequency");
    struct uci_option *gain = uci_lookup_option(ctx, s, "gain");
    if (!freq || freq->type != UCI_TYPE_LIST || !gain || gain->type != UCI_TYPE_LIST)
        return false;
    struct uci_element *e;
    uci_foreach_element(&freq->v.list, e) {
        int hz = number(e->name, 869525000);
        if (!eu868_channel(hz) || p->count >= sizeof p->hz / sizeof p->hz[0])
            return false;
        p->hz[p->count++] = hz;
    }
    int previous = -1;
    uci_foreach_element(&gain->v.list, e) {
        char row[32];
        if (p->gain.size >= TX_GAIN_LUT_SIZE_MAX || strlen(e->name) >= sizeof row)
            return false;
        char *rest = strcpy(row, e->name);
        int power = number(strsep(&rest, ":"), p->limit - p->antenna);
        int pa = number(strsep(&rest, ":"), 1);
        int index = number(rest, 22);
        if (power <= previous || pa < 0 || index < 0)
            return false;
        previous = power;
        p->gain.lut[p->gain.size++] = (struct lgw_tx_gain_s) {
            .rf_power = power, .pa_gain = pa, .pwr_idx = index, .mix_gain = 5
        };
    }
    return p->gain.size && p->count;
}

static bool load_profile(struct profile *p)
{
    struct uci_context *ctx = uci_alloc_context();
    if (!ctx)
        return false;
    bool valid = read_profile(ctx, p);
    uci_free_context(ctx);
    return valid;
}

bool downlink_profile(void)
{
    struct profile p = {0};
    return load_profile(&p);
}

bool downlink_configure(void)
{
    tx = (struct profile){0};
    armed = load_profile(&tx) && !lgw_txgain_setconf(0, &tx.gain);
    return armed;
}

bool downlink_ready(void)
{
    return armed;
}

unsigned downlink_sent(void)
{
    return sent;
}

/* On a missed trigger, stop the HAL before the hardware timer wraps. */
bool downlink_poll(void)
{
    if (!pending)
        return true;
    uint8_t status;
    uint32_t now;
    if (lgw_status(0, TX_STATUS, &status))
        return false;
    if (status == TX_SCHEDULED)
        return !lgw_get_instcnt(&now) && (int32_t)(now - scheduled) < 100000;
    if (status != TX_EMITTING && status != TX_FREE)
        return false;
    if (status == TX_EMITTING)
        ++sent;
    pending = false;
    return true;
}

/* Reserve across service restarts before submitting to the HAL. Even a
 * failed send retains its reservation. No wall clock or flash writes. */
static const char *reserve(unsigned delay_us, unsigned airtime_ms)
{
    struct timespec now;
    if (!airtime_ms || clock_gettime(CLOCK_MONOTONIC, &now))
        return "TX_FAIL";
    uint64_t start = (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000 + delay_us / 1000;
    FILE *in = fopen(TX_HOLDOFF, "r");
    if (in) {
        uint64_t until;
        bool valid = fscanf(in, "%" SCNu64, &until) == 1 &&
                     fgetc(in) == '\n' && fgetc(in) == EOF && !ferror(in);
        fclose(in);
        if (!valid)
            return "TX_FAIL";
        if (start < until)
            return "COLLISION_PACKET";
    } else if (errno != ENOENT) {
        return "TX_FAIL";
    }
    /* HAL rounds to milliseconds. Include a margin and round up. */
    uint64_t until = start + ((airtime_ms + 2ULL) * 1000 + tx.duty - 1) / tx.duty;
    char tmp[] = TX_HOLDOFF ".XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0)
        return "TX_FAIL";
    int n = dprintf(fd, "%" PRIu64 "\n", until);
    if (close(fd) || n <= 0 || rename(tmp, TX_HOLDOFF)) {
        unlink(tmp);
        return "TX_FAIL";
    }
    return NULL;
}

const char *downlink_handle(const char *json, size_t len)
{
    if (!armed)
        return "TX_FAIL";
    struct lgw_pkt_tx_s pkt = {0};
    const char *error = parse_downlink(json, len, &pkt);
    if (strcmp(error, "NONE"))
        return error;
    unsigned i = 0;
    while (i < tx.count && tx.hz[i] != pkt.freq_hz)
        ++i;
    if (i == tx.count)
        return "TX_FREQ";
    /* Interpret the request as EIRP. Never approximate a missing LUT row. */
    pkt.rf_power -= tx.antenna;
    for (i = 0; i < tx.gain.size; ++i)
        if (pkt.rf_power == tx.gain.lut[i].rf_power)
            break;
    if (i == tx.gain.size)
        return "TX_POWER";
    if (pending)
        return "COLLISION_PACKET";
    uint32_t now;
    uint8_t status;
    if (lgw_status(0, TX_STATUS, &status) || lgw_get_instcnt(&now))
        return "TX_FAIL";
    int32_t delay = (int32_t)(pkt.count_us - now);
    if (delay < 80000)
        return "TOO_LATE";
    if (delay > 10000000)
        return "TOO_EARLY";
    if (status != TX_FREE)
        return "COLLISION_PACKET";
    error = reserve(delay, lgw_time_on_air(&pkt));
    if (error)
        return error;
    if (lgw_get_instcnt(&now) || (int32_t)(pkt.count_us - now) < 50000)
        return "TOO_LATE";
    if (lgw_send(&pkt))
        return "TX_FAIL";
    scheduled = pkt.count_us;
    pending = true;
    return "NONE";
}
