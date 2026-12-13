// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include "history.h"
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef HISTORY_PATH
#define HISTORY_PATH "/var/run/e890-history.json"
#endif

/* Format each frame once. Keep even a full ring off the receiver stack. */
static char rows[HISTORY_LIMIT][768];
static unsigned head, count;
static bool dirty;

void history_clear(void)
{
    head = count = 0;
    dirty = false;
    memset(rows, 0, sizeof rows);
    unlink(HISTORY_PATH);
}

void history_add(const struct monitor *m, unsigned index, int crc, time_t timestamp,
                 const uint8_t *payload, size_t size)
{
    if (size > 255 || index >= m->plan.count)
        return;
    static const char digits[] = "0123456789ABCDEF";
    char hex[511], rssi[24] = "null", snr[24] = "null";
    for (size_t i = 0; i < size; ++i) {
        hex[2*i] = digits[payload[i] >> 4];
        hex[2*i+1] = digits[payload[i] & 15];
    }
    hex[2*size] = 0;
    const struct counts *c = &m->total;
    if (isfinite(c->rssi)) snprintf(rssi, sizeof rssi, "%.1f", c->rssi);
    if (isfinite(c->snr)) snprintf(snr, sizeof snr, "%.1f", c->snr);
    int n = snprintf(rows[head], sizeof rows[head],
                     "{\"id\":%" PRIu64 ",\"time\":%jd,\"hz\":%d,\"bandwidth\":%d,"
                     "\"sf\":%u,\"crc\":%d,\"rssi\":%s,\"snr\":%s,\"hex\":\"%s\"}",
                     c->received, (intmax_t)timestamp, m->plan.hz[index],
                     index == SERVICE_IF ? 250 : 125, c->sf, crc, rssi, snr, hex);
    if (n < 0 || (size_t)n >= sizeof rows[head]) {
        history_clear();
        return;
    }
    head = (head + 1) % HISTORY_LIMIT;
    if (count < HISTORY_LIMIT) count++;
    dirty = true;
}

bool history_publish(void)
{
    if (!dirty) return true;
    char temp[] = HISTORY_PATH ".XXXXXX";
    int fd = mkstemp(temp);
    if (fd < 0) return false;
    FILE *out = fdopen(fd, "w");
    if (out) {
        fputc('[', out);
        for (unsigned i = 0; i < count; ++i) {
            if (i) fputc(',', out);
            fputs(rows[(head + HISTORY_LIMIT - 1 - i) % HISTORY_LIMIT], out);
        }
        fputs("]\n", out);
        int failed = ferror(out);
        if (!fclose(out) && !failed && !rename(temp, HISTORY_PATH)) {
            dirty = false;
            return true;
        }
    } else {
        close(fd);
    }
    unlink(temp);
    return false;
}
