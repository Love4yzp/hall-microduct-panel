#include "settings_view.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "i18n.h"
#include "i18n_model.h"
#include "lv_port.h"
#include "nav.h"
#include "page_style.h"
#include "sdkconfig.h"
#include "view_data.h"
#include "view_event.h"

LV_FONT_DECLARE(lv_font_montserrat_20);
LV_FONT_DECLARE(lv_font_montserrat_24);
LV_FONT_DECLARE(lv_font_montserrat_28);
LV_FONT_DECLARE(ui_font_zh18);
LV_FONT_DECLARE(ui_font_zh24);

static const char *TAG = "settings-view";

static lv_obj_t *s_settings_modal = NULL;
static lv_obj_t *s_settings_back_lbl = NULL;
static lv_obj_t *s_settings_title_lbl = NULL;
static lv_obj_t *s_settings_ip_label = NULL;
static lv_obj_t *s_settings_wifi_lbl = NULL;
static lv_obj_t *s_settings_display_lbl = NULL;
static lv_obj_t *s_settings_broker_lbl = NULL;
static lv_obj_t *s_settings_lang_lbl = NULL;
static lv_obj_t *s_settings_lang_zh_btn = NULL;
static lv_obj_t *s_settings_lang_en_btn = NULL;
static lv_obj_t *s_settings_lang_reason_lbl = NULL;
static char s_cached_ip[16] = "";

static void settings_refresh_ip_label(void)
{
	if(!s_settings_ip_label)
	{
		return;
	}

	if(s_cached_ip[0] != '\0')
	{
		char buf[48];
		snprintf(buf, sizeof(buf), i18n_str(I18N_SETTINGS_IP_FMT), s_cached_ip);
		lv_label_set_text(s_settings_ip_label, buf);
	}
	else
	{
		lv_label_set_text(s_settings_ip_label, i18n_str(I18N_SETTINGS_IP_DISCONNECTED));
	}
}

static void settings_refresh_lang_controls(void)
{
	enum app_lang lang = i18n_get_lang();
	bool blocked = i18n_model_is_switch_blocked();

	if(s_settings_lang_zh_btn)
	{
		lv_obj_set_state(s_settings_lang_zh_btn, LV_STATE_CHECKED, lang == APP_LANG_ZH);
		lv_obj_set_state(s_settings_lang_zh_btn, LV_STATE_DISABLED, blocked);
	}
	if(s_settings_lang_en_btn)
	{
		lv_obj_set_state(s_settings_lang_en_btn, LV_STATE_CHECKED, lang == APP_LANG_EN);
		lv_obj_set_state(s_settings_lang_en_btn, LV_STATE_DISABLED, blocked);
	}
	if(s_settings_lang_reason_lbl)
	{
		lv_label_set_text(s_settings_lang_reason_lbl, i18n_str(I18N_SETTINGS_LANG_LOCKED));
		if(blocked)
		{
			lv_obj_remove_flag(s_settings_lang_reason_lbl, LV_OBJ_FLAG_HIDDEN);
		}
		else
		{
			lv_obj_add_flag(s_settings_lang_reason_lbl, LV_OBJ_FLAG_HIDDEN);
		}
	}
}

static void settings_refresh_texts(void)
{
	if(s_settings_back_lbl)
	{
		lv_label_set_text(s_settings_back_lbl, i18n_str(I18N_COMMON_BACK));
	}
	if(s_settings_title_lbl)
	{
		lv_label_set_text(s_settings_title_lbl, i18n_str(I18N_SETTINGS_TITLE));
	}
	if(s_settings_wifi_lbl)
	{
		lv_label_set_text(s_settings_wifi_lbl, i18n_str(I18N_SETTINGS_WIFI));
	}
	if(s_settings_display_lbl)
	{
		lv_label_set_text(s_settings_display_lbl, i18n_str(I18N_SETTINGS_DISPLAY));
	}
	if(s_settings_broker_lbl)
	{
		lv_label_set_text(s_settings_broker_lbl, i18n_str(I18N_SETTINGS_BROKER_BTN));
	}
	if(s_settings_lang_lbl)
	{
		lv_label_set_text(s_settings_lang_lbl, i18n_str(I18N_SETTINGS_LANGUAGE));
	}
	settings_refresh_ip_label();
	settings_refresh_lang_controls();
}

