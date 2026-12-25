#include "wifi_model.h"
#include "wifi_connection_state.h"
#include "wifi_scan_worker.h"
#include "view_event.h"
#include "esp_log.h"

#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_wifi.h"
#include "esp_netif.h"

#include "lwip/err.h"
#include "lwip/sys.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "esp_event.h"
#include "ping/ping_sock.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT	   BIT1

struct indicator_wifi
{
	struct view_data_wifi_st st;
	wifi_connection_state_t control;
	int wifi_reconnect_cnt;
};

static struct indicator_wifi _g_wifi_model;
static SemaphoreHandle_t _g_wifi_mutex;
static SemaphoreHandle_t _g_data_mutex;
static SemaphoreHandle_t _g_net_check_sem;

static bool _g_ping_done = true;

static EventGroupHandle_t _wifi_event_group;

static const char* TAG = "wifi-model";

static void _wifi_control_lock(void) {
	xSemaphoreTake(_g_wifi_mutex, portMAX_DELAY);
}

static void _wifi_control_unlock(void) {
	xSemaphoreGive(_g_wifi_mutex);
}

static bool _wifi_was_active(const struct view_data_wifi_st* st) {
	return st->is_connected || st->is_connecting || st->has_ip;
}

static void _wifi_post_connect_result(bool success) {
	struct view_data_wifi_connet_ret_msg msg;
	msg.ret = success ? 0 : 1;
	strlcpy(
		msg.msg,
		success ? "Connection successful" : "Connection failure",
		sizeof(msg.msg));
	view_event_delivery_t delivery =
		view_event_post_command(VIEW_EVENT_WIFI_CONNECT_RET, &msg, sizeof(msg));
	if(delivery != VIEW_EVENT_DELIVERY_ENQUEUED)
	{
		ESP_LOGE(TAG, "wifi connect result rejected: delivery=%d", (int)delivery);
	}
}

static void _wifi_st_set(struct view_data_wifi_st* p_st) {
	xSemaphoreTake(_g_data_mutex, portMAX_DELAY);
	memcpy(&_g_wifi_model.st, p_st, sizeof(struct view_data_wifi_st));
	xSemaphoreGive(_g_data_mutex);
}

static void _wifi_st_get(struct view_data_wifi_st* p_st) {
	xSemaphoreTake(_g_data_mutex, portMAX_DELAY);
	memcpy(p_st, &_g_wifi_model.st, sizeof(struct view_data_wifi_st));
	xSemaphoreGive(_g_data_mutex);
}

static bool _wifi_st_try_get(struct view_data_wifi_st* p_st) {
	if(xSemaphoreTake(_g_data_mutex, 0) != pdTRUE)
	{
		return false;
	}
	memcpy(p_st, &_g_wifi_model.st, sizeof(struct view_data_wifi_st));
	xSemaphoreGive(_g_data_mutex);
	return true;
}

static void _wifi_scan_report_failure(
	uint32_t scan_generation, const char* reason) {
	const struct view_data_wifi_scan_failure failure = {
		.scan_generation = scan_generation,
	};
	view_event_delivery_t delivery =
		view_event_post_command(
			VIEW_EVENT_WIFI_LIST_FAILED, &failure, sizeof(failure));
	if(delivery != VIEW_EVENT_DELIVERY_ENQUEUED)
	{
		ESP_LOGE(
			TAG,
			"%s; failure notification rejected: delivery=%d",
			reason,
			(int)delivery);
	}
}

