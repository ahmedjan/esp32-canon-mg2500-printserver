// WiFi station using the credentials from NVS, or the ones compiled in from
// .env. When the station cannot connect, the board brings up a setup access
// point so the network can be changed from a browser (wifi_http.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

// Starts connecting in the background (reconnects forever).
esp_err_t wifi_start(const char *hostname);
bool wifi_connected(void);
// The station's IPv4 address as text; false (and "") while not connected.
bool wifi_get_ip(char *buf, size_t n);
// Signal of the access point in dBm, 0 when unknown.
int wifi_rssi(void);

// The network the board is trying to join ("", if nothing is configured).
const char *wifi_target_ssid(void);
// True when the credentials were saved at runtime (NVS) rather than compiled in.
bool wifi_credentials_saved(void);

// Saves the credentials to NVS and reconnects. Empty ssid: the compiled-in
// network is used again.
esp_err_t wifi_set_credentials(const char *ssid, const char *password);

// The setup access point: on while the board has (or had) no usable network.
bool wifi_ap_active(void);
// Its SSID and IPv4 address as text ("" when the access point is off).
const char *wifi_ap_ssid(void);
bool wifi_ap_ip(char *buf, size_t n);

// Networks in range as a JSON array: [{"ssid","rssi","auth"}], strongest
// first. Blocks for up to ~4 s (a scan); returns the length, or 0 on failure.
size_t wifi_scan_json(char *buf, size_t n);

// The HTTP resources of wifi_http.c (wifi_http.c)
struct airprint_http;
bool wifi_http(struct airprint_http *h, const char *method, const char *path);
