#include "demo_radio.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <string.h>

static const char *TAG = "demo_radio";

static bool s_nvs_ready;
static bool s_netif_ready;
static bool s_event_loop_ready;

#define WIFI_NVS_NAMESPACE "ark_wifi"
#define WIFI_NVS_SSID_KEY  "ssid"
#define WIFI_NVS_PASS_KEY  "pass"

esp_err_t demo_radio_nvs_prepare(void)
{
    if (s_nvs_ready) return ESP_OK;

    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        // 示例不能为了启动无线功能而擦除未来应用可能已经保存的数据。
        ESP_LOGE(TAG, "NVS 初始化失败: %s;未自动擦除分区", esp_err_to_name(err));
        return err;
    }
    s_nvs_ready = true;
    return ESP_OK;
}

esp_err_t demo_radio_network_prepare(void)
{
    if (!s_netif_ready) {
        esp_err_t err = esp_netif_init();
        if (err != ESP_OK) return err;
        s_netif_ready = true;
    }
    if (!s_event_loop_ready) {
        esp_err_t err = esp_event_loop_create_default();
        if (err != ESP_OK) return err;
        s_event_loop_ready = true;
    }
    return ESP_OK;
}

esp_err_t demo_radio_save_wifi_profile(const char *ssid, const char *password)
{
    nvs_handle_t handle;
    if (!ssid || !password || strnlen(ssid, 33) == 0 || strnlen(ssid, 33) > 32 ||
        strnlen(password, 64) > 63) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = demo_radio_nvs_prepare();
    if (err != ESP_OK) return err;
    err = nvs_open(WIFI_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_str(handle, WIFI_NVS_SSID_KEY, ssid);
    if (err == ESP_OK) err = nvs_set_str(handle, WIFI_NVS_PASS_KEY, password);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

esp_err_t demo_radio_load_wifi_profile(char *ssid, size_t ssid_size,
                                       char *password, size_t password_size)
{
    nvs_handle_t handle;
    size_t stored_ssid_size = ssid_size;
    size_t stored_password_size = password_size;
    if (!ssid || ssid_size < 33 || !password || password_size < 64) {
        return ESP_ERR_INVALID_ARG;
    }
    ssid[0] = '\0';
    password[0] = '\0';
    esp_err_t err = demo_radio_nvs_prepare();
    if (err != ESP_OK) return err;
    err = nvs_open(WIFI_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) return err;
    err = nvs_get_str(handle, WIFI_NVS_SSID_KEY, ssid, &stored_ssid_size);
    if (err == ESP_OK) {
        err = nvs_get_str(handle, WIFI_NVS_PASS_KEY, password, &stored_password_size);
    }
    nvs_close(handle);
    if (err != ESP_OK || ssid[0] == '\0') {
        ssid[0] = '\0';
        password[0] = '\0';
        return err == ESP_OK ? ESP_ERR_NVS_NOT_FOUND : err;
    }
    return ESP_OK;
}

esp_err_t demo_radio_clear_wifi_profile(void)
{
    nvs_handle_t handle;
    esp_err_t err = demo_radio_nvs_prepare();
    if (err != ESP_OK) return err;
    err = nvs_open(WIFI_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    esp_err_t ssid_err = nvs_erase_key(handle, WIFI_NVS_SSID_KEY);
    esp_err_t pass_err = nvs_erase_key(handle, WIFI_NVS_PASS_KEY);
    if (ssid_err == ESP_ERR_NVS_NOT_FOUND) ssid_err = ESP_OK;
    if (pass_err == ESP_ERR_NVS_NOT_FOUND) pass_err = ESP_OK;
    err = ssid_err != ESP_OK ? ssid_err : pass_err;
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}
