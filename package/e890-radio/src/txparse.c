// SPDX-License-Identifier: GPL-2.0-only
/* Semtech UDP v2 PULL_RESP, scheduled LoRa EU868 subset. Parsing only.
 * The caller checks time, gain calibration, power limits and airtime. */
#include "txparse.h"
#include <json-c/json.h>
#include <libubox/utils.h>
#include <string.h>

static bool integer(json_object *v, int64_t min, int64_t max)
{
    return json_object_is_type(v, json_type_int) &&
           json_object_get_int64(v) >= min && json_object_get_int64(v) <= max;
}

static bool flag(json_object *v, bool value)
{
    return json_object_is_type(v, json_type_boolean) && json_object_get_boolean(v) == value;
}

static bool matches(json_object *v, const char *s)
{
    return json_object_is_type(v, json_type_string) && !strcmp(json_object_get_string(v), s);
}

static const uint32_t hz[] = {
    867100000, 867300000, 867500000, 867700000, 867900000,
    868100000, 868300000, 868500000, 869525000
};

bool eu868_channel(uint32_t frequency_hz)
{
    for (size_t i = 0; i < ARRAY_SIZE(hz); ++i)
        if (frequency_hz == hz[i])
            return true;
    return false;
}

static uint32_t frequency(json_object *v)
{
    if (!json_object_is_type(v, json_type_double))
        return 0;
    double mhz = json_object_get_double(v);
    for (size_t i = 0; i < ARRAY_SIZE(hz); ++i)
        if (mhz == hz[i] / 1000000.0)
            return hz[i];
    return 0;
}

static uint32_t datarate(json_object *v)
{
    static const char *const rates[] = {
        "SF7BW125", "SF8BW125", "SF9BW125", "SF10BW125", "SF11BW125", "SF12BW125"
    };
    for (size_t i = 0; i < ARRAY_SIZE(rates); ++i)
        if (matches(v, rates[i]))
            return DR_LORA_SF7 + i;
    return 0;
}

/* PROTOCOL.md permits omitted padding. Require all or none, and compare
 * with canonical re-encoding because libubox also tolerates whitespace. */
static bool decode(json_object *data, struct lgw_pkt_tx_s *p)
{
    if (!json_object_is_type(data, json_type_string))
        return false;
    size_t n = json_object_get_string_len(data);
    size_t padded = B64_ENCODE_LEN(p->size) - 1;
    size_t bare = (p->size * 8 + 5) / 6;
    if (n != bare && n != padded)
        return false;
    const char *s = json_object_get_string(data);
    char buf[B64_ENCODE_LEN(255)];
    memcpy(buf, s, n);
    memset(buf + n, '=', padded - n);
    buf[padded] = 0;
    return b64_decode(buf, p->payload, sizeof p->payload) == p->size &&
           b64_encode(p->payload, p->size, buf, sizeof buf) == (int)padded &&
           !memcmp(buf, s, n);
}

static const char *fields(json_object *tx, struct lgw_pkt_tx_s *p)
{
    json_object *v;
    if (json_object_object_get_ex(tx, "tmms", &v) || json_object_object_get_ex(tx, "time", &v))
        return "GPS_UNLOCKED";
    if (!integer(json_object_object_get(tx, "tmst"), 0, UINT32_MAX))
        return "INVALID";
    p->count_us = json_object_get_int64(json_object_object_get(tx, "tmst"));
    p->tx_mode = TIMESTAMPED;
    p->freq_hz = frequency(json_object_object_get(tx, "freq"));
    if (!p->freq_hz || !integer(json_object_object_get(tx, "rfch"), 0, 0))
        return "TX_FREQ";
    v = json_object_object_get(tx, "powe");
    if (!integer(v, 0, 27))
        return "TX_POWER";
    p->rf_power = json_object_get_int(v);
    p->datarate = datarate(json_object_object_get(tx, "datr"));
    if (!p->datarate || !matches(json_object_object_get(tx, "modu"), "LORA") ||
        !matches(json_object_object_get(tx, "codr"), "4/5") ||
        !flag(json_object_object_get(tx, "ipol"), true))
        return "INVALID";
    p->modulation = MOD_LORA;
    p->bandwidth = BW_125KHZ;
    p->coderate = CR_LORA_4_5;
    p->invert_pol = true;
    p->no_crc = true;
    p->preamble = 8;

    json_object_object_foreach(tx, key, value) {
        if (!strcmp(key, "imme") || !strcmp(key, "nhdr")) {
            if (!flag(value, false))
                return "INVALID";
        } else if (!strcmp(key, "brd") || !strcmp(key, "ant")) {
            if (!integer(value, 0, 0))
                return "TX_FREQ";
        } else if (!strcmp(key, "ncrc")) {
            if (!json_object_is_type(value, json_type_boolean))
                return "INVALID";
            p->no_crc = json_object_get_boolean(value);
        } else if (!strcmp(key, "prea")) {
            if (!integer(value, 6, 16))
                return "INVALID";
            p->preamble = json_object_get_int(value);
        } else if (strcmp(key, "tmst") && strcmp(key, "freq") && strcmp(key, "rfch") &&
                   strcmp(key, "powe") && strcmp(key, "modu") && strcmp(key, "datr") &&
                   strcmp(key, "codr") && strcmp(key, "ipol") && strcmp(key, "size") &&
                   strcmp(key, "data")) {
            return "INVALID";
        }
    }
    v = json_object_object_get(tx, "size");
    if (!integer(v, 1, 255))
        return "INVALID";
    p->size = json_object_get_int(v);
    return decode(json_object_object_get(tx, "data"), p) ? "NONE" : "INVALID";
}

const char *parse_downlink(const char *json, size_t len, struct lgw_pkt_tx_s *pkt)
{
    if (!json || !pkt || !len || len > 2048)
        return "INVALID";
    /* No accepted string contains a colon. Count separators before json-c
     * folds duplicate keys. Only '/' needs escaped form in this vocabulary. */
    int separators = 0;
    for (size_t i = 0; i < len; ++i) {
        if (!json[i] || (json[i] == '\\' && (i + 1 == len || json[i + 1] != '/')))
            return "INVALID";
        separators += json[i] == ':';
    }
    struct json_tokener *tok = json_tokener_new_ex(4);
    if (!tok)
        return "INVALID";
    json_tokener_set_flags(tok, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    json_object *root = json_tokener_parse_ex(tok, json, len);
    const char *result = "INVALID";
    json_object *tx;
    if (json_tokener_get_error(tok) == json_tokener_success &&
        json_tokener_get_parse_end(tok) == len && json_object_is_type(root, json_type_object) &&
        json_object_object_length(root) == 1 && json_object_object_get_ex(root, "txpk", &tx) &&
        json_object_is_type(tx, json_type_object) && separators == 1 + json_object_object_length(tx)) {
        struct lgw_pkt_tx_s parsed = {0};
        result = fields(tx, &parsed);
        if (!strcmp(result, "NONE"))
            *pkt = parsed;
    }
    json_object_put(root);
    json_tokener_free(tok);
    return result;
}