static void _wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
	_wifi_control_lock();
	switch(event_id)
	{
		case WIFI_EVENT_STA_START:
		{
			ESP_LOGI(TAG, "wifi event: WIFI_EVENT_STA_START");
			/* Wall-powered tabletop panel: disable Wi-Fi modem sleep so
			 * incoming MQTT state/photo bursts do not stall on DTIM wakeups. */
			esp_err_t ps_err = esp_wifi_set_ps(WIFI_PS_NONE);
			if(ps_err != ESP_OK)
			{
				ESP_LOGW(TAG, "wifi set ps NONE failed: %s", esp_err_to_name(ps_err));
			}
			struct view_data_wifi_st st;
			wifi_model_state_start(&st);
			_wifi_st_set(&st);
			view_event_publish_state(
				VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

			if(wifi_connection_state_station_started(&_g_wifi_model.control))
			{
				esp_err_t err = esp_wifi_connect();
				if(err != ESP_OK)
				{
					ESP_LOGE(TAG, "wifi connect failed: %s", esp_err_to_name(err));
				}
			}
			break;
		}
		case WIFI_EVENT_STA_CONNECTED:
		{
			ESP_LOGI(TAG, "wifi event: WIFI_EVENT_STA_CONNECTED");
			wifi_event_sta_connected_t* event = (wifi_event_sta_connected_t*)event_data;
			struct view_data_wifi_st st;

			_wifi_st_get(&st);
			memset(st.ssid, 0, sizeof(st.ssid));
			size_t ssid_len = event->ssid_len < sizeof(st.ssid) - 1
				? event->ssid_len : sizeof(st.ssid) - 1;
			memcpy(st.ssid, event->ssid, ssid_len);
			st.ssid[ssid_len] = '\0';
			wifi_ap_record_t ap;
			if(esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
			{
				st.rssi = ap.rssi;
				ESP_LOGI(TAG, "joined AP " MACSTR " channel %d rssi %d",
						 MAC2STR(ap.bssid), ap.primary, ap.rssi);
			}
			st.is_connected = true;
			st.is_connecting = false;
			st.has_ip = false;
			st.is_network = false;
			st.ip[0] = '\0';
			_wifi_st_set(&st);
			wifi_connection_state_station_connected(&_g_wifi_model.control);

			view_event_publish_state(
				VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

			_wifi_post_connect_result(true);
			break;
		}
		case WIFI_EVENT_STA_DISCONNECTED:
		{
			ESP_LOGI(TAG, "wifi event: WIFI_EVENT_STA_DISCONNECTED");
			wifi_connection_disconnect_action_t action =
				wifi_connection_state_disconnected(&_g_wifi_model.control);
			if(action == WIFI_CONNECTION_DISCONNECT_IGNORE)
			{
				break;
			}

			bool retrying = action == WIFI_CONNECTION_DISCONNECT_RETRY;
			struct view_data_wifi_st st;
			_wifi_st_get(&st);
			wifi_model_state_disconnected(&st, retrying);
			_wifi_st_set(&st);
			view_event_publish_state(
				VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

			if(retrying)
			{
				esp_err_t err = esp_wifi_connect();
				if(err != ESP_OK)
				{
					ESP_LOGE(TAG, "wifi retry failed: %s", esp_err_to_name(err));
				}
				else
				{
					ESP_LOGI(TAG, "retry to connect to the AP");
				}
			}
			else
			{
				_wifi_post_connect_result(false);
			}
			break;
		}
		default:
			break;
	}
	_wifi_control_unlock();
}

static void _ip_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
	if(event_id == IP_EVENT_STA_GOT_IP)
	{
		ip_event_got_ip_t* event = (ip_event_got_ip_t*)event_data;
		ESP_LOGI(TAG, "got ip:" IPSTR, IP2STR(&event->ip_info.ip));

		_wifi_control_lock();
		struct view_data_wifi_st st;
		_wifi_st_get(&st);
		bool accepted = wifi_connection_state_accept_got_ip(
			&_g_wifi_model.control, st.is_connected);
		if(accepted)
		{
			_g_wifi_model.wifi_reconnect_cnt = 0;
			wifi_model_state_got_ip(&st);
			snprintf(st.ip, sizeof(st.ip), IPSTR, IP2STR(&event->ip_info.ip));
			_wifi_st_set(&st);
			view_event_publish_state(
				VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));
		}
		_wifi_control_unlock();

		if(accepted)
		{
			xSemaphoreGive(_g_net_check_sem);
		}
		else
		{
			ESP_LOGW(TAG, "ignoring IP event without an associated connection");
		}
	}
	else if(event_id == IP_EVENT_STA_LOST_IP)
	{
		ESP_LOGI(TAG, "lost ip");
		_wifi_control_lock();
		struct view_data_wifi_st st;
		_wifi_st_get(&st);
		if(st.has_ip)
		{
			wifi_model_state_lost_ip(&st);
			_wifi_st_set(&st);
			view_event_publish_state(
				VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));
		}
		_wifi_control_unlock();
	}
}

