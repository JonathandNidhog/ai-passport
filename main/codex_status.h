#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CODEX_PROJECT_MAX 40
#define CODEX_PHASE_MAX   32
#define CODEX_TOOL_MAX    32

typedef enum {
    CODEX_RUN_OFFLINE = 0,
    CODEX_RUN_IDLE,
    CODEX_RUN_THINKING,
    CODEX_RUN_TOOL,
    CODEX_RUN_WAITING,
    CODEX_RUN_COMPLETE,
    CODEX_RUN_FAILED,
} codex_run_state_t;

typedef struct {
    uint32_t sequence;
    uint32_t elapsed_seconds;
    codex_run_state_t state;
    char project[CODEX_PROJECT_MAX];
    char phase[CODEX_PHASE_MAX];
    char tool[CODEX_TOOL_MAX];
    bool connected;
} codex_status_t;

void codex_status_init(codex_status_t *status);

// Parse one version-1 bridge response. The destination is changed only when the
// complete message is valid. Text is bounded so a LAN peer cannot exhaust RAM.
bool codex_status_parse_json(const char *json, size_t length, codex_status_t *status);

const char *codex_status_label(codex_run_state_t state);
