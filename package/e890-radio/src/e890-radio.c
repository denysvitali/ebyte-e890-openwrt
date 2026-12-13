// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>
#include "rxconfig.h"
#include "history.h"
#include "uplink.h"
#include "downlink.h"
#include "loragw_reg.h"
#include "loragw_sx1302.h"
#include "loragw_sx1302_rx.h"

#define LOCK "/var/run/e890-radio.lock"
#define STATUS "/var/run/e890-radio.json"
#define FORWARD "/var/run/e890-forward.json"

static volatile sig_atomic_t stopping;

static void stop_receiver(int sig)
{
    (void)sig;
    stopping = 1;
}

static unsigned seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

/* Publish only completed snapshots, in RAM. */
static int publish(const struct monitor *m, const char *state, const char *error)
{
    char temp[] = STATUS ".XXXXXX";
    int fd = mkstemp(temp);
    if (fd < 0)
        return -1;
    FILE *out = fdopen(fd, "w");
    if (out) {
        write_stats(out, m, seconds(), state, error);
        int failed = ferror(out);
        if (!fclose(out) && !failed && !rename(temp, STATUS))
            return 0;
    } else {
        close(fd);
    }
    unlink(temp);
    return -1;
}

static int show_status(void)
{
    struct monitor empty = {0};
    char buf[8192];
    FILE *in = fopen(STATUS, "r");
    if (!in) {
        bool missing = errno == ENOENT;
        write_stats(stdout, &empty, 0, missing ? "stopped" : "error", missing ? "" : "status");
        return 0;
    }
    bool ok = fgets(buf, sizeof buf, in) && strchr(buf, '\n');
    fclose(in);
    if (!ok) {
        write_stats(stdout, &empty, 0, "error", "status");
        return 0;
    }
    /* An alarm or hard kill can leave a final snapshot without its owner. */
    if (strstr(buf, "\"state\":\"starting\"") || strstr(buf, "\"state\":\"running\"")) {
        int fd = open(LOCK, O_RDONLY | O_NOFOLLOW);
        if (fd < 0 || !flock(fd, LOCK_SH | LOCK_NB) || errno != EWOULDBLOCK) {
            write_stats(stdout, &empty, 0, "error", "timeout");
            return 0;
        }
    }
    fputs(buf, stdout);
    return 0;
}

