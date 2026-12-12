// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "loragw_hal.h"

void uplink_init(void);
void uplink_receive(const struct lgw_pkt_rx_s *pkt);
void uplink_poll(void);
