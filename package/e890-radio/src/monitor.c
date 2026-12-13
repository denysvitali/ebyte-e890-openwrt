// SPDX-License-Identifier: GPL-2.0-only
#include "monitor.h"
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* IF0..7 are multi-SF, IF8 is SF7/BW250. TTN lorawan-frequency-plans, plus AS923-1 from
 * Semtech's global_conf.json.sx1250.AS923.USB. Centers and channels in Hz. */
static const struct channel_plan presets[] = {
    { "EU868", {867500000, 868500000},
      {868100000, 868300000, 868500000, 867100000, 867300000, 867500000, 867700000, 867900000,
       868300000}, .count = 9 },
    { "US915", {902700000, 903400000},
      {902300000, 902500000, 902700000, 902900000, 903100000, 903300000, 903500000, 903700000}, .count = 8 },
    { "AU915", {915600000, 916300000},
      {915200000, 915400000, 915600000, 915800000, 916000000, 916200000, 916400000, 916600000}, .count = 8 },
    { "AS923", {922300000, 923100000},
      {922000000, 922200000, 922400000, 922600000, 922800000, 923000000, 923200000, 923400000}, .count = 8 },
    { "IN865", {865200000, 866385000},
      {865062500, 865402500, 865985000, 865232500, 866185000, 866385000, 866585000, 866785000}, .count = 8 },
    { "KR920", {922400000, 923000000},
      {922100000, 922300000, 922500000, 922700000, 922900000, 923100000, 923300000}, .count = 7 },
    { "RU864", {864500000, 869000000},
      {868900000, 869100000, 864100000, 864300000, 864500000, 864700000, 864900000}, .count = 7 },
};

bool select_plan(struct channel_plan *plan, const char *name, const char *band, const char *public)
{
    if (strlen(band) != 1 || *band < '1' || *band > '8' ||
        (strcmp(public, "0") && strcmp(public, "1")))
        return false;
    for (unsigned i = 0; i < sizeof presets / sizeof presets[0]; ++i) {
        if (strcmp(presets[i].name, name))
            continue;
        *plan = presets[i];
        plan->public = *public == '1';
        plan->subband = 1;
        if (!strcmp(name, "US915") || !strcmp(name, "AU915")) {
            plan->subband = *band - '0';
            int shift = (plan->subband - 1) * 1600000;
            for (unsigned j = 0; j < 2; ++j)
                plan->center[j] += shift;
            for (unsigned j = 0; j < plan->count; ++j)
                plan->hz[j] += shift;
        }
        return true;
    }
    return false;
}

int rf_chain(const struct channel_plan *plan, unsigned index)
{
    int hz = plan->hz[index];
    return abs(hz - plan->center[1]) < abs(hz - plan->center[0]);
}

/* These are raw register values. Packet RSSI calibration does not apply. */
void add_diagnostics(struct diagnostics *d, bool modem, int a, int b, int sync,
                     int payload, int good)
{
    const int values[] = {a, b};
    for (unsigned i = 0; i < 2; ++i) {
        if (!d->samples || values[i] < d->min[i])
            d->min[i] = values[i];
        if (!d->samples || values[i] > d->max[i])
            d->max[i] = values[i];
    }
    ++d->samples;
    d->available = true;
    d->modem = modem;
    d->sync_errors = sync;
    d->payload_errors = payload;
    d->good = good;
}

/* crc is 1 for OK, -1 for bad and 0 for a frame without CRC. */
void add_sample(struct monitor *m, unsigned now, unsigned index, int crc, unsigned sf,
                float rssi, float snr)
{
    if (index >= m->plan.count || sf < 5 || sf > 12 || (index == SERVICE_IF && sf != 7))
        return;
    struct counts *groups[] = { &m->total, &m->channel[index] };
    for (unsigned i = 0; i < 2; ++i) {
        struct counts *c = groups[i];
        c->received++;
        c->valid += crc == 1;
        c->invalid += crc == -1;
        c->no_crc += crc == 0;
        c->sf = sf;
        c->rssi = rssi;
        c->snr = snr;
    }
    unsigned minute = now / 60;
    unsigned slot = minute % MINUTES;
    if (m->recent[slot].minute != minute) {
        m->recent[slot].minute = minute;
        m->recent[slot].count = 0;
    }
    ++m->recent[slot].count;
    m->last = now;
    m->by_sf[sf - 5]++;
}

