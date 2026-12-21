#include "wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "local_config.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "wifi_sta";

#define NVS_NS        "wifi"
#define NVS_KEY_SSID  "ssid"
#define NVS_KEY_PASS  "pass"

// The setup access point comes up after the station has been unable to reach
// its network for this long (so a router reboot does not open it), and stays
// up for a grace period after the station connects, so the page that saved
// the new network can still answer.
#define AP_AFTER_MS      20000
#define AP_GRACE_MS      45000
#define MONITOR_PERIOD   pdMS_TO_TICKS(5000)

static volatile bool s_connected;
static int s_retries;              // consecutive station disconnects
static esp_netif_t *s_netif;       // station
static esp_netif_t *s_ap_netif;    // setup access point, once started
static bool s_started;             // esp_wifi_start() has run
static bool s_ap_on;
static bool s_from_nvs;            // credentials came from NVS, not from .env
static char s_ssid[33];            // network we are trying to join
static char s_pass[65];
static char s_ap_ssid[33];
static int64_t s_last_ok;          // last time the station had an address
static int64_t s_connected_at;

typedef struct {
    char ssid[33];
    char pass[65];
} cred_msg_t;

static QueueHandle_t s_cred_q;     // credentials to store, for wifi_ctl_task

static void wifi_ctl_task(void *arg);

static void copy_str(char *dst, size_t n, const char *src)
{
    if (!n)
        return;
    size_t i = 0;
    if (src)
        for (; src[i] && i + 1 < n; i++)
            dst[i] = src[i];
    dst[i] = 0;
}

// --- credentials ------------------------------------------------------------

// NVS first, then the values compiled in from .env
static void load_credentials(void)
{
    size_t len = sizeof(s_ssid);
    nvs_handle_t h;
    s_from_nvs = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_str(h, NVS_KEY_SSID, s_ssid, &len) == ESP_OK && s_ssid[0]) {
            len = sizeof(s_pass);
            if (nvs_get_str(h, NVS_KEY_PASS, s_pass, &len) != ESP_OK)
                s_pass[0] = 0;
            s_from_nvs = true;
            nvs_close(h);
            ESP_LOGI(TAG, "network %s from NVS", s_ssid);
            return;
        }
        nvs_close(h);
    }
    copy_str(s_ssid, sizeof(s_ssid), WIFI_SSID);
    copy_str(s_pass, sizeof(s_pass), WIFI_PASSWORD);
    if (s_ssid[0])
        ESP_LOGI(TAG, "network %s from .env", s_ssid);
}

static esp_err_t save_credentials(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return err;
    if (ssid[0]) {
        err = nvs_set_str(h, NVS_KEY_SSID, ssid);
        if (err == ESP_OK)
            err = nvs_set_str(h, NVS_KEY_PASS, pass ? pass : "");
    } else {
        nvs_erase_key(h, NVS_KEY_SSID);
        nvs_erase_key(h, NVS_KEY_PASS);
    }
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// --- station driver ---------------------------------------------------------

static void apply_sta_config(void)
{
    wifi_config_t cfg = {0};
    copy_str((char *)cfg.sta.ssid, sizeof(cfg.sta.ssid), s_ssid);
    copy_str((char *)cfg.sta.password, sizeof(cfg.sta.password), s_pass);
    cfg.sta.threshold.authmode = s_pass[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "station config: %s", esp_err_to_name(err));
        return;
    }
    esp_wifi_connect();
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        s_connected = false;
        if (s_retries++ % 10 == 0)
            ESP_LOGW(TAG, "disconnected (reason %d), retrying", d->reason);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "connected, IP " IPSTR, IP2STR(&e->ip_info.ip));
        s_retries = 0;
        s_connected = true;
        s_last_ok = esp_timer_get_time() / 1000;
        s_connected_at = s_last_ok;
    }
}

// --- setup access point -----------------------------------------------------