/* Several access points share one SSID on site. The default fast scan joins the
 * first one heard, however weak; scan every channel and take the strongest. */
static bool _wifi_prefer_strongest_ap(wifi_config_t* config)
{
	if(config->sta.scan_method == WIFI_ALL_CHANNEL_SCAN &&
	   config->sta.sort_method == WIFI_CONNECT_AP_BY_SIGNAL)
	{
		return false;
	}
	config->sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
	config->sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
	return true;
}

static int _wifi_connect(const char* p_ssid, const char* p_password, int retry_num) {
	wifi_config_t wifi_config = {0};
	strlcpy((char*)wifi_config.sta.ssid, p_ssid, sizeof(wifi_config.sta.ssid));
	ESP_LOGI(TAG, "ssid: %s", p_ssid);
	if(p_password)
	{
		strlcpy((char*)wifi_config.sta.password, p_password, sizeof(wifi_config.sta.password));
		wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
	}
	else
	{
		wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
	}
	wifi_config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
	(void)_wifi_prefer_strongest_ap(&wifi_config);

	_wifi_control_lock();
	struct view_data_wifi_st st;
	_wifi_st_get(&st);
	bool was_active = _wifi_was_active(&st);
	wifi_connection_state_begin_reconfigure(
		&_g_wifi_model.control, was_active, retry_num);
	_g_wifi_model.wifi_reconnect_cnt = 0;

	esp_err_t err = ESP_OK;
	if(was_active)
	{
		err = esp_wifi_disconnect();
		if(err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT &&
		   err != ESP_ERR_WIFI_NOT_STARTED)
		{
			ESP_LOGW(TAG, "wifi disconnect failed: %s", esp_err_to_name(err));
		}
	}

	err = esp_wifi_stop();
	if(err == ESP_OK)
	{
		err = esp_wifi_set_mode(WIFI_MODE_STA);
	}
	if(err == ESP_OK)
	{
		err = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
	}
	if(err != ESP_OK)
	{
		ESP_LOGE(TAG, "wifi reconfigure failed: %s", esp_err_to_name(err));
		wifi_connection_state_clear_config(&_g_wifi_model.control, false);
		wifi_model_state_reset(&st);
		_wifi_st_set(&st);
		view_event_publish_state(
			VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));
		_wifi_post_connect_result(false);
		_wifi_control_unlock();
		return -1;
	}

	wifi_model_state_reset(&st);
	_wifi_st_set(&st);
	view_event_publish_state(
		VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

	err = esp_wifi_start();
	if(err != ESP_OK)
	{
		ESP_LOGE(TAG, "wifi start failed: %s", esp_err_to_name(err));
		wifi_connection_state_clear_config(&_g_wifi_model.control, false);
		_wifi_post_connect_result(false);
		_wifi_control_unlock();
		return -1;
	}

	ESP_LOGI(TAG, "connect...");
	_wifi_control_unlock();
	return 0;
}