static void write_counts(FILE *out, const struct counts *c)
{
    fprintf(out, ",\"received\":%" PRIu64 ",\"valid\":%" PRIu64
            ",\"invalid\":%" PRIu64 ",\"no_crc\":%" PRIu64,
            c->received, c->valid, c->invalid, c->no_crc);
    if (!c->received) {
        fputs(",\"last_sf\":null,\"last_rssi\":null,\"last_snr\":null", out);
        return;
    }
    fprintf(out, ",\"last_sf\":%u,\"last_rssi\":", c->sf);
    if (isfinite(c->rssi)) fprintf(out, "%.1f", c->rssi); else fputs("null", out);
    fputs(",\"last_snr\":", out);
    if (isfinite(c->snr)) fprintf(out, "%.1f", c->snr); else fputs("null", out);
}

/* All strings in the JSON are internal literals, including the preset name. */
void write_stats(FILE *out, const struct monitor *m, unsigned now, const char *state,
                 const char *error)
{
    const struct channel_plan *p = &m->plan;
    fprintf(out, "{\"state\":\"%s\",\"error\":\"%s\",\"region\":\"%s\","
            "\"subband\":%u,\"public\":%s,\"version\":%d,\"model\":\"%s\","
            "\"uptime\":%u,\"last_age\":",
            state, error, p->name ? p->name : "", p->subband, p->public ? "true" : "false",
            m->revision, m->model ? m->model : "", m->started ? now - m->started : 0);
    if (m->total.received) fprintf(out, "%u", now - m->last); else fputs("null", out);
    write_counts(out, &m->total);
    fprintf(out, ",\"recording\":%s,\"history_error\":%s",
            m->recording ? "true" : "false", m->history_error ? "true" : "false");
    const struct diagnostics *d = &m->diag;
    fputs(",\"diagnostics\":", out);
    if (d->available)
        fprintf(out, "{\"modem\":%s,\"samples\":%u,\"a_min\":%d,\"a_max\":%d,"
                "\"b_min\":%d,\"b_max\":%d,\"sync_errors\":%d,\"payload_errors\":%d,"
                "\"good\":%d,\"fetched\":%" PRIu64 "}",
                d->modem ? "true" : "false", d->samples, d->min[0], d->max[0],
                d->min[1], d->max[1], d->sync_errors, d->payload_errors, d->good, d->fetched);
    else
        fputs("null", out);
    fputs(",\"channels\":[", out);
    for (unsigned i = 0; i < p->count; ++i) {
        fprintf(out, "%s{\"hz\":%d", i ? "," : "", p->hz[i]);
        if (i == SERVICE_IF)
            fputs(",\"bandwidth\":250,\"sf\":7", out);
        else
            fputs(",\"bandwidth\":125", out);
        write_counts(out, &m->channel[i]);
        fputc('}', out);
    }
    fputs("],\"sf\":[", out);
    for (unsigned i = 0; i < 8; ++i)
        fprintf(out, "%s%" PRIu64, i ? "," : "", m->by_sf[i]);
    fputs("],\"minutes\":[", out);
    for (int age = MINUTES - 1; age >= 0; --age) {
        unsigned minute = now / 60 - age;
        unsigned slot = minute % MINUTES;
        unsigned count = m->recent[slot].minute == minute ? m->recent[slot].count : 0;
        fprintf(out, "%s%u", age == MINUTES - 1 ? "" : ",", count);
    }
    fputs("]}\n", out);
}