static void start_ap(void)
{
    if (s_ap_on)
        return;
    if (!s_ap_netif)
        s_ap_netif = esp_netif_create_default_wifi_ap();

    uint8_t mac[6] = {0};
    esp_wifi_get_mac(WIFI_IF_STA, mac);
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "CanonPrint-%02X%02X", mac[4], mac[5]);

    wifi_config_t ap = {0};
    copy_str((char *)ap.ap.ssid, sizeof(ap.ap.ssid), s_ap_ssid);
    ap.ap.ssid_len = strlen(s_ap_ssid);
    ap.ap.channel = 6;
    ap.ap.authmode = WIFI_AUTH_OPEN;
    ap.ap.max_connection = 4;

    s_ap_on = true;                             // the monitor task looks at this
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &ap);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "access point config: %s", esp_err_to_name(err));
    ESP_LOGW(TAG, "no network: setup access point \"%s\", open http://192.168.4.1/", s_ap_ssid);
}

static void stop_ap(void)
{
    if (!s_ap_on)
        return;
    s_ap_on = false;
    esp_wifi_set_mode(WIFI_MODE_STA);
    ESP_LOGI(TAG, "setup access point off");
}

// Keeps the access point in step with the station's state.
static void monitor_task(void *arg)
{
    for (;;) {
        vTaskDelay(MONITOR_PERIOD);
        int64_t now = esp_timer_get_time() / 1000;
        if (!s_connected && !s_ap_on && now - s_last_ok > AP_AFTER_MS)
            start_ap();
        else if (s_connected && s_ap_on && now - s_connected_at > AP_GRACE_MS)
            stop_ap();
    }
}

// --- public API -------------------------------------------------------------

esp_err_t wifi_start(const char *hostname)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "nvs");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    s_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_netif, hostname);

    // the driver's own info logs include the SSID; keep warnings only
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_log_level_set("wifi_init", ESP_LOG_WARN);
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "wifi init");
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);

    load_credentials();
    s_last_ok = esp_timer_get_time() / 1000;

    if (!s_ssid[0]) {
        // nothing configured anywhere: straight to the setup access point, the
        // network can then be set from the web UI (no rebuild needed)
        ESP_LOGW(TAG, "no WiFi configured: use the setup access point or .env");
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
        ESP_ERROR_CHECK(esp_wifi_start());
        s_started = true;
        start_ap();
    } else {
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
        apply_sta_config();
        // no modem sleep: a sleeping station answers mDNS / IPP slowly
        esp_wifi_set_ps(WIFI_PS_NONE);
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
        s_started = true;
    }

    // real wall clock for IPP date-time attributes
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&sntp);
    xTaskCreate(monitor_task, "wifi_mon", 3072, NULL, 2, NULL);
    s_cred_q = xQueueCreate(2, sizeof(cred_msg_t));
    xTaskCreate(wifi_ctl_task, "wifi_ctl", 4096, NULL, 3, NULL);
    ESP_LOGI(TAG, "connecting as %s", hostname);
    return ESP_OK;
}

bool wifi_connected(void)
{
    return s_connected;
}

bool wifi_get_ip(char *buf, size_t n)
{
    esp_netif_ip_info_t ip;
    if (!s_connected || !s_netif || esp_netif_get_ip_info(s_netif, &ip) != ESP_OK) {
        if (n)
            buf[0] = 0;
        return false;
    }
    snprintf(buf, n, IPSTR, IP2STR(&ip.ip));
    return true;
}

int wifi_rssi(void)
{
    int rssi = 0;
    if (!s_connected || esp_wifi_sta_get_rssi(&rssi) != ESP_OK)
        return 0;
    return rssi;
}

const char *wifi_target_ssid(void)
{
    return s_ssid;
}

bool wifi_credentials_saved(void)
{
    return s_from_nvs;
}

