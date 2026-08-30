#include "demo.h"

#include "codex_link.h"
#include "codex_status.h"
#include "lvgl.h"

#define COLOR_VOID    0x0B0E11
#define COLOR_PANEL   0x151A1F
#define COLOR_LINE    0x4A5158
#define COLOR_TEXT    0xE9EDF0
#define COLOR_MUTED   0x929AA1
#define COLOR_SIGNAL  0xF5C542
#define COLOR_DANGER  0xE45757
#define COLOR_SUCCESS 0x75D69C

static lv_obj_t *s_screen;
static lv_obj_t *s_state_panel;
static lv_obj_t *s_state_label;
static lv_obj_t *s_state_chinese;
static lv_obj_t *s_progress;
static lv_obj_t *s_project;
static lv_obj_t *s_phase;
static lv_obj_t *s_tool;
static lv_obj_t *s_elapsed;
static lv_obj_t *s_link;
static lv_obj_t *s_battery;
static lv_obj_t *s_hint;
static lv_timer_t *s_timer;
static unsigned s_animation;
static unsigned s_page;

static lv_obj_t *panel_create(lv_obj_t *parent, int x, int y, int width, int height)
{
    lv_obj_t *panel = lv_obj_create(parent);
    lv_obj_remove_style_all(panel);
    lv_obj_set_pos(panel, x, y);
    lv_obj_set_size(panel, width, height);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(COLOR_LINE), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_radius(panel, 0, 0);
    return panel;
}

static lv_obj_t *label_create(lv_obj_t *parent, int x, int y, int width,
                              const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
    return label;
}

static uint32_t state_color(codex_run_state_t state)
{
    switch (state) {
    case CODEX_RUN_COMPLETE: return COLOR_SUCCESS;
    case CODEX_RUN_FAILED:   return COLOR_DANGER;
    case CODEX_RUN_WAITING:
    case CODEX_RUN_THINKING:
    case CODEX_RUN_TOOL:     return COLOR_SIGNAL;
    default:                 return COLOR_TEXT;
    }
}

static const char *simple_state(codex_run_state_t state,
                                codex_link_state_t link_state)
{
    if (link_state == CODEX_LINK_FAILED) return "LINK ERROR";
    if (state == CODEX_RUN_OFFLINE) {
        return link_state == CODEX_LINK_CONNECTED ? "CONNECTED" : "CONNECT PC";
    }
    switch (state) {
    case CODEX_RUN_IDLE:     return "READY";
    case CODEX_RUN_THINKING:
    case CODEX_RUN_TOOL:     return "WORKING";
    case CODEX_RUN_WAITING:  return "YOUR TURN";
    case CODEX_RUN_COMPLETE: return "DONE";
    case CODEX_RUN_FAILED:   return "STOPPED";
    case CODEX_RUN_OFFLINE:
    default:                 return "CONNECT PC";
    }
}

/* The bundled Source Han font is deliberately used only for a few fixed
 * phrases. Dynamic project/tool text remains Latin and bounded. */
static const char *simple_state_chinese(codex_run_state_t state,
                                        codex_link_state_t link_state)
{
    if (link_state == CODEX_LINK_FAILED) return "信号中断";
    if (state == CODEX_RUN_OFFLINE) {
        return link_state == CODEX_LINK_CONNECTED ? "等待信号" : "等待 PC";
    }
    switch (state) {
    case CODEX_RUN_IDLE:     return "等待工作";
    case CODEX_RUN_THINKING:
    case CODEX_RUN_TOOL:     return "正在工作";
    case CODEX_RUN_WAITING:  return "等你回答";
    case CODEX_RUN_COMPLETE: return "工作完成";
    case CODEX_RUN_FAILED:   return "工作停止";
    case CODEX_RUN_OFFLINE:
    default:                 return "等待 PC";
    }
}

