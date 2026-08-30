#include "codex_link.h"

#include "bsp_battery.h"
#include "demo_radio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>

#define CODEX_STALE_MS 5000
#define CODEX_PACKET_MAX 256

static const char *TAG = "codex_link";
static const char *DEVICE_NAME = "ARK Codex";

/* UUID text forms used by the computer bridge:
 * service:        7d3a0001-6c6f-4f43-8a52-4b434f444558
 * status write:   7d3a0002-6c6f-4f43-8a52-4b434f444558 */
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(
    0x58, 0x45, 0x44, 0x4f, 0x43, 0x4b, 0x52, 0x8a,
    0x43, 0x4f, 0x6f, 0x6c, 0x01, 0x00, 0x3a, 0x7d);
static const ble_uuid128_t STATUS_UUID = BLE_UUID128_INIT(
    0x58, 0x45, 0x44, 0x4f, 0x43, 0x4b, 0x52, 0x8a,
    0x43, 0x4f, 0x6f, 0x6c, 0x02, 0x00, 0x3a, 0x7d);

static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_host_stopped;
static codex_status_t s_status;
static codex_link_state_t s_link_state;
static int s_battery_percent = -1;
static int64_t s_last_packet_ms;
static int64_t s_next_battery_ms;
static uint16_t s_connection = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_addr_type;
static bool s_initialized;
static bool s_host_started;
static volatile bool s_start_requested;

static int gap_event(struct ble_gap_event *event, void *arg);

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void set_link_state(codex_link_state_t state)
{
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_link_state = state;
        xSemaphoreGive(s_lock);
    } else if (!s_lock) {
        s_link_state = state;
    }
}

/* Runs in the NimBLE host task. The characteristic accepts one bounded JSON
 * status packet, so malformed nearby writes cannot grow device memory use. */
static int status_access(uint16_t connection, uint16_t attribute,
                         struct ble_gatt_access_ctxt *context, void *arg)
{
    char packet[CODEX_PACKET_MAX + 1];
    uint16_t length;
    codex_status_t parsed;
    (void)connection;
    (void)attribute;
    (void)arg;

    if (context->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    length = OS_MBUF_PKTLEN(context->om);
    if (length == 0 || length > CODEX_PACKET_MAX) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    if (ble_hs_mbuf_to_flat(context->om, packet, length, NULL) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    packet[length] = '\0';
    if (!codex_status_parse_json(packet, length, &parsed)) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_status = parsed;
        s_last_packet_ms = now_ms();
        s_link_state = CODEX_LINK_ONLINE;
        xSemaphoreGive(s_lock);
    }
    return 0;
}

static const struct ble_gatt_svc_def GATT_SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &STATUS_UUID.u,
                .access_cb = status_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            { 0 },
        },
    },
    { 0 },
};

static int advertise(void)
{
    struct ble_hs_adv_fields fields = { 0 };
    struct ble_hs_adv_fields response = { 0 };
    struct ble_gap_adv_params params = { 0 };
    int rc;

    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = (ble_uuid128_t *)&SERVICE_UUID;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) return rc;

    response.name = (const uint8_t *)DEVICE_NAME;
    response.name_len = strlen(DEVICE_NAME);
    response.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&response);
    if (rc != 0) return rc;

    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &params,
                           gap_event, NULL);
    if (rc == 0) set_link_state(CODEX_LINK_ADVERTISING);
    return rc;
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                s_connection = event->connect.conn_handle;
                s_link_state = CODEX_LINK_CONNECTED;
                xSemaphoreGive(s_lock);
            }
        } else if (s_start_requested) {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_connection = BLE_HS_CONN_HANDLE_NONE;
            s_status.connected = false;
            s_status.state = CODEX_RUN_OFFLINE;
            s_link_state = CODEX_LINK_ADVERTISING;
            xSemaphoreGive(s_lock);
        }
        if (s_start_requested) advertise();
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_start_requested) advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void on_reset(int reason)
{
    ESP_LOGE(TAG, "NimBLE reset: %d", reason);
    set_link_state(CODEX_LINK_FAILED);
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) rc = ble_hs_id_infer_auto(0, &s_addr_type);
    if (rc == 0 && s_start_requested) rc = advertise();
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE advertising failed: %d", rc);
        set_link_state(CODEX_LINK_FAILED);
    }
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    if (s_host_stopped) xSemaphoreGive(s_host_stopped);
    nimble_port_freertos_deinit();
}

