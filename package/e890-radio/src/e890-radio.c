// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/gpio.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "loragw_hal.h"
#include "loragw_reg.h"
#include "loragw_sx1302.h"

#define PORT "/dev/spidev2.0"

static int reset_radio(void)
{
    struct gpiochip_info chip = {0};
    struct gpio_v2_line_request req = {
        .offsets = {11}, .num_lines = 1, .consumer = "e890-lora-reset",
        .config.flags = GPIO_V2_LINE_FLAG_OUTPUT
    };
    struct gpio_v2_line_values v = { .mask = 1, .bits = 1 };
    int fd = open("/dev/gpiochip0", O_RDONLY | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &chip) ||
        strcmp(chip.label, "10000600.gpio-bank0") ||
        ioctl(fd, GPIO_V2_GET_LINE_IOCTL, &req))
        return -1;
    close(fd);
    if (ioctl(req.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v))
        return -1;
    usleep(50000);
    v.bits = 0;
    if (ioctl(req.fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v))
        return -1;
    usleep(50000);
    close(req.fd);
    return 0;
}

static int identify(void)
{
    int32_t version;
    sx1302_model_id_t model;
    if (lgw_connect(LGW_COM_SPI, PORT) ||
        lgw_reg_r(SX1302_REG_COMMON_VERSION_VERSION, &version) ||
        (version != 0x10 && version != 0x12) || sx1302_get_model_id(&model) ||
        lgw_disconnect())
        return -1;
    printf("Model ID 0x%02x, silicon revision 0x%02x\n", (unsigned)model, (unsigned)version);
    if (model == CHIP_MODEL_ID_SX1303)
        puts("Semtech SX1303");
    else if (model == CHIP_MODEL_ID_SX1302 || (int)model == 0)
        puts("Semtech SX1302");
    else
        return -1;
    return 0;
}

static int start_rx(void)
{
    struct lgw_conf_board_s board = {
        .lorawan_public = true, .clksrc = 0, .full_duplex = false,
        .com_type = LGW_COM_SPI, .com_path = PORT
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
    for (int i = 0; i < 2; ++i) {
        rf.freq_hz = i ? 868500000 : 868300000;
        if (lgw_rxrf_setconf(i, &rf))
            return -1;
    }
    for (int i = 0; i < 3; ++i) {
        ch.rf_chain = i == 2;
        ch.freq_hz = i == 0 ? -200000 : 0;
        if (lgw_rxif_setconf(i, &ch))
            return -1;
    }
    if (lgw_start())
        return -1;
    uint32_t before, after;
    if (lgw_get_instcnt(&before))
        return -1;
    usleep(200000);
    if (lgw_get_instcnt(&after) || after - before < 150000 || after - before > 1000000)
        return -1;
    printf("Concentrator clock advanced %u us. EU868 receive-only initialization passed.\n",
           (unsigned)(after - before));
    return lgw_disconnect();
}

int main(int argc, char **argv)
{
    char name[64];
    FILE *board = fopen("/tmp/sysinfo/board_name", "r");
    if (!board || !fgets(name, sizeof(name), board) ||
        (strcmp(name, "ebyte,e890\n") && strcmp(name, "ebyte,e890"))) {
        fputs("Expected E890 board\n", stderr);
        return 1;
    }
    fclose(board);
    if (argc != 2 || (strcmp(argv[1], "probe") && strcmp(argv[1], "init-eu868"))) {
        fputs("Usage: e890-radio probe | init-eu868\n", stderr);
        return 2;
    }
    alarm(30);
    if (!strcmp(argv[1], "init-eu868") && reset_radio()) {
        perror("LoRa reset");
        return 1;
    }
    if (identify()) {
        fputs("Concentrator identification failed\n", stderr);
        return 1;
    }
    if (!strcmp(argv[1], "init-eu868") && start_rx()) {
        fputs("Receive initialization failed\n", stderr);
        return 1;
    }
    return 0;
}
