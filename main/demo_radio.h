#pragma once

#include "esp_err.h"
#include <stddef.h>

// Wi-Fi 与 NimBLE 都依赖 NVS；只初始化，不在失败时擦除用户数据。
esp_err_t demo_radio_nvs_prepare(void);

// Wi-Fi 默认 STA netif 依赖这两个全局服务。它们按应用生命周期保留。
esp_err_t demo_radio_network_prepare(void);

// Persist the one user Wi-Fi profile used by USB provisioning, browser setup,
// and ARK Codex. Password data is never logged by these APIs.
esp_err_t demo_radio_save_wifi_profile(const char *ssid, const char *password);
esp_err_t demo_radio_load_wifi_profile(char *ssid, size_t ssid_size,
                                       char *password, size_t password_size);
esp_err_t demo_radio_clear_wifi_profile(void);