esp_err_t codex_link_start(void)
{
    int rc;
    esp_err_t err;

    if (s_host_started) return ESP_OK;
    s_lock = xSemaphoreCreateMutex();
    s_host_stopped = xSemaphoreCreateBinary();
    if (!s_lock || !s_host_stopped) {
        err = ESP_ERR_NO_MEM;
        goto fail;
    }
    codex_status_init(&s_status);
    s_link_state = CODEX_LINK_STARTING;
    s_battery_percent = -1;
    s_last_packet_ms = 0;
    s_next_battery_ms = 0;
    s_connection = BLE_HS_CONN_HANDLE_NONE;
    s_start_requested = false;

    err = demo_radio_nvs_prepare();
    if (err != ESP_OK) goto fail;
    err = nimble_port_init();
    if (err != ESP_OK) goto fail;
    s_initialized = true;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    rc = ble_svc_gap_device_name_set(DEVICE_NAME);
    if (rc == 0) rc = ble_gatts_count_cfg(GATT_SERVICES);
    if (rc == 0) rc = ble_gatts_add_svcs(GATT_SERVICES);
    if (rc != 0) {
        err = ESP_FAIL;
        goto fail;
    }

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    s_start_requested = true;
    s_host_started = true;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "direct BLE bridge ready as '%s'", DEVICE_NAME);
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "start failed: %s", esp_err_to_name(err));
    s_start_requested = false;
    if (s_initialized && !s_host_started) {
        nimble_port_deinit();
        s_initialized = false;
    }
    set_link_state(CODEX_LINK_FAILED);
    return err;
}

void codex_link_stop(void)
{
    s_start_requested = false;
    if (s_host_started) {
        ble_gap_adv_stop();
        if (s_connection != BLE_HS_CONN_HANDLE_NONE) {
            ble_gap_terminate(s_connection, BLE_ERR_REM_USER_CONN_TERM);
        }
        int rc = nimble_port_stop();
        if (rc == 0 && s_host_stopped) {
            xSemaphoreTake(s_host_stopped, portMAX_DELAY);
        } else if (rc != 0) {
            ESP_LOGE(TAG, "NimBLE stop failed: %d", rc);
        }
        s_host_started = false;
    }
    if (s_initialized) {
        nimble_port_deinit();
        s_initialized = false;
    }
    if (s_host_stopped) {
        vSemaphoreDelete(s_host_stopped);
        s_host_stopped = NULL;
    }
    if (s_lock) {
        vSemaphoreDelete(s_lock);
        s_lock = NULL;
    }
    s_connection = BLE_HS_CONN_HANDLE_NONE;
    s_link_state = CODEX_LINK_OFF;
}

void codex_link_snapshot(codex_status_t *status, codex_link_state_t *link_state,
                         int *battery_percent)
{
    int64_t current = now_ms();
    if (current >= s_next_battery_ms) {
        int percent = bsp_battery_soc();
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_battery_percent = percent;
            s_next_battery_ms = current + 30000;
            xSemaphoreGive(s_lock);
        }
    }
    if (!s_lock || xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        if (link_state) *link_state = s_link_state;
        return;
    }
    if (s_status.connected && s_last_packet_ms > 0 &&
        current - s_last_packet_ms > CODEX_STALE_MS) {
        s_status.connected = false;
        s_status.state = CODEX_RUN_OFFLINE;
        s_link_state = s_connection == BLE_HS_CONN_HANDLE_NONE
                           ? CODEX_LINK_ADVERTISING
                           : CODEX_LINK_CONNECTED;
    }
    if (status) *status = s_status;
    if (link_state) *link_state = s_link_state;
    if (battery_percent) *battery_percent = s_battery_percent;
    xSemaphoreGive(s_lock);
}

const char *codex_link_label(codex_link_state_t state)
{
    switch (state) {
    case CODEX_LINK_STARTING:    return "STARTING BLUETOOTH";
    case CODEX_LINK_ADVERTISING: return "WAITING FOR PC";
    case CODEX_LINK_CONNECTED:   return "PC CONNECTED";
    case CODEX_LINK_ONLINE:      return "LIVE";
    case CODEX_LINK_FAILED:      return "BLUETOOTH ERROR";
    case CODEX_LINK_OFF:
    default:                     return "OFFLINE";
    }
}
