// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define SERVICE_IF 8
#define CHANNELS (SERVICE_IF + 1)
#define MINUTES 15

struct channel_plan {
    const char *name;
    int center[2];
    int hz[CHANNELS];
    unsigned count;
    unsigned subband;
    bool public;
};

struct counts {
    uint64_t received, valid, invalid, no_crc;
    unsigned sf;
    float rssi, snr;
};

struct diagnostics {
    bool available, modem;
    unsigned samples;
    int min[2], max[2], sync_errors, payload_errors, good;
    uint64_t fetched;
};

struct monitor {
    struct channel_plan plan;
    const char *model;
    int revision;
    unsigned started, last;
    bool recording, history_error;
    struct counts total, channel[CHANNELS];
    struct diagnostics diag;
    uint64_t by_sf[8];
    struct { unsigned minute, count; } recent[MINUTES];
};

bool select_plan(struct channel_plan *plan, const char *name, const char *band, const char *public);
int rf_chain(const struct channel_plan *plan, unsigned index);
void add_diagnostics(struct diagnostics *d, bool modem, int a, int b, int sync,
                     int payload, int good);
void add_sample(struct monitor *m, unsigned now, unsigned index, int crc, unsigned sf,
                float rssi, float snr);
void write_stats(FILE *out, const struct monitor *m, unsigned now, const char *state,
                 const char *error);
