#include "codex_status.h"

#include "cJSON.h"
#include <limits.h>
#include <string.h>

static bool copy_text(char *destination, size_t size, const cJSON *value)
{
    size_t length;

    if (size == 0 || !cJSON_IsString(value) || value->valuestring == NULL) return false;
    length = strnlen(value->valuestring, size);
    if (length >= size) return false;
    memcpy(destination, value->valuestring, length + 1);
    return true;
}
static bool parse_u32(const cJSON *value, uint32_t *result)
{
    if (!cJSON_IsNumber(value) || value->valuedouble < 0 ||
        value->valuedouble > UINT32_MAX) {
        return false;
    }
    *result = (uint32_t)value->valuedouble;
    return (double)*result == value->valuedouble;
}

static bool parse_state(const char *value, const char *phase, codex_run_state_t *state)
{
    if (strcmp(value, "offline") == 0) {
        *state = CODEX_RUN_OFFLINE;
    } else if (strcmp(value, "idle") == 0) {
        *state = CODEX_RUN_IDLE;
    } else if (strcmp(value, "thinking") == 0) {
        *state = CODEX_RUN_THINKING;
    } else if (strcmp(value, "working") == 0) {
        *state = phase != NULL && strcmp(phase, "tool") == 0
                     ? CODEX_RUN_TOOL
                     : CODEX_RUN_THINKING;
    } else if (strcmp(value, "tool") == 0) {
        *state = CODEX_RUN_TOOL;
    } else if (strcmp(value, "waiting") == 0) {
        *state = CODEX_RUN_WAITING;
    } else if (strcmp(value, "complete") == 0) {
        *state = CODEX_RUN_COMPLETE;
    } else if (strcmp(value, "failed") == 0 || strcmp(value, "interrupted") == 0) {
        *state = CODEX_RUN_FAILED;
    } else {
        return false;
    }
    return true;
}

void codex_status_init(codex_status_t *status)
{
    if (status == NULL) return;
    memset(status, 0, sizeof(*status));
    status->state = CODEX_RUN_OFFLINE;
    strcpy(status->project, "AI PASSPORT");
    strcpy(status->phase, "NO SIGNAL");
}

bool codex_status_parse_json(const char *json, size_t length, codex_status_t *status)
{
    cJSON *root;
    const cJSON *version;
    const cJSON *sequence;
    const cJSON *elapsed;
    const cJSON *state_value;
    const cJSON *project;
    const cJSON *phase;
    const cJSON *tool;
    codex_status_t parsed;
    const char *end = NULL;

    if (json == NULL || status == NULL || length == 0 || length > 768) return false;
    root = cJSON_ParseWithLengthOpts(json, length, &end, false);
    if (root == NULL || end != json + length || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }

    version = cJSON_GetObjectItemCaseSensitive(root, "v");
    sequence = cJSON_GetObjectItemCaseSensitive(root, "seq");
    elapsed = cJSON_GetObjectItemCaseSensitive(root, "elapsed_s");
    state_value = cJSON_GetObjectItemCaseSensitive(root, "state");
    project = cJSON_GetObjectItemCaseSensitive(root, "project");
    phase = cJSON_GetObjectItemCaseSensitive(root, "phase");
    tool = cJSON_GetObjectItemCaseSensitive(root, "tool");

    codex_status_init(&parsed);
    if (!cJSON_IsNumber(version) || version->valueint != 1 ||
        !parse_u32(sequence, &parsed.sequence) ||
        !parse_u32(elapsed, &parsed.elapsed_seconds) ||
        !copy_text(parsed.project, sizeof(parsed.project), project) ||
        !copy_text(parsed.phase, sizeof(parsed.phase), phase) ||
        !copy_text(parsed.tool, sizeof(parsed.tool), tool) ||
        !cJSON_IsString(state_value) || state_value->valuestring == NULL ||
        !parse_state(state_value->valuestring, parsed.phase, &parsed.state)) {
        cJSON_Delete(root);
        return false;
    }

    parsed.connected = true;
    *status = parsed;
    cJSON_Delete(root);
    return true;
}

const char *codex_status_label(codex_run_state_t state)
{
    switch (state) {
    case CODEX_RUN_IDLE:     return "STANDBY";
    case CODEX_RUN_THINKING: return "ANALYZING";
    case CODEX_RUN_TOOL:     return "OPERATION ACTIVE";
    case CODEX_RUN_WAITING:  return "AUTHORIZATION";
    case CODEX_RUN_COMPLETE: return "MISSION COMPLETE";
    case CODEX_RUN_FAILED:   return "OPERATION FAILED";
    case CODEX_RUN_OFFLINE:
    default:                 return "SIGNAL LOST";
    }
}
