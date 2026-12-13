// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "monitor.h"
#include <time.h>

#define HISTORY_LIMIT 128

void history_clear(void);
void history_add(const struct monitor *m, unsigned index, int crc, time_t timestamp,
                 const uint8_t *payload, size_t size);
bool history_publish(void);
