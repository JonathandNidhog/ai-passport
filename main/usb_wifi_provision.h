#pragma once

#include "esp_err.h"

// Start the application-lifetime USB console receiver. It polls the existing
// USB-Serial/JTAG console without installing a second driver or touching LVGL.
esp_err_t usb_wifi_provision_start(void);
