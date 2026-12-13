// SPDX-License-Identifier: GPL-2.0-only
#include "rxconfig.h"
#include "loragw_hal.h"
#include "loragw_reg.h"
#include "loragw_sx1302.h"

const char *radio_model(int revision, unsigned id, bool initialized)
{
    if (revision != 0x10 && revision != 0x12)
        return NULL;
    if (id == CHIP_MODEL_ID_SX1303) return "SX1303";
    if (id == CHIP_MODEL_ID_SX1302) return "SX1302";
    if (id == 0) return "SX130x (0x00)";
    /* Observed on this revision before the HAL selects the radio clock. */
    if (!initialized && revision == 0x10 && (id == 0x13 || id == 0x22))
        return "SX130x (pre-init)";
    return NULL;
}

int configure_radio(const struct channel_plan *p, bool allow_tx)
{
    struct lgw_conf_board_s board = {
        .lorawan_public = p->public, .clksrc = 0, .full_duplex = false,
        .com_type = LGW_COM_SPI, .com_path = RADIO_PORT
    };
    struct lgw_conf_rxrf_s rf = {
        .enable = true, .type = LGW_RADIO_TYPE_SX1250,
        .single_input_mode = true, .tx_enable = false, .rssi_offset = -215.4f
    };
    struct lgw_conf_rxif_s ch = {
        .enable = true, .bandwidth = BW_125KHZ, .datarate = DR_LORA_SF7
    };
    if (lgw_board_setconf(&board))
        return -1;
    for (unsigned i = 0; i < 2; ++i) {
        rf.freq_hz = p->center[i];
        rf.tx_enable = i == 0 && allow_tx;
        if (lgw_rxrf_setconf(i, &rf))
            return -1;
    }
    for (unsigned i = 0; i < p->count; ++i) {
        ch.rf_chain = rf_chain(p, i);
        ch.freq_hz = p->hz[i] - p->center[ch.rf_chain];
        ch.bandwidth = i == SERVICE_IF ? BW_250KHZ : BW_125KHZ;
        if (lgw_rxif_setconf(i, &ch))
            return -1;
    }
    return 0;
}

/* Semtech's channelizer stores signed 13-bit offsets in 32 MHz / 65536 units. */
static bool offset_matches(const struct channel_plan *p, unsigned index, const uint8_t *reg)
{
    int hz = p->hz[index] - p->center[rf_chain(p, index)];
    int value = ((reg[0] & 31) << 8) | reg[1];
    return value == ((hz * 32 / 15625) & 0x1fff);
}

static bool matches(uint16_t id, int32_t expected)
{
    int32_t value;
    return !lgw_reg_r(id, &value) && value == expected;
}

/* Read back the actual IF assignments and sync peaks once after startup. */
bool check_tuning(const struct channel_plan *p)
{
    uint8_t regs[17];
    if (lgw_reg_rb(SX1302_REG_RX_TOP_FREQ_0_MSB_IF_FREQ_0, regs, sizeof regs))
        return false;
    for (unsigned i = 0; i < p->count && i < SERVICE_IF; ++i)
        if (((regs[16] >> i) & 1) != rf_chain(p, i) || !offset_matches(p, i, &regs[2 * i]))
            return false;
    int peak = p->public ? 6 : 2;
    if (!matches(SX1302_REG_RX_TOP_FRAME_SYNCH0_SF7TO12_PEAK1_POS_SF7TO12, peak) ||
        !matches(SX1302_REG_RX_TOP_FRAME_SYNCH1_SF7TO12_PEAK2_POS_SF7TO12, peak + 2))
        return false;
    if (p->count <= SERVICE_IF)
        return true;
    return !lgw_reg_rb(SX1302_REG_RX_TOP_LORA_SERVICE_FSK_LORA_SERVICE_FREQ_MSB_IF_FREQ_0, regs, 3) &&
           offset_matches(p, SERVICE_IF, regs) && (regs[2] & 1) == rf_chain(p, SERVICE_IF) &&
           matches(SX1302_REG_COMMON_GEN_MBWSSF_MODEM_ENABLE, 1) &&
           matches(SX1302_REG_RX_TOP_LORA_SERVICE_FSK_TXRX_CFG0_MODEM_SF, DR_LORA_SF7) &&
           matches(SX1302_REG_RX_TOP_LORA_SERVICE_FSK_TXRX_CFG0_MODEM_BW, BW_250KHZ) &&
           matches(SX1302_REG_RX_TOP_LORA_SERVICE_FSK_FRAME_SYNCH0_PEAK1_POS, peak) &&
           matches(SX1302_REG_RX_TOP_LORA_SERVICE_FSK_FRAME_SYNCH1_PEAK2_POS, peak + 2);
}
