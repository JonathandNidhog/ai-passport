#pragma once

#include <stdbool.h>
#include <stddef.h>

#define USB_WIFI_PROTOCOL_PREFIX "ARKWIFI/1"
#define USB_WIFI_LINE_MAX 224

typedef enum {
    USB_WIFI_REQUEST_NONE = 0,
    USB_WIFI_REQUEST_PING,
    USB_WIFI_REQUEST_SET,
    USB_WIFI_REQUEST_CLEAR,
} usb_wifi_request_kind_t;

typedef struct {
    usb_wifi_request_kind_t kind;
    char ssid[33];
    char password[64];
} usb_wifi_request_t;

// Parse one complete ARKWIFI/1 line. SET fields are UTF-8 bytes encoded as hex;
// '-' represents an empty Wi-Fi password. The function has no ESP-IDF dependency
// so malformed-input behavior can be covered by host tests.
bool usb_wifi_protocol_parse(const char *line, usb_wifi_request_t *request);
