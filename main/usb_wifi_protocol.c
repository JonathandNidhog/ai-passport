#include "usb_wifi_protocol.h"

#include <stdint.h>
#include <string.h>

static int hex_value(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static bool decode_hex(const char *encoded, char *output, size_t output_size,
                       bool allow_empty_marker)
{
    size_t length = strlen(encoded);
    if (allow_empty_marker && strcmp(encoded, "-") == 0) {
        output[0] = '\0';
        return true;
    }
    if (length == 0 || (length % 2) != 0 || length / 2 >= output_size) return false;

    for (size_t index = 0; index < length; index += 2) {
        int high = hex_value(encoded[index]);
        int low = hex_value(encoded[index + 1]);
        if (high < 0 || low < 0) return false;
        uint8_t decoded = (uint8_t)((high << 4) | low);
        if (decoded == 0) return false;
        output[index / 2] = (char)decoded;
    }
    output[length / 2] = '\0';
    return true;
}

bool usb_wifi_protocol_parse(const char *line, usb_wifi_request_t *request)
{
    static const char prefix[] = USB_WIFI_PROTOCOL_PREFIX " ";
    char copy[USB_WIFI_LINE_MAX];
    char *command;
    char *first_space;
    char *second_space;
    size_t length;

    if (!line || !request) return false;
    memset(request, 0, sizeof(*request));
    length = strcspn(line, "\r\n");
    if (length == 0 || length >= sizeof(copy)) return false;
    memcpy(copy, line, length);
    copy[length] = '\0';
    if (strncmp(copy, prefix, sizeof(prefix) - 1) != 0) return false;
    command = copy + sizeof(prefix) - 1;

    if (strcmp(command, "PING") == 0) {
        request->kind = USB_WIFI_REQUEST_PING;
        return true;
    }
    if (strcmp(command, "CLEAR") == 0) {
        request->kind = USB_WIFI_REQUEST_CLEAR;
        return true;
    }
    if (strncmp(command, "SET ", 4) != 0) return false;
    command += 4;
    first_space = strchr(command, ' ');
    if (!first_space) return false;
    *first_space = '\0';
    second_space = first_space + 1;
    if (*second_space == '\0' || strchr(second_space, ' ')) return false;
    if (!decode_hex(command, request->ssid, sizeof(request->ssid), false) ||
        !decode_hex(second_space, request->password, sizeof(request->password), true)) {
        return false;
    }
    request->kind = USB_WIFI_REQUEST_SET;
    return true;
}
