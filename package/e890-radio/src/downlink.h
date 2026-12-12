// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>

bool downlink_profile(void);
bool downlink_configure(void);
bool downlink_ready(void);
const char *downlink_handle(const char *json, size_t len);
bool downlink_poll(void);
unsigned downlink_sent(void);
