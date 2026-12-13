// SPDX-License-Identifier: GPL-2.0-only
#include "history.h"
#include <assert.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    struct monitor m = {0};
    struct stat st;
    uint8_t bytes[256];
    for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = i;
    assert(select_plan(&m.plan, "EU868", "1", "1"));
    history_clear();
    history_add(&m, 0, 1, 0, bytes, 256);
    assert(history_publish() && stat(HISTORY_PATH, &st) != 0);
    for (unsigned i = 1; i <= HISTORY_LIMIT + 2; ++i) {
        int crc = (int)(i % 3) - 1;
        add_sample(&m, i, SERVICE_IF, crc, 7, -92.5, NAN);
        history_add(&m, SERVICE_IF, crc, 1700000000 + i, bytes, i == 3 ? 0 : 255);
        if (i == 3) assert(history_publish());
    }
    assert(history_publish());
    assert(!stat(HISTORY_PATH, &st) && (st.st_mode & 0777) == 0600);
    write_stats(stdout, &m, 200, "running", "");
    FILE *in = fopen(HISTORY_PATH, "r");
    assert(in);
    int ch;
    while ((ch = fgetc(in)) != EOF) putchar(ch);
    fclose(in);
    history_clear();
    assert(history_publish() && stat(HISTORY_PATH, &st) != 0);
}
