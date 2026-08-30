// App-free Wi-Fi provisioning: WPA2 SoftAP + a small browser form.
// The public demo function names stay unchanged to avoid breaking the menu API.
#include "demo.h"
#include "demo_radio.h"
#include "ui_pixel.h"

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "lwip/ip4_addr.h"
#include "lvgl.h"
#include "nvs.h"
#include <string.h>

#define SETUP_SSID     "ARK_CODEX_SETUP"
#define SETUP_PASSWORD "arknights"
#define SETUP_URL      "192.168.4.1"
#define FORM_BODY_MAX  384

static const char *TAG = "wifi_setup";

typedef enum {
    SETUP_OFF = 0,
    SETUP_STARTING,
    SETUP_READY,
    SETUP_CONNECTING,
    SETUP_CONNECTED,
    SETUP_CONNECT_FAILED,
    SETUP_FAILED,
} setup_state_t;

static lv_obj_t *s_scr;
static lv_obj_t *s_status;
static lv_timer_t *s_timer;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static esp_event_handler_instance_t s_wifi_handler;
static esp_event_handler_instance_t s_ip_handler;
static httpd_handle_t s_server;
static volatile setup_state_t s_state;
static volatile esp_err_t s_error;
static volatile uint8_t s_disconnect_reason;
static bool s_wifi_initialized;
static bool s_wifi_started;
static bool s_wifi_handler_registered;
static bool s_ip_handler_registered;
static bool s_ignore_next_disconnect;
static char s_ssid[33];
static char s_ip[16];

static const char SETUP_PAGE[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>ARK CODEX SETUP</title><style>"
    "*{box-sizing:border-box}body{margin:0;background:#0b0e11;color:#e9edf0;"
    "font:16px system-ui;padding:24px}.card{max-width:440px;margin:8vh auto;"
    "border:1px solid #4a5158;background:#151a1f;padding:24px}"
    "h1{font-size:24px;color:#f5c542;margin:0 0 8px}p{color:#aeb5bb;line-height:1.5}"
    "label{display:block;margin:18px 0 6px}input{width:100%;padding:13px;"
    "background:#0b0e11;border:1px solid #646d75;color:#fff;font-size:16px}"
    "button{width:100%;margin-top:24px;padding:14px;border:0;background:#f5c542;"
    "color:#0b0e11;font-weight:800;font-size:16px}</style></head><body>"
    "<main class=card><h1>ARK // CODEX</h1>"
    "<p>Connect the passport to the same 2.4 GHz Wi-Fi as your computer.</p>"
    "<form method=post action=/save><label>Wi-Fi name (SSID)</label>"
    "<input name=ssid maxlength=32 required autocomplete=off>"
    "<label>Wi-Fi password</label><input name=password type=password maxlength=63>"
    "<button type=submit>DEPLOY NETWORK PROFILE</button></form></main></body></html>";

static const char SAVED_PAGE[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Saved</title><style>body{background:#0b0e11;color:#e9edf0;"
    "font:18px system-ui;padding:40px}main{max-width:420px;margin:auto}"
    "h1{color:#75d69c}</style></head><body><main><h1>PROFILE SAVED</h1>"
    "<p>The passport is connecting now. Check its screen for the IP address.</p>"
    "</main></body></html>";

static int hex_value(char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static void url_decode(char *text)
{
    char *read = text;
    char *write = text;
    while (*read) {
        if (*read == '+') {
            *write++ = ' ';
            read++;
        } else if (*read == '%' && read[1] && read[2]) {
            int high = hex_value(read[1]);
            int low = hex_value(read[2]);
            if (high >= 0 && low >= 0) {
                *write++ = (char)((high << 4) | low);
                read += 3;
            } else {
                *write++ = *read++;
            }
        } else {
            *write++ = *read++;
        }
    }
    *write = '\0';
}

static esp_err_t root_handler(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, SETUP_PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t connect_station(const char *ssid, const char *password)
{
    wifi_config_t config = { 0 };
    size_t ssid_length = strnlen(ssid, sizeof(config.sta.ssid));
    size_t password_length = strnlen(password, sizeof(config.sta.password));
    if (ssid_length == 0 || ssid_length > sizeof(config.sta.ssid) ||
        password_length >= sizeof(config.sta.password)) {
        return ESP_ERR_INVALID_ARG;
    }

    memcpy(config.sta.ssid, ssid, ssid_length);
    memcpy(config.sta.password, password, password_length);
    config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;

    if (s_state == SETUP_CONNECTING || s_state == SETUP_CONNECTED) {
        s_ignore_next_disconnect = true;
        if (esp_wifi_disconnect() != ESP_OK) s_ignore_next_disconnect = false;
    }
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err != ESP_OK) return err;
    err = demo_radio_save_wifi_profile(ssid, password);
    if (err != ESP_OK) return err;
    memcpy(s_ssid, ssid, ssid_length);
    s_ssid[ssid_length] = '\0';
    s_ip[0] = '\0';
    s_state = SETUP_CONNECTING;
    err = esp_wifi_connect();
    if (err != ESP_OK) {
        s_error = err;
        s_state = SETUP_FAILED;
    }
    return err;
}

static esp_err_t apply_saved_station_profile(void)
{
    char ssid[33];
    char password[64];
    wifi_config_t config = { 0 };
    esp_err_t err = demo_radio_load_wifi_profile(ssid, sizeof(ssid),
                                                 password, sizeof(password));
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return esp_wifi_set_config(WIFI_IF_STA, &config);
    }
    if (err != ESP_OK) return err;
    size_t ssid_length = strlen(ssid);
    size_t password_length = strlen(password);
    memcpy(config.sta.ssid, ssid, ssid_length);
    memcpy(config.sta.password, password, password_length);
    config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    config.sta.pmf_cfg.capable = true;
    config.sta.pmf_cfg.required = false;
    err = esp_wifi_set_config(WIFI_IF_STA, &config);
    if (err == ESP_OK) strlcpy(s_ssid, ssid, sizeof(s_ssid));
    memset(password, 0, sizeof(password));
    return err;
}

static esp_err_t save_handler(httpd_req_t *request)
{
    char body[FORM_BODY_MAX];
    char ssid[33] = { 0 };
    char password[64] = { 0 };
    size_t received = 0;
    if (request->content_len <= 0 || request->content_len >= sizeof(body)) {
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid form size");
        return ESP_FAIL;
    }
    while (received < (size_t)request->content_len) {
        int count = httpd_req_recv(request, body + received,
                                   request->content_len - received);
        if (count <= 0) {
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                                "Could not read form");
            return ESP_FAIL;
        }
        received += (size_t)count;
    }
    body[received] = '\0';

    if (httpd_query_key_value(body, "ssid", ssid, sizeof(ssid)) != ESP_OK ||
        httpd_query_key_value(body, "password", password, sizeof(password)) != ESP_OK) {
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "SSID/password missing");
        return ESP_FAIL;
    }
    url_decode(ssid);
    url_decode(password);
    esp_err_t err = connect_station(ssid, password);
    if (err != ESP_OK) {
        httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
                            esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "network profile submitted for SSID '%s'", ssid);
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    return httpd_resp_send(request, SAVED_PAGE, HTTPD_RESP_USE_STRLEN);
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == WIFI_EVENT_STA_START) {
        wifi_config_t config = { 0 };
        if (esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK &&
            config.sta.ssid[0] != '\0') {
            size_t length = strnlen((const char *)config.sta.ssid,
                                    sizeof(config.sta.ssid));
            memcpy(s_ssid, config.sta.ssid, length);
            s_ssid[length] = '\0';
            s_state = SETUP_CONNECTING;
            esp_wifi_connect();
        } else {
            s_state = SETUP_READY;
        }
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *event = data;
        if (s_ignore_next_disconnect) {
            s_ignore_next_disconnect = false;
            return;
        }
        s_disconnect_reason = event->reason;
        s_ip[0] = '\0';
        s_state = SETUP_CONNECT_FAILED;
        ESP_LOGW(TAG, "station connection failed, reason=%u", event->reason);
    }
}

