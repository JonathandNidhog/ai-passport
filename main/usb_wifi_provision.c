#include "usb_wifi_provision.h"

#include "demo_radio.h"
#include "usb_wifi_protocol.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *TAG = "usb_wifi";
static TaskHandle_t s_task;

static void send_reply(const char *reply)
{
    printf(USB_WIFI_PROTOCOL_PREFIX " %s\n", reply);
    fflush(stdout);
}

static void handle_line(const char *line)
{
    usb_wifi_request_t request;
    if (!usb_wifi_protocol_parse(line, &request)) {
        if (strncmp(line, USB_WIFI_PROTOCOL_PREFIX,
                    strlen(USB_WIFI_PROTOCOL_PREFIX)) == 0) {
            send_reply("ERROR PROTOCOL");
        }
        return;
    }

    if (request.kind == USB_WIFI_REQUEST_PING) {
        char ssid[33];
        char password[64];
        esp_err_t err = demo_radio_load_wifi_profile(ssid, sizeof(ssid),
                                                     password, sizeof(password));
        memset(password, 0, sizeof(password));
        send_reply(err == ESP_OK ? "READY 1" : "READY 0");
        return;
    }

    esp_err_t err;
    if (request.kind == USB_WIFI_REQUEST_SET) {
        err = demo_radio_save_wifi_profile(request.ssid, request.password);
        memset(request.password, 0, sizeof(request.password));
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi profile saved from physical USB connection");
            send_reply("SAVED");
        }
    } else if (request.kind == USB_WIFI_REQUEST_CLEAR) {
        err = demo_radio_clear_wifi_profile();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi profile cleared from physical USB connection");
            send_reply("CLEARED");
        }
    } else {
        err = ESP_ERR_INVALID_ARG;
    }
    if (err != ESP_OK) {
        char response[64];
        snprintf(response, sizeof(response), "ERROR %s", esp_err_to_name(err));
        send_reply(response);
    }
}

static void provision_task(void *arg)
{
    char chunk[64];
    char line[USB_WIFI_LINE_MAX];
    size_t used = 0;
    bool discarding = false;
    (void)arg;

    for (;;) {
        ssize_t count = read(STDIN_FILENO, chunk, sizeof(chunk));
        if (count <= 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        for (ssize_t index = 0; index < count; index++) {
            char value = chunk[index];
            if (value == '\n') {
                if (!discarding && used > 0) {
                    line[used] = '\0';
                    handle_line(line);
                } else if (discarding) {
                    send_reply("ERROR LINE_TOO_LONG");
                }
                used = 0;
                discarding = false;
            } else if (value != '\r' && !discarding) {
                if (used + 1 < sizeof(line)) {
                    line[used++] = value;
                } else {
                    used = 0;
                    discarding = true;
                }
            }
        }
    }
}

esp_err_t usb_wifi_provision_start(void)
{
    if (s_task) return ESP_OK;
    if (xTaskCreate(provision_task, "usb_wifi", 3072, NULL, 3, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