static void _wifi_cfg_restore(void) {
	_wifi_control_lock();
	struct view_data_wifi_st st;
	_wifi_st_get(&st);
	bool was_active = _wifi_was_active(&st);
	wifi_connection_state_clear_config(&_g_wifi_model.control, was_active);
	_g_wifi_model.wifi_reconnect_cnt = 0;

	wifi_model_state_reset(&st);
	_wifi_st_set(&st);

	view_event_publish_state(
		VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

	esp_err_t err = esp_wifi_disconnect();
	if(err != ESP_OK && err != ESP_ERR_WIFI_NOT_CONNECT &&
	   err != ESP_ERR_WIFI_NOT_STARTED)
	{
		ESP_LOGW(TAG, "wifi disconnect failed: %s", esp_err_to_name(err));
	}
	err = esp_wifi_restore();
	if(err != ESP_OK)
	{
		ESP_LOGE(TAG, "wifi restore failed: %s", esp_err_to_name(err));
	}
	_wifi_control_unlock();
}

static void _wifi_shutdown(void) {
	_wifi_control_lock();
	struct view_data_wifi_st st;
	_wifi_st_get(&st);
	bool was_active = _wifi_was_active(&st);
	wifi_connection_state_clear_config(&_g_wifi_model.control, was_active);
	_g_wifi_model.wifi_reconnect_cnt = 0;

	wifi_model_state_reset(&st);
	_wifi_st_set(&st);

	view_event_publish_state(
		VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

	esp_err_t err = esp_wifi_stop();
	if(err != ESP_OK)
	{
		ESP_LOGW(TAG, "wifi stop failed: %s", esp_err_to_name(err));
	}
	_wifi_control_unlock();
}

static void _ping_end(esp_ping_handle_t hdl, void* args) {
	ip_addr_t target_addr;
	uint32_t transmitted = 0;
	uint32_t received = 0;
	uint32_t total_time_ms = 0;
	uint32_t loss = 0;
	esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &transmitted, sizeof(transmitted));
	esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &received, sizeof(received));
	esp_ping_get_profile(hdl, ESP_PING_PROF_IPADDR, &target_addr, sizeof(target_addr));
	esp_ping_get_profile(hdl, ESP_PING_PROF_DURATION, &total_time_ms, sizeof(total_time_ms));

	if(transmitted > 0)
	{
		loss = (uint32_t)((1 - ((float)received) / transmitted) * 100);
	}
	else
	{
		loss = 100;
	}

	if(IP_IS_V4(&target_addr))
	{
		printf("\n--- %s ping statistics ---\n", inet_ntoa(*ip_2_ip4(&target_addr)));
	}
	else
	{
		printf("\n--- %s ping statistics ---\n", inet6_ntoa(*ip_2_ip6(&target_addr)));
	}
	printf("%d packets transmitted, %d received, %d%% packet loss, time %dms\n", transmitted, received, loss,
		   total_time_ms);

	esp_ping_delete_session(hdl);

	struct view_data_wifi_st st;
	_wifi_st_get(&st);
	st.is_network = st.has_ip && received > 0;
	if(!st.has_ip)
	{
		st.ip[0] = '\0';
	}
	_wifi_st_set(&st);
	view_event_publish_state(
		VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));
	_g_ping_done = true;
}

static void _ping_start(void) {
	esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();

	ip_addr_t target_addr;
	ipaddr_aton("1.1.1.1", &target_addr);

	config.target_addr = target_addr;

	esp_ping_callbacks_t cbs = {
		.cb_args = NULL, .on_ping_success = NULL, .on_ping_timeout = NULL, .on_ping_end = _ping_end};
	esp_ping_handle_t ping;
	esp_err_t err = esp_ping_new_session(&config, &cbs, &ping);
	if(err != ESP_OK)
	{
		ESP_LOGE(TAG, "ping session create failed: %s", esp_err_to_name(err));
		return;
	}
	_g_ping_done = false;
	err = esp_ping_start(ping);
	if(err != ESP_OK)
	{
		ESP_LOGE(TAG, "ping start failed: %s", esp_err_to_name(err));
		esp_ping_delete_session(ping);
		_g_ping_done = true;
	}
}

