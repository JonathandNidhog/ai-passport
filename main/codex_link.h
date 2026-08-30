#pragma once

#include "codex_status.h"
#include "esp_err.h"

typedef enum {
    CODEX_LINK_OFF = 0,
    CODEX_LINK_STARTING,
    CODEX_LINK_ADVERTISING,
    CODEX_LINK_CONNECTED,
    CODEX_LINK_ONLINE,
    CODEX_LINK_FAILED,
} codex_link_state_t;

esp_err_t codex_link_start(void);
void codex_link_stop(void);
void codex_link_snapshot(codex_status_t *status, codex_link_state_t *link_state,
                         int *battery_percent);
const char *codex_link_label(codex_link_state_t state);