static void settings_view_event_handler(
	void *handler_args, enum view_event_id id, const void *event_data)
{
	(void)handler_args;
	if(id == VIEW_EVENT_WIFI_ST)
	{
		if(!event_data)
		{
			return;
		}
		const struct view_data_wifi_st *wifi_st =
			(const struct view_data_wifi_st *)event_data;

		lv_port_sem_take();
		if(wifi_st->has_ip && wifi_st->ip[0] != '\0')
		{
			snprintf(s_cached_ip, sizeof(s_cached_ip), "%.*s",
					 (int)(sizeof(s_cached_ip) - 1), wifi_st->ip);
		}
		else
		{
			s_cached_ip[0] = '\0';
		}
		settings_refresh_ip_label();
		lv_port_sem_give();
	}
	else if(id == VIEW_EVENT_SHOWROOM_STATE)
	{
		lv_port_sem_take();
		settings_refresh_lang_controls();
		lv_port_sem_give();
	}
	else if(id == VIEW_EVENT_LANG_CHANGED)
	{
		lv_port_sem_take();
		settings_refresh_texts();
		lv_port_sem_give();
	}
}

static void settings_hide_modal(void)
{
	if(s_settings_modal)
	{
		lv_obj_add_flag(s_settings_modal, LV_OBJ_FLAG_HIDDEN);
	}
}

static bool settings_post_screen(enum start_screen screen)
{
	uint8_t screen_id = (uint8_t)screen;
	view_event_delivery_t delivery = view_event_post_command(
		VIEW_EVENT_SCREEN_START, &screen_id, sizeof(screen_id));
	if(delivery != VIEW_EVENT_DELIVERY_ENQUEUED)
	{
		ESP_LOGE(TAG, "screen command rejected: delivery=%d", (int)delivery);
		return false;
	}
	return true;
}

static void settings_post_lang(enum app_lang lang)
{
	if(i18n_model_is_switch_blocked())
	{
		settings_refresh_lang_controls();
		return;
	}
	uint8_t raw = (uint8_t)lang;
	view_event_delivery_t delivery = view_event_post_command(
		VIEW_EVENT_LANG_SET, &raw, sizeof(raw));
	if(delivery != VIEW_EVENT_DELIVERY_ENQUEUED)
	{
		ESP_LOGE(TAG, "lang command rejected: delivery=%d", (int)delivery);
	}
}

static void settings_on_lang_zh(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		settings_post_lang(APP_LANG_ZH);
	}
}

static void settings_on_lang_en(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		settings_post_lang(APP_LANG_EN);
	}
}

static void settings_open_wifi(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		(void)settings_post_screen(SCREEN_WIFI_CONFIG);
	}
}

static void settings_open_display(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		(void)settings_post_screen(SCREEN_DISPLAY_MODAL);
	}
}

static void settings_open_broker(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		(void)settings_post_screen(SCREEN_BROKER_MODAL);
	}
}

static void settings_on_back(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		settings_hide_modal();
	}
}

