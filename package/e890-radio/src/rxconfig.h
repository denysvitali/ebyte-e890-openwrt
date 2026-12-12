// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "monitor.h"

#define RADIO_PORT "/dev/spidev2.0"

int configure_radio(const struct channel_plan *p, bool allow_tx);
bool check_tuning(const struct channel_plan *p);