static void _indicator_wifi_task(void* p_arg) {
	int cnt = 0;
	struct view_data_wifi_st st;

	while(1)
	{
		xSemaphoreTake(_g_net_check_sem, pdMS_TO_TICKS(5000));
		_wifi_control_lock();
		_wifi_st_get(&st);

		bool start_ping = false;
		if(st.has_ip)
		{
			if(_g_ping_done)
			{
				if(st.is_network)
				{
					cnt++;
					if(cnt > 60)
					{
						cnt = 0;
						ESP_LOGI(TAG, "Network normal last time, retry check network...");
						start_ping = true;
					}
				}
				else
				{
					ESP_LOGI(TAG, "Last network exception, check network...");
					start_ping = true;
				}
			}
		}
		else if(wifi_connection_state_auto_retry_allowed(
					&_g_wifi_model.control) &&
				!st.is_connecting)
		{
			if(_g_wifi_model.wifi_reconnect_cnt > 5)
			{
				ESP_LOGI(TAG, " Wifi reconnect...");
				_g_wifi_model.wifi_reconnect_cnt = 0;
				wifi_connection_state_begin_reconfigure(
					&_g_wifi_model.control, false, 3);

				esp_err_t err = esp_wifi_stop();
				if(err == ESP_OK)
				{
					err = esp_wifi_set_mode(WIFI_MODE_STA);
				}
				if(err == ESP_OK)
				{
					err = esp_wifi_start();
				}
				if(err != ESP_OK)
				{
					ESP_LOGE(
						TAG,
						"wifi reconnect restart failed: %s",
						esp_err_to_name(err));
					wifi_connection_state_cancel_reconfigure(
						&_g_wifi_model.control);
				}
			}
			_g_wifi_model.wifi_reconnect_cnt++;
		}
		_wifi_control_unlock();

		if(start_ping)
		{
			_ping_start();
		}
	}
}

static void _view_event_handler(
	void* handler_args, enum view_event_id id, const void* event_data) {
	switch(id)
	{
		case VIEW_EVENT_WIFI_LIST_REQ:
		{
			ESP_LOGI(TAG, "event: VIEW_EVENT_WIFI_LIST_REQ");
			const struct view_data_wifi_scan_request* request =
				(const struct view_data_wifi_scan_request*)event_data;
			struct view_data_wifi_st st;
			if(!_wifi_st_try_get(&st))
			{
				_wifi_scan_report_failure(
					request->scan_generation, "wifi state snapshot busy");
				break;
			}
			if(!wifi_scan_worker_request(request->scan_generation, &st))
			{
				ESP_LOGE(TAG, "wifi scan request rejected by worker");
				_wifi_scan_report_failure(
					request->scan_generation, "wifi scan worker busy");
			}
			break;
		}
		case VIEW_EVENT_WIFI_CONNECT:
		{
			ESP_LOGI(TAG, "event: VIEW_EVENT_WIFI_CONNECT");
			struct view_data_wifi_config* p_cfg = (struct view_data_wifi_config*)event_data;

			if(p_cfg->have_password)
			{
				_wifi_connect(p_cfg->ssid, p_cfg->password, 3);
			}
			else
			{
				_wifi_connect(p_cfg->ssid, NULL, 3);
			}
			break;
		}
		case VIEW_EVENT_WIFI_CFG_DELETE:
		{
			ESP_LOGI(TAG, "event: VIEW_EVENT_WIFI_CFG_DELETE");
			_wifi_cfg_restore();
			break;
		}
		case VIEW_EVENT_SHUTDOWN:
		{
			ESP_LOGI(TAG, "event: VIEW_EVENT_SHUTDOWN");
			_wifi_shutdown();
			break;
		}
		default:
			break;
	}
}