// The station is taken down and brought back up on a task of its own, a moment
// after the request that changed the network was answered: disconnecting while
// the response is still on its way would lose it. The NVS write must not run on
// the HTTP thread either: an airprint pthread's stack is not in internal RAM,
// and a flash write from there trips
// assert(esp_task_stack_is_sane_cache_disabled()).
static void wifi_ctl_task(void *arg)
{
    cred_msg_t m;
    for (;;) {
        if (xQueueReceive(s_cred_q, &m, portMAX_DELAY) != pdTRUE)
            continue;
        esp_err_t err;
        if (m.ssid[0]) {
            copy_str(s_ssid, sizeof(s_ssid), m.ssid);
            copy_str(s_pass, sizeof(s_pass), m.pass);
            err = save_credentials(s_ssid, s_pass);
            s_from_nvs = true;
        } else {
            // back to whatever .env holds
            err = save_credentials("", "");
            load_credentials();
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "saving the network: %s", esp_err_to_name(err));
            continue;
        }
        ESP_LOGW(TAG, "network set to \"%s\", reconnecting", s_ssid);
        vTaskDelay(pdMS_TO_TICKS(1200));        // let the reply reach the browser
        esp_wifi_disconnect();
        if (!s_ssid[0])
            continue;
        apply_sta_config();
        s_last_ok = esp_timer_get_time() / 1000;
    }
}

esp_err_t wifi_set_credentials(const char *ssid, const char *password)
{
    if (!s_cred_q)
        return ESP_ERR_INVALID_STATE;
    cred_msg_t m = {0};
    copy_str(m.ssid, sizeof(m.ssid), ssid && ssid[0] ? ssid : "");
    copy_str(m.pass, sizeof(m.pass), password ? password : "");
    if (xQueueSend(s_cred_q, &m, 0) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    return ESP_OK;
}

bool wifi_ap_active(void)
{
    return s_ap_on;
}

const char *wifi_ap_ssid(void)
{
    return s_ap_on ? s_ap_ssid : "";
}

bool wifi_ap_ip(char *buf, size_t n)
{
    esp_netif_ip_info_t ip;
    if (!s_ap_netif || !s_ap_on || esp_netif_get_ip_info(s_ap_netif, &ip) != ESP_OK) {
        if (n)
            buf[0] = 0;
        return false;
    }
    snprintf(buf, n, IPSTR, IP2STR(&ip.ip));
    return true;
}

size_t wifi_scan_json(char *buf, size_t n)
{
    if (!s_started || !n)
        return 0;
    wifi_scan_config_t cfg = {0};
    esp_err_t err = esp_wifi_scan_start(&cfg, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan: %s", esp_err_to_name(err));
        return 0;
    }
    uint16_t count = 0;
    esp_wifi_scan_get_ap_num(&count);
    if (count > 24)
        count = 24;
    wifi_ap_record_t *recs = calloc(count ? count : 1, sizeof(wifi_ap_record_t));
    if (!recs)
        return 0;
    if (esp_wifi_scan_get_ap_records(&count, recs) != ESP_OK)
        count = 0;

    // strongest first
    for (int i = 1; i < count; i++) {
        wifi_ap_record_t rec = recs[i];
        int j = i - 1;
        while (j >= 0 && recs[j].rssi < rec.rssi) {
            recs[j + 1] = recs[j];
            j--;
        }
        recs[j + 1] = rec;
    }

    size_t pos = 0;
    pos += snprintf(buf + pos, n - pos, "[");
    int written = 0;
    for (int i = 0; i < count && pos < n - 2; i++) {
        const char *ssid = (const char *)recs[i].ssid;
        if (!ssid[0])
            continue;
        if (written)
            pos += snprintf(buf + pos, n - pos, ",");
        pos += snprintf(buf + pos, n - pos, "{\"ssid\":\"");
        for (const char *p = ssid; *p && pos < n - 8; p++) {
            unsigned char c = (unsigned char)*p;
            if (c == '"' || c == '\\')
                pos += snprintf(buf + pos, n - pos, "\\%c", c);
            else if (c < 0x20)
                pos += snprintf(buf + pos, n - pos, "\\u%04x", c);
            else
                buf[pos++] = (char)c;
        }
        pos += snprintf(buf + pos, n - pos, "\",\"rssi\":%d,\"auth\":%d}", recs[i].rssi, recs[i].authmode);
        written++;
    }
    pos += snprintf(buf + pos, n - pos, "]");
    free(recs);
    return pos < n ? pos : n - 1;
}