/* Hold the lock until process exit, including probes and resets. */
static const char *claim_radio(void)
{
    char name[64];
    FILE *board = fopen("/tmp/sysinfo/board_name", "r");
    if (!board)
        return "board";
    bool ok = fgets(name, sizeof name, board) &&
              (!strcmp(name, "ebyte,e890\n") || !strcmp(name, "ebyte,e890"));
    fclose(board);
    if (!ok)
        return "board";
    int fd = open(LOCK, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        return "status";
    if (flock(fd, LOCK_EX | LOCK_NB))
        return errno == EWOULDBLOCK ? "busy" : "status";
    return access(RADIO_PORT, R_OK | W_OK) ? "spi" : NULL;
}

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

static const char *identify(struct monitor *m)
{
    int32_t version;
    sx1302_model_id_t model;
    if (lgw_connect(LGW_COM_SPI, RADIO_PORT))
        return "spi";
    const char *error = NULL;
    if (lgw_reg_r(SX1302_REG_COMMON_VERSION_VERSION, &version)) {
        error = "spi";
    } else {
        m->revision = version;
        if (version != 0x10 && version != 0x12)
            error = "revision";
        else if (sx1302_get_model_id(&model))
            error = "spi";
        else if (model == CHIP_MODEL_ID_SX1303)
            m->model = "SX1303";
        else if ((int)model == 0x13)
            m->model = "SX130x (0x13)";
        else if ((int)model == 0)
            m->model = "SX130x (0x00)";
        else if (model == CHIP_MODEL_ID_SX1302)
            m->model = "SX1302";
        else
            error = "model";
    }
    if (lgw_disconnect())
        return "spi";
    return error;
}

/* Keep all SPI access inside the running worker, even for status requests. */
static void sample_modem(struct diagnostics *d, unsigned channels)
{
    int32_t modem, clocks, correlators, sf, a, b, sync, payload, good;
    int32_t mask = (1 << (channels > SERVICE_IF ? SERVICE_IF : channels)) - 1;
    d->available = false;
    if (lgw_reg_r(SX1302_REG_COMMON_GEN_CONCENTRATOR_MODEM_ENABLE, &modem) ||
        lgw_reg_r(SX1302_REG_RX_TOP_CORR_CLOCK_ENABLE_CLK_EN, &clocks) ||
        lgw_reg_r(SX1302_REG_RX_TOP_CORRELATOR_EN_CORR_EN, &correlators) ||
        lgw_reg_r(SX1302_REG_RX_TOP_CORRELATOR_SF_EN_CORR_SF_EN, &sf) ||
        lgw_reg_r(SX1302_REG_RADIO_FE_RSSI_DEC_RD_RADIO_A_RSSI_DEC_OUT, &a) ||
        lgw_reg_r(SX1302_REG_RADIO_FE_RSSI_DEC_RD_RADIO_B_RSSI_DEC_OUT, &b) ||
        lgw_reg_r(SX1302_REG_RX_TOP_MULTI_SF_SYNC_ERR_PKT_CNT_MULTI_SF_SYNC_ERR_PKTS, &sync) ||
        lgw_reg_r(SX1302_REG_RX_TOP_MULTI_SF_PLD_ERR_PKT_CNT_MULTI_SF_PLD_ERR_PKTS, &payload) ||
        lgw_reg_r(SX1302_REG_RX_TOP_MULTI_SF_GOOD_PKT_CNT_MULTI_SF_GOOD_PKTS, &good))
        return;
    bool enabled = modem && clocks == mask && correlators == mask && sf == LGW_MULTI_SF_EN;
    add_diagnostics(d, enabled, a, b, sync, payload, good);
}

static const char *receive_loop(struct monitor *m, uint32_t counter)
{
    struct lgw_pkt_rx_s packets[16];
    m->started = seconds();
    const char *history = getenv("E890_HISTORY");
    m->recording = history && !strcmp(history, "1");
    unsigned last = m->started;
    uplink_init();
    if (publish(m, "running", ""))
        return "status";
    while (!stopping) {
        int count = lgw_receive(16, packets);
        if (count < 0)
            return "receive";
        m->diag.fetched += count;
        unsigned now = seconds();
        for (int i = 0; i < count; ++i) {
            const struct lgw_pkt_rx_s *pkt = &packets[i];
            if (pkt->modulation != MOD_LORA || pkt->if_chain >= m->plan.count)
                continue;
            int crc;
            switch (pkt->status) {
            case STAT_CRC_OK: crc = 1; break;
            case STAT_CRC_BAD: crc = -1; break;
            case STAT_NO_CRC: crc = 0; break;
            default: continue;
            }
            uint64_t previous = m->total.received;
            add_sample(m, now, pkt->if_chain, crc, pkt->datarate, pkt->rssis, pkt->snr);
            if (m->recording && m->total.received != previous)
                history_add(m, pkt->if_chain, crc, time(NULL), pkt->payload, pkt->size);
            uplink_receive(pkt);
        }
        if (!downlink_poll())
            return "spi";
        if (!stopping)
            uplink_poll();
        if (now - last >= 2) {
            uint32_t next;
            if (lgw_get_instcnt(&next) || next == counter)
                return "clock";
            counter = next;
            sample_modem(&m->diag, m->plan.count);
            if (m->recording)
                m->history_error = !history_publish();
            if (publish(m, "running", ""))
                return "status";
            last = now;
            alarm(30);
        }
        if (count < 16)
            usleep(10000);
    }
    return NULL;
}

/* On an idle radio only. Never pass failed receptions to the packet forwarder. */
static const char *check_fifo(void)
{
    rx_buffer_t buffer;
    rx_packet_t packet;
    unsigned sync = 0, header = 0, other = 0, bad = 0;
    unsigned start = seconds();
    const char *error = "spi";
    alarm(150);
    if (lgw_reg_w(SX1302_REG_RX_TOP_RX_BUFFER_STORE_SYNC_FAIL_META, 1) ||
        lgw_reg_w(SX1302_REG_RX_TOP_RX_BUFFER_STORE_HEADER_ERR_META, 1))
        goto restore;
    while (!stopping && seconds() - start < 120) {
        if (rx_buffer_new(&buffer) || rx_buffer_fetch(&buffer))
            goto restore;
        while (buffer.buffer_pkt_nb) {
            if (rx_buffer_pop(&buffer, &packet)) {
                ++bad;
                break;
            }
            if (packet.sync_error)
                ++sync;
            else if (packet.header_error)
                ++header;
            else
                ++other;
        }
        usleep(100000);
    }
    printf("FIFO observation %us, sync failures %u, header failures %u, "
           "other events %u, parse errors %u\n", seconds() - start, sync, header, other, bad);
    error = bad ? "receive" : NULL;
restore:
    alarm(30);
    if (lgw_reg_w(SX1302_REG_RX_TOP_RX_BUFFER_STORE_HEADER_ERR_META, 0))
        error = "spi";
    if (lgw_reg_w(SX1302_REG_RX_TOP_RX_BUFFER_STORE_SYNC_FAIL_META, 0))
        error = "spi";
    return error;
}

static const char *start_rx(struct monitor *m, bool continuous, bool fifo)
{
    if (continuous && uplink_prepare() &&
        (strcmp(m->plan.name, "EU868") || !downlink_configure()))
        return "config";
    if (configure_radio(&m->plan, downlink_ready()) || lgw_start())
        return "init";
    uint32_t before, after;
    const char *error = "clock";
    if (!check_tuning(&m->plan)) {
        error = "tuning";
    } else if (!lgw_get_instcnt(&before)) {
        usleep(200000);
        if (!lgw_get_instcnt(&after) && after - before >= 150000 && after - before <= 1000000) {
            if (continuous)
                error = receive_loop(m, after);
            else if (fifo)
                error = check_fifo();
            else {
                printf("Concentrator clock advanced %u us. EU868 receive-only initialization passed.\n",
                       (unsigned)(after - before));
                error = NULL;
            }
        }
    }
    if (lgw_stop() && !error)
        return "spi";
    return error;
}

int main(int argc, char **argv)
{
    struct monitor m = {0};
    bool probe = argc == 2 && !strcmp(argv[1], "probe");
    bool json = argc == 2 && !strcmp(argv[1], "probe-json");
    bool init = argc == 2 && !strcmp(argv[1], "init-eu868");
    bool fifo = argc == 2 && !strcmp(argv[1], "check-fifo-eu868");
    bool plan = argc == 5 && !strcmp(argv[1], "plan");
    bool run = argc == 5 && !strcmp(argv[1], "receive");
    if (argc == 2 && !strcmp(argv[1], "tx-profile")) {
        puts(downlink_profile() ? "{\"ready\":true}" : "{\"ready\":false}");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "status"))
        return show_status();
    if (!probe && !json && !init && !fifo && !plan && !run) {
        fputs("Usage: e890-radio probe | probe-json | init-eu868 | check-fifo-eu868 | status | tx-profile | "
              "{plan|receive} REGION SUBBAND PUBLIC\n", stderr);
        return 2;
    }
    if (init || fifo)
        select_plan(&m.plan, "EU868", "1", "1");
    if (init) {
        m.plan.count = 3;
        m.plan.center[0] = 868300000;
    }
    bool valid = !(plan || run) || select_plan(&m.plan, argv[2], argv[3], argv[4]);
    if (plan) {
        write_stats(stdout, &m, 0, valid ? "stopped" : "error", valid ? "" : "config");
        return 0;
    }
    /* Semtech emits human-readable diagnostics on stdout. Keep JSON separate. */
    int output = -1;
    if (json) {
        output = dup(STDOUT_FILENO);
        if (output < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
            return 1;
    }
    const char *error = claim_radio();
    if (fifo || run) {
        signal(SIGTERM, stop_receiver);
        signal(SIGINT, stop_receiver);
    }
    if (run && (!error || !strcmp(error, "spi"))) {
        history_clear();
        unlink(FORWARD);
        if (!valid)
            error = "config";
        if (publish(&m, "starting", ""))
            error = "status";
    }
    alarm(30);
    if (!error && (init || fifo || run) && reset_radio())
        error = "reset";
    if (!error)
        error = identify(&m);
    if (json) {
        dprintf(output, "{\"version\":%d,\"model\":\"%s\",\"error\":\"%s\"}\n",
                m.revision, m.model ? m.model : "", error ? error : "");
        return 0;
    }
    if (!error && !run)
        printf("Semtech %s, silicon revision 0x%02x\n", m.model, m.revision);
    if (!error && !stopping && (init || fifo || run))
        error = start_rx(&m, run, fifo);
    if (run && (!error || strcmp(error, "busy"))) {
        history_clear();
        m.recording = false;
        unlink(FORWARD);
        if (stopping)
            error = NULL;
        if (publish(&m, error ? "error" : "stopped", error ? error : ""))
            error = "status";
    }
    if (error)
        fprintf(stderr, "E890 radio error: %s\n", error);
    return error != NULL;
}