static void ip_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id != IP_EVENT_STA_GOT_IP) return;
    ip_event_got_ip_t *event = data;
    snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&event->ip_info.ip));
    s_state = SETUP_CONNECTED;
    ESP_LOGI(TAG, "station connected: SSID='%s', IP=%s", s_ssid, s_ip);
}

static esp_err_t web_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 4096;
    config.max_uri_handlers = 4;
    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) return err;

    const httpd_uri_t root = {
        .uri = "/", .method = HTTP_GET, .handler = root_handler,
    };
    const httpd_uri_t save = {
        .uri = "/save", .method = HTTP_POST, .handler = save_handler,
    };
    err = httpd_register_uri_handler(s_server, &root);
    if (err == ESP_OK) err = httpd_register_uri_handler(s_server, &save);
    if (err != ESP_OK) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    return err;
}

static esp_err_t setup_start(void)
{
    wifi_init_config_t wifi_init = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t ap_config = {
        .ap = {
            .ssid = SETUP_SSID,
            .password = SETUP_PASSWORD,
            .channel = 1,
            .max_connection = 2,
            .authmode = WIFI_AUTH_WPA2_PSK,
            .pmf_cfg = { .required = false },
        },
    };
    s_state = SETUP_STARTING;
    esp_err_t err = demo_radio_nvs_prepare();
    if (err != ESP_OK) goto fail;
    err = demo_radio_network_prepare();
    if (err != ESP_OK) goto fail;

    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (!s_ap_netif || !s_sta_netif) { err = ESP_ERR_NO_MEM; goto fail; }
    err = esp_wifi_init(&wifi_init);
    if (err != ESP_OK) goto fail;
    s_wifi_initialized = true;
    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              wifi_event, NULL, &s_wifi_handler);
    if (err != ESP_OK) goto fail;
    s_wifi_handler_registered = true;
    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                              ip_event, NULL, &s_ip_handler);
    if (err != ESP_OK) goto fail;
    s_ip_handler_registered = true;
    err = esp_wifi_set_storage(WIFI_STORAGE_FLASH);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &ap_config);
    if (err == ESP_OK) err = apply_saved_station_profile();
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) goto fail;
    s_wifi_started = true;
    err = web_server_start();
    if (err != ESP_OK) goto fail;
    ESP_LOGI(TAG, "setup hotspot ready: SSID=%s URL=http://%s", SETUP_SSID, SETUP_URL);
    return ESP_OK;

