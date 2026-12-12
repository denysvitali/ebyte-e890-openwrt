// SPDX-License-Identifier: GPL-2.0-only
/* Synthetic metadata only. The tests use no HAL, RF hardware, keys or frames. */
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "monitor.h"

int main(void)
{
    struct monitor m = {0};
    struct channel_plan *p = &m.plan;
    const char *regions[] = {"EU868", "US915", "AU915", "AS923", "IN865", "KR920", "RU864"};
    for (unsigned i = 0; i < sizeof regions / sizeof regions[0]; ++i) {
        for (char b = '1'; b <= '8'; ++b) {
            char band[] = {b, 0};
            assert(select_plan(p, regions[i], band, "0"));
            assert(!p->public && !strcmp(p->name, regions[i]));
            assert(p->count == (i == 0 ? 9 : i < 5 ? 8 : 7));
            if (i == 1 || i == 2) {
                int start = i == 1 ? 902300000 : 915200000;
                assert(p->hz[0] == start + (b - '1') * 1600000);
                assert(p->hz[7] == p->hz[0] + 1400000);
            } else {
                assert(p->subband == 1);
            }
            for (unsigned j = 0; j < p->count; ++j) {
                int chain = rf_chain(p, j);
                assert(abs(p->hz[j] - p->center[chain]) <= 400000);
                for (unsigned k = 0; k < j && j < SERVICE_IF; ++k)
                    assert(p->hz[j] != p->hz[k]);
            }
        }
    }
    assert(!select_plan(p, "unknown", "1", "1"));
    assert(!select_plan(p, "EU868", "1", "2"));
    assert(!select_plan(p, "US915", "0", "1"));
    assert(!select_plan(p, "AU915", "9", "0"));
    assert(!select_plan(p, "US915", "1a", "0"));
    assert(select_plan(p, "EU868", "1", "1"));
    assert(p->hz[0] == 868100000 && p->hz[7] == 867900000);
    assert(p->hz[SERVICE_IF] == 868300000 && rf_chain(p, SERVICE_IF) == 1);
    m.started = 10;
    write_stats(stdout, &m, 10, "running", "");
    add_diagnostics(&m.diag, true, 98, 101, 1, 0, 255);
    add_diagnostics(&m.diag, true, 103, 97, 2, 1, 0);
    m.diag.fetched = 5;
    add_sample(&m, 20, 0, 1, 5, -100, -1.5);
    add_sample(&m, 22, 0, -1, 12, -121, -12);
    add_sample(&m, 23, 1, 0, 7, NAN, INFINITY);
    add_sample(&m, 25, 2, 1, 7, -96.5, 6);
    add_sample(&m, 26, 8, 1, 12, -80, 5);
    add_sample(&m, 26, 2, 1, 13, -80, 5);
    write_stats(stdout, &m, 32, "running", "");
    write_stats(stdout, &m, 905, "running", "");
    add_sample(&m, 909, 0, 1, 7, -112, 4);
    write_stats(stdout, &m, 970, "running", "");
    add_sample(&m, 980, SERVICE_IF, 1, 7, -95, 7);
    write_stats(stdout, &m, 980, "running", "");
}