static void show_details(const codex_status_t *status,
                         codex_link_state_t link_state, int battery_percent)
{
    lv_label_set_text(s_state_label, "DETAILS");
    lv_label_set_text(s_state_chinese, "更多内容");
    lv_obj_set_style_text_color(s_state_label, lv_color_hex(COLOR_SIGNAL), 0);
    lv_obj_set_style_text_color(s_state_chinese, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_border_color(s_state_panel, lv_color_hex(COLOR_SIGNAL), 0);
    lv_obj_set_width(s_progress, 196);
    lv_obj_set_style_bg_color(s_progress, lv_color_hex(COLOR_SIGNAL), 0);
    lv_label_set_text_fmt(s_project, "PROJECT  // %.28s", status->project);
    lv_label_set_text_fmt(s_phase, "PHASE    // %.22s", status->phase);
    lv_label_set_text_fmt(s_tool, "MODULE   // %.22s",
                          status->tool[0] ? status->tool : "--");
    lv_label_set_text_fmt(s_elapsed, "ELAPSED  // %02u:%02u",
                          (unsigned)(status->elapsed_seconds / 60U),
                          (unsigned)(status->elapsed_seconds % 60U));
    lv_label_set_text_fmt(s_link, "BLUETOOTH // %s", codex_link_label(link_state));
    lv_label_set_text(s_hint, "UP/DOWN: MAIN   OK-LONG: EXIT");
    if (battery_percent >= 0) {
        lv_label_set_text_fmt(s_battery, "BAT %d%%", battery_percent);
    } else {
        lv_label_set_text(s_battery, "BAT --");
    }
}

static void refresh(lv_timer_t *timer)
{
    codex_status_t status;
    codex_link_state_t link_state = CODEX_LINK_OFF;
    int battery_percent = -1;
    uint32_t color;
    unsigned width;
    (void)timer;

    codex_status_init(&status);
    codex_link_snapshot(&status, &link_state, &battery_percent);
    if (s_page != 0) {
        show_details(&status, link_state, battery_percent);
        return;
    }

    color = state_color(status.state);
    if (link_state == CODEX_LINK_FAILED) color = COLOR_DANGER;
    lv_label_set_text(s_state_label, simple_state(status.state, link_state));
    lv_label_set_text(s_state_chinese,
                      simple_state_chinese(status.state, link_state));
    lv_obj_set_style_text_color(s_state_label, lv_color_hex(color), 0);
    lv_obj_set_style_text_color(s_state_chinese, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_border_color(s_state_panel, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(s_progress, lv_color_hex(color), 0);

    s_animation = (s_animation + 5U) % 200U;
    if (status.state == CODEX_RUN_THINKING || status.state == CODEX_RUN_TOOL ||
        status.state == CODEX_RUN_WAITING || status.state == CODEX_RUN_OFFLINE) {
        width = s_animation <= 100U ? 20U + s_animation : 220U - s_animation;
    } else if (status.state == CODEX_RUN_COMPLETE) {
        width = 196U;
    } else {
        width = 32U;
    }
    lv_obj_set_width(s_progress, (int)width);

    lv_label_set_text_fmt(s_project, "PROJECT  %.30s", status.project);
    lv_label_set_text_fmt(s_phase, "STATUS   %s", codex_link_label(link_state));
    lv_label_set_text(s_tool, "WIRELESS BLUETOOTH DIRECT");
    lv_label_set_text_fmt(s_elapsed, "TIME     %02u:%02u",
                          (unsigned)(status.elapsed_seconds / 60U),
                          (unsigned)(status.elapsed_seconds % 60U));
    lv_label_set_text(s_link, link_state == CODEX_LINK_ONLINE
                                  ? "PC LINK // ACTIVE"
                                  : "PC LINK // AUTO CONNECT");
    lv_label_set_text(s_hint, "UP/DOWN: DETAILS   OK-LONG: EXIT");
    if (battery_percent >= 0) {
        lv_label_set_text_fmt(s_battery, "BAT %d%%", battery_percent);
    } else {
        lv_label_set_text(s_battery, "BAT --");
    }
}

void demo_codex_enter(void)
{
    lv_obj_t *header;
    lv_obj_t *details;
    lv_obj_t *stripe;
    lv_obj_t *title;

    s_screen = lv_obj_create(NULL);
    lv_obj_remove_style_all(s_screen);
    lv_obj_set_style_bg_color(s_screen, lv_color_hex(COLOR_VOID), 0);
    lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, 0);
    lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);

    header = lv_obj_create(s_screen);
    lv_obj_remove_style_all(header);
    lv_obj_set_size(header, 240, 38);
    lv_obj_set_style_bg_color(header, lv_color_hex(COLOR_SIGNAL), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    title = label_create(header, 10, 7, 150, &lv_font_montserrat_20, COLOR_VOID);
    lv_label_set_text(title, "ARK // CODEX");
    s_battery = label_create(header, 166, 11, 66, &lv_font_montserrat_14, COLOR_VOID);
    lv_obj_set_style_text_align(s_battery, LV_TEXT_ALIGN_RIGHT, 0);

    stripe = panel_create(s_screen, 0, 38, 240, 24);
    lv_obj_set_style_bg_color(stripe, lv_color_hex(COLOR_VOID), 0);
    lv_obj_set_style_border_width(stripe, 0, 0);
    title = label_create(stripe, 7, 2, 226, &lv_font_montserrat_14, COLOR_SIGNAL);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(title, "BLUETOOTH DIRECT // NO WIFI");

    s_state_panel = panel_create(s_screen, 8, 68, 224, 105);
    s_state_label = label_create(s_state_panel, 9, 15, 206,
                                 &lv_font_montserrat_20, COLOR_TEXT);
    lv_obj_set_style_text_align(s_state_label, LV_TEXT_ALIGN_CENTER, 0);
    s_state_chinese = label_create(s_state_panel, 9, 49, 206,
                                   &lv_font_source_han_sans_sc_14_cjk, COLOR_TEXT);
    lv_obj_set_style_text_align(s_state_chinese, LV_TEXT_ALIGN_CENTER, 0);
    s_progress = lv_obj_create(s_state_panel);
    lv_obj_remove_style_all(s_progress);
    lv_obj_set_pos(s_progress, 10, 84);
    lv_obj_set_size(s_progress, 32, 6);
    lv_obj_set_style_bg_color(s_progress, lv_color_hex(COLOR_SIGNAL), 0);
    lv_obj_set_style_bg_opa(s_progress, LV_OPA_COVER, 0);

    details = panel_create(s_screen, 8, 181, 224, 80);
    s_project = label_create(details, 9, 7, 206, &lv_font_montserrat_14, COLOR_TEXT);
    s_phase = label_create(details, 9, 27, 206, &lv_font_montserrat_14, COLOR_TEXT);
    s_tool = label_create(details, 9, 47, 206, &lv_font_montserrat_14, COLOR_TEXT);
    s_elapsed = label_create(details, 9, 61, 206, &lv_font_montserrat_14, COLOR_TEXT);

    s_link = label_create(s_screen, 9, 270, 222, &lv_font_montserrat_14, COLOR_SIGNAL);
    s_hint = label_create(s_screen, 9, 295, 222, &lv_font_montserrat_14, COLOR_MUTED);

    s_animation = 0;
    s_page = 0;
    codex_link_start();
    s_timer = lv_timer_create(refresh, 250, NULL);
    refresh(NULL);
    lv_screen_load(s_screen);
}

void demo_codex_exit(void)
{
    if (s_timer) {
        lv_timer_delete(s_timer);
        s_timer = NULL;
    }
    codex_link_stop();
    if (s_screen) {
        lv_obj_delete(s_screen);
        s_screen = NULL;
    }
    s_state_panel = s_state_label = s_state_chinese = s_progress = NULL;
    s_project = s_phase = s_tool = s_elapsed = NULL;
    s_link = s_battery = s_hint = NULL;
}

void demo_codex_key(bsp_btn_t btn, bsp_btn_ev_t event)
{
    if (event != BSP_BTN_CLICK) return;
    if (btn == BSP_BTN_UP || btn == BSP_BTN_DOWN || btn == BSP_BTN_OK) {
        s_page = (s_page + 1U) % 2U;
        refresh(NULL);
    }
}