void settings_view_show(void)
{
	if(!s_settings_modal)
	{
		return;
	}

	settings_refresh_texts();
	lv_obj_remove_flag(s_settings_modal, LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(s_settings_modal);
}

static void settings_on_gear(lv_event_t *e)
{
	if(lv_event_get_code(e) == LV_EVENT_CLICKED)
	{
		settings_view_show();
	}
}

static void settings_style_card(lv_obj_t *card, lv_color_t color)
{
	lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(card, color, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(card, LV_OPA_80, LV_PART_MAIN | LV_STATE_PRESSED);
	lv_obj_set_style_border_width(card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_radius(card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_shadow_width(card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(card, lv_color_white(), LV_PART_MAIN | LV_STATE_DEFAULT);
}

static lv_obj_t *settings_create_card(lv_obj_t *parent, int32_t x, int32_t y,
									  lv_color_t color, const char *label,
									  const char *icon, lv_event_cb_t cb)
{
	lv_obj_t *card = lv_button_create(parent);
	lv_obj_set_size(card, 180, 128);
	lv_obj_set_pos(card, x, y);
	settings_style_card(card, color);
	lv_obj_add_event_cb(card, cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *icon_label = lv_label_create(card);
	lv_label_set_text(icon_label, icon);
	lv_obj_set_style_text_font(icon_label, &lv_font_montserrat_28,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(icon_label, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_align(icon_label, LV_ALIGN_CENTER);
	lv_obj_set_y(icon_label, -22);

	lv_obj_t *title = lv_label_create(card);
	lv_label_set_text(title, label);
	lv_obj_set_style_text_font(title, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(title, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_align(title, LV_ALIGN_CENTER);
	lv_obj_set_y(title, 30);
	return title;
}

static lv_obj_t *settings_create_lang_btn(
	lv_obj_t *parent, const char *self_name, lv_event_cb_t cb)
{
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_size(btn, 102, 42);
	lv_obj_set_style_bg_color(btn, lv_color_hex(0x282E34),
							  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(btn, LV_OPA_COVER,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_color(btn, lv_color_hex(0x1976D2),
							  LV_PART_MAIN | LV_STATE_CHECKED);
	lv_obj_set_style_bg_color(btn, lv_color_hex(0x202428),
							  LV_PART_MAIN | LV_STATE_DISABLED);
	lv_obj_set_style_text_opa(btn, LV_OPA_50,
							  LV_PART_MAIN | LV_STATE_DISABLED);
	lv_obj_set_style_border_width(btn, 1, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_border_color(btn, lv_color_hex(0x4A545E),
								  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_border_color(btn, lv_color_hex(0x4FC3F7),
								  LV_PART_MAIN | LV_STATE_CHECKED);
	lv_obj_set_style_radius(btn, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(btn, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *lbl = lv_label_create(btn);
	lv_label_set_text(lbl, self_name);
	lv_obj_set_style_text_font(lbl, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(lbl, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_center(lbl);
	return btn;
}

static void settings_create_gear_button(lv_obj_t *tile)
{
	lv_obj_t *button = lv_button_create(tile);
	lv_obj_set_size(button, 52, 52);
	lv_obj_set_align(button, LV_ALIGN_TOP_LEFT);
	lv_obj_set_pos(button, 14, 14);
	lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(button, lv_color_hex(0x101418),
							  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_color(button, lv_color_hex(0x2a3036),
							  LV_PART_MAIN | LV_STATE_PRESSED);
	lv_obj_set_style_bg_opa(button, LV_OPA_40,
							LV_PART_MAIN | LV_STATE_PRESSED);
	lv_obj_set_style_border_width(button, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_radius(button, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(button, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_shadow_width(button, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_add_event_cb(button, settings_on_gear, LV_EVENT_CLICKED, NULL);

	lv_obj_t *label = lv_label_create(button);
	lv_label_set_text(label, LV_SYMBOL_SETTINGS);
	lv_obj_set_style_text_font(label, &lv_font_montserrat_28,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(label, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_center(label);
}

static void settings_create_modal(void)
{
	if(s_settings_modal)
	{
		return;
	}

	s_settings_modal = lv_obj_create(lv_layer_top());
	lv_obj_set_size(s_settings_modal, CONFIG_LCD_EVB_SCREEN_WIDTH,
					CONFIG_LCD_EVB_SCREEN_HEIGHT);
	lv_obj_set_align(s_settings_modal, LV_ALIGN_CENTER);
	lv_obj_add_flag(s_settings_modal, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_remove_flag(s_settings_modal,
					   LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
	lv_obj_set_style_bg_color(s_settings_modal, lv_color_hex(0x101418),
							  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(s_settings_modal, LV_OPA_COVER,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_border_width(s_settings_modal, 0,
								  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_radius(s_settings_modal, 0,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(s_settings_modal, 0,
							 LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_add_flag(s_settings_modal, LV_OBJ_FLAG_HIDDEN);

	lv_obj_t *header = lv_obj_create(s_settings_modal);
	lv_obj_set_size(header, CONFIG_LCD_EVB_SCREEN_WIDTH, 85);
	lv_obj_set_align(header, LV_ALIGN_TOP_MID);
	lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_border_opa(header, LV_OPA_TRANSP,
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(header, 0, LV_PART_MAIN | LV_STATE_DEFAULT);

	lv_obj_t *back = lv_button_create(header);
	lv_obj_set_size(back, 108, 50);
	lv_obj_set_pos(back, 10, 17);
	lv_obj_set_style_bg_opa(back, LV_OPA_TRANSP,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_color(back, lv_color_hex(0x2a3036),
							  LV_PART_MAIN | LV_STATE_PRESSED);
	lv_obj_set_style_bg_opa(back, LV_OPA_40,
							LV_PART_MAIN | LV_STATE_PRESSED);
	lv_obj_set_style_border_width(back, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_radius(back, 10, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_all(back, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_shadow_width(back, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_flex_flow(back, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(back, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
						  LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(back, 6, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_add_event_cb(back, settings_on_back, LV_EVENT_CLICKED, NULL);

	lv_obj_t *back_icon = lv_label_create(back);
	lv_label_set_text(back_icon, LV_SYMBOL_LEFT);
	lv_obj_set_style_text_color(back_icon, lv_color_hex(0xe7ecef),
								LV_PART_MAIN | LV_STATE_DEFAULT);

	s_settings_back_lbl = lv_label_create(back);
	lv_label_set_text(s_settings_back_lbl, i18n_str(I18N_COMMON_BACK));
	lv_obj_set_style_text_font(s_settings_back_lbl, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_back_lbl, lv_color_hex(0xe7ecef),
								LV_PART_MAIN | LV_STATE_DEFAULT);

	s_settings_title_lbl = lv_label_create(header);
	lv_label_set_text(s_settings_title_lbl, i18n_str(I18N_SETTINGS_TITLE));
	lv_obj_set_style_text_font(s_settings_title_lbl, &ui_font_zh24,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_title_lbl, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_align(s_settings_title_lbl, LV_ALIGN_BOTTOM_MID);

	s_settings_ip_label = lv_label_create(s_settings_modal);
	lv_label_set_text(s_settings_ip_label, i18n_str(I18N_SETTINGS_IP_DISCONNECTED));
	lv_obj_set_style_text_font(s_settings_ip_label, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_ip_label, lv_color_hex(0xe7ecef),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_align(s_settings_ip_label, LV_ALIGN_TOP_MID);
	lv_obj_set_y(s_settings_ip_label, 96);

	s_settings_wifi_lbl = settings_create_card(
		s_settings_modal, 50, 134, lv_color_hex(0x4EACE4),
		i18n_str(I18N_SETTINGS_WIFI), LV_SYMBOL_WIFI, settings_open_wifi);
	s_settings_display_lbl = settings_create_card(
		s_settings_modal, 250, 134, lv_color_hex(0xEEBF41),
		i18n_str(I18N_SETTINGS_DISPLAY), LV_SYMBOL_IMAGE, settings_open_display);

	lv_obj_t *broker = lv_button_create(s_settings_modal);
	lv_obj_set_size(broker, 380, 54);
	lv_obj_set_pos(broker, 50, 282);
	settings_style_card(broker, lv_color_hex(0xE66D39));
	lv_obj_add_event_cb(broker, settings_open_broker, LV_EVENT_CLICKED, NULL);

	s_settings_broker_lbl = lv_label_create(broker);
	lv_label_set_text(s_settings_broker_lbl, i18n_str(I18N_SETTINGS_BROKER_BTN));
	lv_obj_set_style_text_font(s_settings_broker_lbl, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_broker_lbl, lv_color_white(),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_center(s_settings_broker_lbl);

	lv_obj_t *lang_card = lv_obj_create(s_settings_modal);
	lv_obj_set_size(lang_card, 380, 58);
	lv_obj_set_pos(lang_card, 50, 354);
	lv_obj_remove_flag(lang_card, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(lang_card, lv_color_hex(0x1E242B),
							  LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_bg_opa(lang_card, LV_OPA_COVER,
							LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_border_width(lang_card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_radius(lang_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_hor(lang_card, 14, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_ver(lang_card, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_pad_column(lang_card, 8, LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_flex_flow(lang_card, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(lang_card, LV_FLEX_ALIGN_SPACE_BETWEEN,
						  LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	s_settings_lang_lbl = lv_label_create(lang_card);
	lv_label_set_text(s_settings_lang_lbl, i18n_str(I18N_SETTINGS_LANGUAGE));
	lv_obj_set_style_text_font(s_settings_lang_lbl, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_lang_lbl, lv_color_hex(0xe7ecef),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_flex_grow(s_settings_lang_lbl, 1);

	s_settings_lang_zh_btn = settings_create_lang_btn(
		lang_card, i18n_lang_name(APP_LANG_ZH), settings_on_lang_zh);
	s_settings_lang_en_btn = settings_create_lang_btn(
		lang_card, i18n_lang_name(APP_LANG_EN), settings_on_lang_en);

	s_settings_lang_reason_lbl = lv_label_create(s_settings_modal);
	lv_label_set_text(s_settings_lang_reason_lbl, i18n_str(I18N_SETTINGS_LANG_LOCKED));
	lv_obj_set_style_text_font(s_settings_lang_reason_lbl, &ui_font_zh18,
							   LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_style_text_color(s_settings_lang_reason_lbl, lv_color_hex(0xFFB74D),
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_width(s_settings_lang_reason_lbl, 400);
	lv_obj_set_style_text_align(s_settings_lang_reason_lbl, LV_TEXT_ALIGN_CENTER,
								LV_PART_MAIN | LV_STATE_DEFAULT);
	lv_obj_set_align(s_settings_lang_reason_lbl, LV_ALIGN_TOP_MID);
	lv_obj_set_y(s_settings_lang_reason_lbl, 422);
	lv_obj_add_flag(s_settings_lang_reason_lbl, LV_OBJ_FLAG_HIDDEN);
}

int settings_view_init(void)
{
	lv_port_sem_take();

	int count = nav_get_tile_count();
	for (int i = 0; i < count; i++)
	{
		lv_obj_t *tile = nav_get_tile(i);
		if(!tile)
		{
			lv_port_sem_give();
			ESP_LOGE(TAG, "Settings gear tile %d is not init", i);
			return -1;
		}
		settings_create_gear_button(tile);
	}

	settings_create_modal();
	settings_refresh_texts();
	lv_port_sem_give();

	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_WIFI_ST, settings_view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_SHOWROOM_STATE, settings_view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_LANG_CHANGED, settings_view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	return 0;
}
