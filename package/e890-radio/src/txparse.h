// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stddef.h>
#include "loragw_hal.h"

bool eu868_channel(uint32_t frequency_hz);

/* Input is the JSON body only. On rejection pkt remains unchanged. */
const char *parse_downlink(const char *json, size_t len, struct lgw_pkt_tx_s *pkt);
