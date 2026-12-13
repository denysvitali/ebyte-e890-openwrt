// SPDX-License-Identifier: GPL-2.0-only
/* Link the real receive path, replacing only SPI I/O. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "loragw_hal.h"
#include "loragw_spi.h"
#include "rxconfig.h"

static uint8_t fifo[128];
static unsigned available, reads;

int __wrap_lgw_spi_open(const char *path, void **target)
{
    assert(!strcmp(path, "synthetic"));
    *target = fifo;
    return LGW_SPI_SUCCESS;
}

int __wrap_lgw_spi_close(void *target)
{
    assert(target == fifo);
    return LGW_SPI_SUCCESS;
}

/* Register addresses from the pinned HAL's loragw_reg.c. */
int __wrap_lgw_spi_r(void *target, uint8_t mux, uint16_t addr, uint8_t *data)
{
    assert(target == fifo && mux == LGW_SPI_MUX_TARGET_SX1302);
    switch (addr) {
    case 0x5605: *data = 3; break; /* Multi-SF and service modems enabled */
    case 0x588e: case 0x5b2e: *data = 6; break; /* Public sync peaks */
    case 0x588f: case 0x5b2f: *data = 8; break;
    case 0x5b21: *data = 0x57; break; /* BW250 and SF7 */
    default: assert(0 && "Unexpected register read");
    }
    return LGW_SPI_SUCCESS;
}

int __wrap_lgw_spi_rb(void *target, uint8_t mux, uint16_t addr, uint8_t *data, uint16_t size)
{
    assert(target == fifo && mux == LGW_SPI_MUX_TARGET_SX1302);
    switch (addr) {
    case 0x5800: {
        /* IF offsets -400, -200, 0, -400, -200, 0, 200, 400 kHz. */
        const uint8_t offsets[] = { 0x1c, 0xcd, 0x1e, 0x67, 0, 0, 0x1c, 0xcd,
                                    0x1e, 0x67, 0, 0, 1, 0x99, 3, 0x33, 7 };
        assert(size == sizeof offsets);
        memcpy(data, offsets, size);
        break;
    }
    case 0x5b00:
        assert(size == 3);
        data[0] = 0x1e; data[1] = 0x67; data[2] = 1;
        break;
    case 0x58c8: /* RX FIFO size, big endian */
        assert(size == 2);
        data[0] = 0;
        data[1] = available;
        break;
    case 0x4000:
        assert(size == available);
        memcpy(data, fifo, size);
        available = 0;
        ++reads;
        break;
    case 0x6101: { /* 32 MHz PPS and free-running counters, big endian */
        const uint8_t counters[] = { 1, 0xe8, 0x48, 0, 3, 0xd0, 0x90, 0 };
        assert(size == sizeof counters);
        memcpy(data, counters, size);
        break;
    }
    default:
        assert(0 && "Unexpected register read");
    }
    return LGW_SPI_SUCCESS;
}

/* SX1302 format from loragw_sx1302_rx.c. Nine header bytes, one synthetic
 * payload byte and 14 trailer bytes. No fine time metrics. */
static void add_frame(uint8_t channel, uint8_t sf, uint8_t status)
{
    uint8_t frame[] = {
        0xa5, 0xc0, 1, channel, (sf << 4) | 2 | (status != STAT_NO_CRC),
        channel == 8 ? 16 : 0, 0, 0, 0,
        0x5a,
        status == STAT_CRC_BAD, (uint8_t)-12, 120, 119, 0, 0,
        0, 0x48, 0xe8, 1, /* timestamp 32000000 ticks, little endian */
        0x5a, 0, /* CRC16 for the single byte 0x5a */
        0, 0
    };
    for (unsigned i = 0; i < sizeof frame - 1; ++i)
        frame[sizeof frame - 1] += frame[i];
    assert(available + sizeof frame <= sizeof fifo);
    memcpy(fifo + available, frame, sizeof frame);
    available += sizeof frame;
}

static void check(const struct lgw_pkt_rx_s *pkt, unsigned channel, unsigned hz,
                  unsigned sf, unsigned status)
{
    assert(pkt->if_chain == channel && pkt->freq_hz == hz && pkt->status == status);
    assert(pkt->rf_chain == (channel == 5 ? 0 : 1));
    assert(pkt->modem_id == (channel == 8 ? 16 : 0));
    assert(pkt->modulation == MOD_LORA && pkt->datarate == sf && pkt->coderate == CR_LORA_4_5);
    assert(pkt->bandwidth == (channel == 8 ? BW_250KHZ : BW_125KHZ));
    assert(pkt->size == 1 && pkt->payload[0] == 0x5a);
    assert(fabsf(pkt->rssic + 95.4f) < .01f && fabsf(pkt->rssis + 96.4f) < .01f);
    assert(pkt->snr == -3 && pkt->count_us > 900000 && pkt->count_us <= 1000000);
}

int main(void)
{
    assert(radio_model(0x10, 0x13, false) && radio_model(0x10, 0x22, false));
    assert(!radio_model(0x10, 0x13, true) && !radio_model(0x10, 0x22, true));
    assert(!radio_model(0x12, 0x22, false) && !radio_model(0x10, 0xff, false));
    assert(!radio_model(0xff, 0x02, true));
    assert(radio_model(0x10, 0, true) && radio_model(0x12, 2, true) && radio_model(0x10, 3, true));
    struct channel_plan plan;
    assert(select_plan(&plan, "EU868", "1", "1"));
    assert(configure_radio(&plan, false) == 0);
    assert(lgw_com_open(LGW_COM_SPI, "synthetic") == LGW_COM_SUCCESS);
    assert(check_tuning(&plan));
    plan.public = false;
    assert(!check_tuning(&plan));
    plan.public = true;
    plan.hz[2] -= 200000;
    assert(!check_tuning(&plan));
    plan.hz[2] += 200000;
    plan.hz[SERVICE_IF] += 200000;
    assert(!check_tuning(&plan));
    plan.hz[SERVICE_IF] -= 200000;
    assert(check_tuning(&plan));

    struct lgw_pkt_rx_s pkt[4] = {0};
    assert(lgw_receive(4, pkt) == 0);
    add_frame(0, 9, STAT_CRC_OK);
    add_frame(8, 7, STAT_CRC_OK);
    add_frame(5, 12, STAT_CRC_BAD);
    add_frame(0, 7, STAT_NO_CRC);
    assert(lgw_receive(4, pkt) == 4 && reads == 1);
    check(&pkt[0], 0, 868100000, 9, STAT_CRC_OK);
    check(&pkt[1], 8, 868300000, 7, STAT_CRC_OK);
    check(&pkt[2], 5, 867500000, 12, STAT_CRC_BAD);
    check(&pkt[3], 0, 868100000, 7, STAT_NO_CRC);
    assert(lgw_receive(4, pkt) == 0 && reads == 1);
    assert(lgw_com_close() == LGW_COM_SUCCESS);
    puts("MIPS HAL synthetic FIFO, 125 kHz, EU868 DR6, RSSI, SNR and CRC checks passed");
    return 0;
}