fail:
    s_error = err;
    s_state = SETUP_FAILED;
    ESP_LOGE(TAG, "setup start failed: %s", esp_err_to_name(err));
    return err;
}

static void setup_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
    }
    if (s_wifi_started) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        s_wifi_started = false;
    }
    if (s_ip_handler_registered) {
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                              s_ip_handler);
        s_ip_handler_registered = false;
    }
    if (s_wifi_handler_registered) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              s_wifi_handler);
        s_wifi_handler_registered = false;
    }
    if (s_wifi_initialized) {
        esp_wifi_deinit();
        s_wifi_initialized = false;
    }
    if (s_sta_netif) {
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = NULL;
    }
    if (s_ap_netif) {
        esp_netif_destroy_default_wifi(s_ap_netif);
        s_ap_netif = NULL;
    }
    s_ignore_next_disconnect = false;
    s_state = SETUP_OFF;
}

static void clear_station_profile(void)
{
    wifi_config_t empty = { 0 };
    s_ignore_next_disconnect = true;
    if (esp_wifi_disconnect() != ESP_OK) s_ignore_next_disconnect = false;
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &empty);
    if (err == ESP_OK) err = demo_radio_clear_wifi_profile();
    if (err != ESP_OK) {
        s_error = err;
        s_state = SETUP_FAILED;
        return;
    }
    s_ssid[0] = '\0';
    s_ip[0] = '\0';
    s_state = SETUP_READY;
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    switch (s_state) {
    case SETUP_STARTING:
        lv_label_set_text(s_status, "STARTING SETUP HOTSPOT...");
        break;
    case SETUP_READY:
        lv_label_set_text_fmt(s_status,
            "CONNECT PHONE WIFI\n\n%s\nPASS: %s\n\nOPEN %s\n\nDOWN: CLEAR SAVED WIFI",
            SETUP_SSID, SETUP_PASSWORD, SETUP_URL);
        break;
    case SETUP_CONNECTING:
        lv_label_set_text_fmt(s_status,
            "CONNECTING HOME WIFI\n\nSSID: %.24s\n\nSetup hotspot stays active",
            s_ssid);
        break;
    case SETUP_CONNECTED:
        lv_label_set_text_fmt(s_status,
            "WIFI PROFILE ACTIVE\n\nSSID: %.24s\nIP: %s\n\nOPEN ARK CODEX NEXT",
            s_ssid, s_ip);
        break;
    case SETUP_CONNECT_FAILED:
        lv_label_set_text_fmt(s_status,
            "HOME WIFI FAILED\n\nREASON: %u\n\nReconnect %s\nand check password",
            (unsigned)s_disconnect_reason, SETUP_SSID);
        break;
    case SETUP_FAILED:
        lv_label_set_text_fmt(s_status, "SETUP FAILED\n\n%s", esp_err_to_name(s_error));
        break;
    default:
        break;
    }
}

void demo_blufi_enter(void)
{
    s_scr = ui_pixel_screen_create("WIFI SETUP");
    lv_obj_t *panel = ui_pixel_panel_create(s_scr, 18, 48, 204, 205, UI_PAPER);
    s_status = lv_label_create(panel);
    lv_obj_set_width(s_status, 184);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(s_status, lv_color_hex(UI_INK), 0);
    lv_obj_center(s_status);
    lv_label_set_text(s_status, "STARTING SETUP HOTSPOT...");
    ui_pixel_mascot_create(s_scr, 101, 258);
    s_timer = lv_timer_create(tick, 100, NULL);
    lv_screen_load(s_scr);

    s_ssid[0] = '\0';
    s_ip[0] = '\0';
    s_disconnect_reason = 0;
    setup_start();
}

void demo_blufi_exit(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    setup_stop();
    if (s_scr) {
        lv_obj_delete(s_scr);
        s_scr = NULL;
        s_status = NULL;
    }
}

void demo_blufi_key(bsp_btn_t btn, bsp_btn_ev_t ev)
{
    if (ev != BSP_BTN_CLICK || !s_wifi_started) return;
    if (btn == BSP_BTN_OK && s_ssid[0] != '\0') {
        wifi_config_t config = { 0 };
        if (esp_wifi_get_config(WIFI_IF_STA, &config) == ESP_OK) {
            connect_station((const char *)config.sta.ssid,
                            (const char *)config.sta.password);
        }
    } else if (btn == BSP_BTN_DOWN) {
        clear_station_profile();
    }
}
