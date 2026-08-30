#include "usb_wifi_protocol.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_commands(void)
{
    usb_wifi_request_t request;
    assert(usb_wifi_protocol_parse("ARKWIFI/1 PING\r\n", &request));
    assert(request.kind == USB_WIFI_REQUEST_PING);
    assert(usb_wifi_protocol_parse("ARKWIFI/1 CLEAR\n", &request));
    assert(request.kind == USB_WIFI_REQUEST_CLEAR);
}

static void test_set_profile(void)
{
    usb_wifi_request_t request;
    assert(usb_wifi_protocol_parse(
        "ARKWIFI/1 SET 4D792057694669 7034402520776F7264", &request));
    assert(request.kind == USB_WIFI_REQUEST_SET);
    assert(strcmp(request.ssid, "My WiFi") == 0);
    assert(strcmp(request.password, "p4@% word") == 0);

    assert(usb_wifi_protocol_parse("ARKWIFI/1 SET 4F70656E -", &request));
    assert(strcmp(request.ssid, "Open") == 0);
    assert(request.password[0] == '\0');

    // UTF-8 bytes for a non-ASCII SSID are preserved exactly.
    assert(usb_wifi_protocol_parse("ARKWIFI/1 SET E6B58BE8AF95 31", &request));
    const unsigned char expected[] = {0xe6, 0xb5, 0x8b, 0xe8, 0xaf, 0x95, 0};
    assert(memcmp(request.ssid, expected, sizeof(expected)) == 0);
}

static void test_rejects_malformed_input(void)
{
    usb_wifi_request_t request;
    assert(!usb_wifi_protocol_parse(NULL, &request));
    assert(!usb_wifi_protocol_parse("ARKWIFI/2 PING", &request));
    assert(!usb_wifi_protocol_parse("ARKWIFI/1 SET 4F646 -", &request));
    assert(!usb_wifi_protocol_parse("ARKWIFI/1 SET GG -", &request));
    assert(!usb_wifi_protocol_parse("ARKWIFI/1 SET 00 -", &request));
    assert(!usb_wifi_protocol_parse("ARKWIFI/1 SET 4F - extra", &request));
}

int main(void)
{
    test_commands();
    test_set_profile();
    test_rejects_malformed_input();
    puts("USB Wi-Fi protocol tests: PASS");
    return 0;
}