void indicator_wifi_factory_reset(void) {
	if(_g_wifi_mutex == NULL)
	{
		return;
	}

	_wifi_control_lock();
	struct view_data_wifi_st st;
	_wifi_st_get(&st);
	bool was_active = _wifi_was_active(&st);
	wifi_connection_state_clear_config(&_g_wifi_model.control, was_active);
	_g_wifi_model.wifi_reconnect_cnt = 0;

	wifi_model_state_reset(&st);
	_wifi_st_set(&st);
	view_event_publish_state(
		VIEW_EVENT_WIFI_ST, &st, sizeof(struct view_data_wifi_st));

	esp_err_t err = esp_wifi_restore();
	if(err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
	{
		ESP_LOGW(TAG, "wifi factory restore failed: %s", esp_err_to_name(err));
	}
	err = esp_wifi_stop();
	if(err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
	{
		ESP_LOGW(TAG, "wifi factory stop failed: %s", esp_err_to_name(err));
	}
	_wifi_control_unlock();
}

int indicator_wifi_model_init(void) {
	_g_wifi_mutex = xSemaphoreCreateMutex();
	_g_data_mutex = xSemaphoreCreateMutex();
	_g_net_check_sem = xSemaphoreCreateBinary();

	memset(&_g_wifi_model, 0, sizeof(_g_wifi_model));
	wifi_connection_state_init(&_g_wifi_model.control);

	xTaskCreate(&_indicator_wifi_task, "_indicator_wifi_task", 1024 * 5, NULL, 10, NULL);

	ESP_ERROR_CHECK(esp_netif_init());
	ESP_ERROR_CHECK(esp_event_loop_create_default());

	esp_netif_create_default_wifi_sta();

	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	ESP_ERROR_CHECK(esp_wifi_init(&cfg));
	ESP_ERROR_CHECK(wifi_scan_worker_init() ? ESP_OK : ESP_FAIL);

	esp_event_handler_instance_t instance_any_id;
	esp_event_handler_instance_t instance_got_ip;
	esp_event_handler_instance_t instance_lost_ip;

	ESP_ERROR_CHECK(
		esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &_wifi_event_handler, 0, &instance_any_id));

	ESP_ERROR_CHECK(
		esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &_ip_event_handler, 0, &instance_got_ip));

	ESP_ERROR_CHECK(
		esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, &_ip_event_handler, 0, &instance_lost_ip));

	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_WIFI_LIST_REQ, _view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_WIFI_CONNECT, _view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_WIFI_CFG_DELETE, _view_event_handler, NULL) ? ESP_OK : ESP_FAIL);
	ESP_ERROR_CHECK(view_event_subscribe(
		VIEW_EVENT_SHUTDOWN, _view_event_handler, NULL) ? ESP_OK : ESP_FAIL);

	wifi_config_t wifi_cfg;
	esp_wifi_get_config(WIFI_IF_STA, &wifi_cfg);

	if(strlen((const char*)wifi_cfg.sta.ssid))
	{
		wifi_connection_state_begin_reconfigure(
			&_g_wifi_model.control, false, 3);
		ESP_LOGI(TAG, "last config ssid: %s", wifi_cfg.sta.ssid);
		ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
		/* Networks saved by older firmware still carry the fast-scan setting. */
		if(_wifi_prefer_strongest_ap(&wifi_cfg))
		{
			esp_err_t cfg_err = esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg);
			if(cfg_err != ESP_OK)
			{
				ESP_LOGW(TAG, "wifi AP selection not updated: %s", esp_err_to_name(cfg_err));
			}
		}
		ESP_ERROR_CHECK(esp_wifi_start());
	}
	else
	{
		ESP_LOGI(TAG, "Not config wifi, Entry wifi config screen");
		uint8_t screen = SCREEN_WIFI_CONFIG;
		ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
		ESP_ERROR_CHECK(esp_wifi_start());
		view_event_delivery_t delivery = view_event_post_command(
			VIEW_EVENT_SCREEN_START, &screen, sizeof(screen));
		if(delivery != VIEW_EVENT_DELIVERY_ENQUEUED)
		{
			ESP_LOGE(TAG, "wifi setup screen command rejected: delivery=%d", (int)delivery);
		}
	}

	return 0;
}
