// WiFi settings over HTTP, so the network can be changed without a rebuild:
//   GET  /api/wifi         current state (station, access point, IP, RSSI)
//   GET  /api/wifi/scan    networks in range, strongest first
//   POST /api/wifi         {"ssid":"...","password":"..."} -> save and connect
//   POST /api/wifi/forget  back to the network compiled in from .env
// Served on the same ports as the web UI (80 and 631), so it answers both on
// the home network and on the setup access point at http://192.168.4.1/.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "airprint.h"
#include "esp_log.h"
#include "local_config.h"
#include "wifi.h"

static const char *TAG = "wifi_http";

// A string field of a flat JSON object, with the usual escapes.
static bool json_str(const char *json, const char *key, char *out, size_t n)
{
    char pat[48];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p)
        return false;
    for (p += strlen(pat); *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'; p++) {
    }
    if (*p != ':')
        return false;
    for (p++; *p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'; p++) {
    }
    if (*p != '"')
        return false;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < n) {
        if (*p == '\\' && p[1]) {
            p++;
            switch (*p) {
            case 'n': out[o++] = '\n'; break;
            case 't': out[o++] = '\t'; break;
            case 'r': out[o++] = '\r'; break;
            case 'u': {
                char hex[5] = {0};
                if (strlen(p + 1) < 4)
                    return false;
                memcpy(hex, p + 1, 4);
                long cp = strtol(hex, NULL, 16);
                if (cp > 0 && cp < 0x80)
                    out[o++] = (char)cp;
                p += 4;
                break;
            }
            default: out[o++] = *p; break;
            }
            p++;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return true;
}

// Quotes and control bytes of an SSID, for the JSON we send back.
static void json_escape(char *dst, size_t n, const char *src)
{
    size_t o = 0;
    for (const char *p = src; *p && o + 7 < n; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\')
            dst[o++] = '\\', dst[o++] = (char)c;
        else if (c < 0x20)
            o += (size_t)snprintf(dst + o, n - o, "\\u%04x", c);
        else
            dst[o++] = (char)c;
    }
    dst[o] = 0;
}

static void send_json(airprint_http_t *h, const char *body, size_t len)
{
    airprint_http_send_ex(h, "200 OK", "application/json", "Cache-Control: no-store\r\n", body, len);
}

static void status_json(airprint_http_t *h)
{
    char ip[20] = "", ap_ip[20] = "", ssid[140], ap_ssid[140];
    wifi_get_ip(ip, sizeof(ip));
    wifi_ap_ip(ap_ip, sizeof(ap_ip));
    json_escape(ssid, sizeof(ssid), wifi_target_ssid());
    json_escape(ap_ssid, sizeof(ap_ssid), wifi_ap_ssid());
    char out[512];
    int n = snprintf(out, sizeof(out),
                     "{\"connected\":%s,\"ssid\":\"%s\",\"ip\":\"%s\",\"rssi\":%d,\"ap\":%s,\"ap_ssid\":\"%s\","
                     "\"ap_ip\":\"%s\",\"saved\":%s,\"hostname\":\"%s\",\"env_ssid\":\"%s\"}",
                     wifi_connected() ? "true" : "false", ssid, ip, wifi_rssi(), wifi_ap_active() ? "true" : "false",
                     ap_ssid, ap_ip, wifi_credentials_saved() ? "true" : "false", HOSTNAME, WIFI_SSID);
    send_json(h, out, (size_t)n);
}

bool wifi_http(airprint_http_t *h, const char *method, const char *path)
{
    bool get = !strcmp(method, "GET") || !strcmp(method, "HEAD");

    if (!strcmp(path, "/api/wifi")) {
        if (get) {
            status_json(h);
            return true;
        }
        if (!strcmp(method, "POST")) {
            char body[600] = {0};
            int got = airprint_http_read_body(h, body, sizeof(body) - 1);
            if (got <= 0) {
                airprint_http_send(h, "400 Bad Request", "application/json", "{\"error\":\"no body\"}",
                                   strlen("{\"error\":\"no body\"}"));
                return true;
            }
            char ssid[33] = {0}, pass[65] = {0};
            if (!json_str(body, "ssid", ssid, sizeof(ssid)) || !ssid[0]) {
                airprint_http_send(h, "400 Bad Request", "application/json", "{\"error\":\"ssid required\"}",
                                   strlen("{\"error\":\"ssid required\"}"));
                return true;
            }
            json_str(body, "password", pass, sizeof(pass));
            ESP_LOGW(TAG, "saving network \"%s\" (%u characters of password)", ssid, (unsigned)strlen(pass));
            esp_err_t err = wifi_set_credentials(ssid, pass);
            if (err != ESP_OK) {
                airprint_http_send(h, "500 Internal Server Error", "application/json", "{\"error\":\"nvs\"}",
                                   strlen("{\"error\":\"nvs\"}"));
                return true;
            }
            send_json(h, "{\"ok\":true}", 11);
            return true;
        }
    }

    if (!strcmp(path, "/api/wifi/scan") && get) {
        char out[1400];
        size_t n = wifi_scan_json(out, sizeof(out));
        if (!n) {
            send_json(h, "{\"error\":\"scan failed\",\"networks\":[]}", strlen("{\"error\":\"scan failed\",\"networks\":[]}"));
            return true;
        }
        send_json(h, out, n);
        return true;
    }

    if (!strcmp(path, "/api/wifi/forget") && !strcmp(method, "POST")) {
        wifi_set_credentials("", "");
        send_json(h, "{\"ok\":true}", 11);
        return true;
    }

    return false;
}
