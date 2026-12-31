#!/usr/bin/env python3
"""Host tests for main/i18n: table integrity, hardcoded strings, fallback, persistence, and blocking."""

from __future__ import annotations

import re
import unittest
from pathlib import Path

from host_test_helper import compile_and_run_c_test


ROOT = Path(__file__).resolve().parent.parent
I18N_DIR = ROOT / "main" / "i18n"
SHOWROOM_DIR = ROOT / "main" / "showroom"
PAGES_DIR = ROOT / "main" / "pages"
DEF_FILE = I18N_DIR / "i18n_strings.def"

ENTRY_RE = re.compile(
    r'^\s*X\(\s*([A-Z0-9_]+)\s*,\s*"((?:[^"\\]|\\.)*)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)\s*$'
)
FMT_SPEC_RE = re.compile(r"%(%|[-+ #0]*\d*(?:\.\d+)?(?:hh|h|ll|l|z|t)?[diuoxXfFeEgGaAcsp])")
CJK_RE = re.compile(r"[\u3000-\u9fff\uff00-\uffef]")

UI_CALL_RE = re.compile(
    r"\b(?:lv_label_set_text(?:_static|_fmt)?|lv_msgbox_add_title|lv_msgbox_add_text|"
    r"lv_msgbox_add_footer_button|page_create_shell|page_create_label|"
    r"create_action_btn|create_maint_btn)\s*\("
)
STR_LIT_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')


def strip_c_comments(text: str) -> str:
    return re.sub(r"/\*.*?\*/|//[^\n]*", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)


def extract_printf_specs(text: str) -> list[str]:
    return [m.group(1) for m in FMT_SPEC_RE.finditer(text) if m.group(1) != "%"]


def parse_def_entries(path: Path) -> list[tuple[str, str, str]]:
    entries: list[tuple[str, str, str]] = []
    text = strip_c_comments(path.read_text(encoding="utf-8"))
    for line in text.splitlines():
        if not line.strip():
            continue
        m = ENTRY_RE.match(line)
        if not m:
            raise AssertionError(f"Malformed line in {path}: {line!r}")
        entries.append((m.group(1), m.group(2), m.group(3)))
    return entries


def is_allowed_ui_literal(lit: str) -> bool:
    """Allow empty/punctuation/format/technical literals outside i18n table."""
    if not lit:
        return True
    if CJK_RE.search(lit):
        return False
    # Pure format tokens, separators, numeric placeholders, protocol tokens
    cleaned = FMT_SPEC_RE.sub("", lit)
    cleaned = cleaned.replace("\\n", "").strip()
    if cleaned in {"", "-", "+", "--", "·", ":", "/", "°C", "%", "V", "mqtt://", ":1883", "192.168.1.10", "1", "0 °C", "0123456789."}:
        return True
    return False


def find_hardcoded_ui_strings(files: list[Path]) -> list[tuple[str, int, str]]:
    offenders: list[tuple[str, int, str]] = []
    for path in files:
        rel = path.relative_to(ROOT).as_posix()
        raw = path.read_text(encoding="utf-8")
        no_comments = strip_c_comments(raw)
        lines = no_comments.splitlines()
        for idx, line in enumerate(lines, start=1):
            # Reject any CJK literal outside i18n (allow sscanf pattern in i18n.c only)
            for m in STR_LIT_RE.finditer(line):
                lit = m.group(1)
                if CJK_RE.search(lit):
                    offenders.append((rel, idx, lit))
            # Check UI text calls for raw word literals
            if UI_CALL_RE.search(line):
                stmt = line
                # Include continuation line if call wraps across lines
                j = idx
                while ";" not in stmt and j < len(lines) and j < idx + 3:
                    stmt += " " + lines[j]
                    j += 1
                for m in STR_LIT_RE.finditer(stmt):
                    lit = m.group(1)
                    if not is_allowed_ui_literal(lit):
                        # Ignore format strings passed as lv_label_set_text_fmt "%s%s%s"
                        if re.fullmatch(r"(?:%[sdif]|[\s·:\-\(\)/%])+", lit):
                            continue
                        offenders.append((rel, idx, lit))
    return offenders


CORE_HARNESS_C = r"""
#include "i18n.h"
#include "page_showroom_text.h"
#include "showroom_protocol.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_defaults_and_self_names(void)
{
    assert(i18n_get_lang() == APP_LANG_ZH);
    assert(strcmp(i18n_lang_name(APP_LANG_ZH), "中文") == 0);
    assert(strcmp(i18n_lang_name(APP_LANG_EN), "English") == 0);

    assert(i18n_set_lang(APP_LANG_EN));
    assert(i18n_get_lang() == APP_LANG_EN);
    assert(strcmp(i18n_lang_name(APP_LANG_ZH), "中文") == 0);
    assert(strcmp(i18n_lang_name(APP_LANG_EN), "English") == 0);

    assert(!i18n_set_lang((enum app_lang)99));
    assert(i18n_get_lang() == APP_LANG_EN);
    assert(i18n_set_lang(APP_LANG_ZH));
}

static void test_decode_and_parse(void)
{
    uint8_t b_zh = APP_LANG_ZH;
    uint8_t b_en = APP_LANG_EN;
    uint8_t b_bad = 0x7F;
    uint8_t b_two[2] = { APP_LANG_EN, 0 };

    assert(i18n_decode_stored(NULL, 0, false) == APP_LANG_ZH);
    assert(i18n_decode_stored(&b_en, 1, false) == APP_LANG_ZH);
    assert(i18n_decode_stored(NULL, 1, true) == APP_LANG_ZH);
    assert(i18n_decode_stored(&b_en, 0, true) == APP_LANG_ZH);
    assert(i18n_decode_stored(b_two, 2, true) == APP_LANG_ZH);
    assert(i18n_decode_stored(&b_bad, 1, true) == APP_LANG_ZH);
    assert(i18n_decode_stored(&b_zh, 1, true) == APP_LANG_ZH);
    assert(i18n_decode_stored(&b_en, 1, true) == APP_LANG_EN);

    enum app_lang out = APP_LANG_ZH;
    assert(i18n_parse_code("en", &out) && out == APP_LANG_EN);
    assert(i18n_parse_code("EN-US", &out) && out == APP_LANG_EN);
    assert(i18n_parse_code("zh", &out) && out == APP_LANG_ZH);
    assert(i18n_parse_code("zh-CN", &out) && out == APP_LANG_ZH);
    assert(!i18n_parse_code("fr", &out));
    assert(!i18n_parse_code("", &out));
    assert(!i18n_parse_code(NULL, &out));
}

static void test_table_non_empty(void)
{
    size_t n = i18n_string_count();
    assert(n > 50);
    for (size_t i = 0; i < n; i++) {
        const char *zh = i18n_entry_zh(i);
        const char *en = i18n_entry_en(i);
        assert(zh != NULL && zh[0] != '\0');
        assert(en != NULL && en[0] != '\0');
    }
}

static void test_runner_key_translation_and_fallback(void)
{
    /* Mode-dependent stage key: "prepare" differs between light and motion */
    assert(strcmp(i18n_stage_label_for(APP_LANG_EN, "light", "prepare", "准备"), "Prepare") == 0);
    assert(strcmp(i18n_stage_label_for(APP_LANG_EN, "motion", "prepare", "准备"), "Get Ready") == 0);
    assert(strcmp(i18n_stage_label_for(APP_LANG_ZH, "light", "prepare", "准备中"), "准备中") == 0);
    assert(strcmp(i18n_stage_label_for(APP_LANG_EN, "motion", "stand", "站立"), "Stand Up") == 0);
    assert(strcmp(i18n_stage_label_for(APP_LANG_EN, "motion", "sit", "坐下"), "Sit Down") == 0);

    /* Steps and step hints (`say`) */
    assert(strcmp(i18n_step_label_for(APP_LANG_EN, "light", "qa_lamp_on", "识别：白灯亮"), "Check: lamp on") == 0);
    assert(strcmp(i18n_step_say_for(APP_LANG_EN, "motion", "visitor_stand", "鸭子站起来后先不动"),
                  "Hold still once standing") == 0);
    assert(strcmp(i18n_step_say_for(APP_LANG_ZH, "motion", "visitor_stand", "自定义提示"),
                  "自定义提示") == 0);
    assert(strcmp(i18n_step_say_for(APP_LANG_EN, "motion", "visitor_stand", ""), "") == 0);

    /* Unknown keys MUST fall back to runner original text, never blank */
    assert(strcmp(i18n_mode_label_for(APP_LANG_EN, "future_mode", "未来检测"), "未来检测") == 0);
    assert(strcmp(i18n_stage_label_for(APP_LANG_EN, "light", "unknown_stage", "新阶段"), "新阶段") == 0);
    assert(strcmp(i18n_step_label_for(APP_LANG_EN, "motion", "unknown_step", "新步骤"), "新步骤") == 0);
    assert(strcmp(i18n_step_say_for(APP_LANG_EN, "motion", "unknown_step", "新提示"), "新提示") == 0);

    /* Reasons and device problems in English */
    assert(i18n_set_lang(APP_LANG_EN));
    char buf[128];
    struct showroom_failed_item item = { .result = "FAIL", .reason = "NOT_LIT" };
    showroom_format_reason(&item, buf, sizeof(buf));
    assert(strcmp(buf, "White lamp did not turn on/off") == 0);

    strcpy(item.result, "NA");
    strcpy(item.reason, "CUSTOM_UNKNOWN");
    showroom_format_reason(&item, buf, sizeof(buf));
    assert(strcmp(buf, "Incomplete (CUSTOM_UNKNOWN)") == 0);

    showroom_format_device_problem("cam_a(status http=0), duck(no reply)", buf, sizeof(buf));
    assert(strcmp(buf, "Duck #27, Cam A issue") == 0);
    showroom_format_device_problem("cam_a(lamp_roi not set)", buf, sizeof(buf));
    assert(strcmp(buf, "Position of #27 not set") == 0);
    showroom_format_device_problem("custom runner message", buf, sizeof(buf));
    assert(strcmp(buf, "custom runner message") == 0);

    i18n_format_locked_error_for(APP_LANG_EN, "LOCKED", "连续 3 轮设备异常，请联系技术人员", 3, buf, sizeof(buf));
    assert(strcmp(buf, "3 device errors in a row. Contact staff.") == 0);
    i18n_format_locked_error_for(APP_LANG_EN, "OTHER", "未知错误原文", 0, buf, sizeof(buf));
    assert(strcmp(buf, "未知错误原文") == 0);
    i18n_format_idle_error_for(APP_LANG_EN, "PREFLIGHT_FAILED", "自检失败", buf, sizeof(buf));
    assert(strcmp(buf, "Self-check failed") == 0);
    i18n_format_idle_error_for(APP_LANG_EN, "UNKNOWN", "原样显示", buf, sizeof(buf));
    assert(strcmp(buf, "原样显示") == 0);

    /* Notice translation */
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    snap.notice_kind = SHOWROOM_NOTICE_BUSY;
    strcpy(snap.notice_msg, "控制器忙碌，请稍后重试");
    showroom_format_notice(&snap, buf, sizeof(buf));
    assert(strcmp(buf, "Runner busy; try again") == 0);
    assert(i18n_set_lang(APP_LANG_ZH));
    showroom_format_notice(&snap, buf, sizeof(buf));
    assert(strcmp(buf, "控制器忙碌，请稍后重试") == 0);
}

int main(void)
{
    test_defaults_and_self_names();
    test_decode_and_parse();
    test_table_non_empty();
    test_runner_key_translation_and_fallback();
    printf("i18n core host tests: ALL PASSED\n");
    return 0;
}
"""

MODEL_HARNESS_C = r"""
#include "esp_err.h"
#include "i18n.h"
#include "i18n_model.h"
#include "showroom_store.h"
#include "storage_nvs.h"
#include "view_data_types.h"
#include "view_event.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Fake NVS */
static bool s_nvs_has = false;
static uint8_t s_nvs_buf[16];
static size_t s_nvs_len = 0;

int indicator_nvs_init(void) { return 0; }
esp_err_t indicator_nvs_read(char *p_key, void *p_data, size_t *p_len)
{
    assert(strcmp(p_key, "lang") == 0);
    if (!s_nvs_has) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    size_t copy = s_nvs_len < *p_len ? s_nvs_len : *p_len;
    if (copy > 0) memcpy(p_data, s_nvs_buf, copy);
    *p_len = s_nvs_len;
    return ESP_OK;
}
esp_err_t indicator_nvs_write(char *p_key, void *p_data, size_t len)
{
    assert(strcmp(p_key, "lang") == 0);
    assert(len <= sizeof(s_nvs_buf));
    memcpy(s_nvs_buf, p_data, len);
    s_nvs_len = len;
    s_nvs_has = true;
    return ESP_OK;
}

/* Fake view_event */
static view_event_handler_t s_lang_set_cb = NULL;
static uint8_t s_last_published = 255;
static int s_publish_count = 0;
static int s_drop_next = 0;

bool view_event_subscribe(enum view_event_id id, view_event_handler_t h, void *ctx)
{
    (void)ctx;
    if (id == VIEW_EVENT_LANG_SET) s_lang_set_cb = h;
    return true;
}
view_event_delivery_t view_event_publish_state(
    enum view_event_id id, const void *payload, size_t payload_size)
{
    (void)payload_size;
    if (s_drop_next > 0) {
        s_drop_next--;
        return VIEW_EVENT_DELIVERY_DROPPED;
    }
    if (id == VIEW_EVENT_LANG_CHANGED && payload != NULL) {
        s_last_published = *(const uint8_t *)payload;
        s_publish_count++;
    }
    return VIEW_EVENT_DELIVERY_ENQUEUED;
}

static void set_runner_state(enum showroom_state_kind st)
{
    struct showroom_snapshot snap;
    showroom_snapshot_init(&snap);
    snap.has_state = true;
    snap.state = st;
    showroom_store_set_snapshot(&snap);
}

static void send_lang_set(uint8_t val)
{
    assert(s_lang_set_cb != NULL);
    s_lang_set_cb(NULL, VIEW_EVENT_LANG_SET, &val);
}

int main(void)
{
    showroom_store_init();
    set_runner_state(SHOWROOM_STATE_READY);

    /* 1. Empty NVS defaults to Chinese */
    s_nvs_has = false;
    i18n_model_init();
    assert(i18n_get_lang() == APP_LANG_ZH);
    assert(s_last_published == APP_LANG_ZH);

    /* 2. Switch to English persists to NVS and publishes event */
    int before = s_publish_count;
    send_lang_set(APP_LANG_EN);
    assert(i18n_get_lang() == APP_LANG_EN);
    assert(s_nvs_has && s_nvs_len == 1 && s_nvs_buf[0] == APP_LANG_EN);
    assert(s_publish_count == before + 1 && s_last_published == APP_LANG_EN);

    /* 3. Blocked during RUNNING and ABORTING */
    set_runner_state(SHOWROOM_STATE_RUNNING);
    assert(i18n_model_is_switch_blocked());
    before = s_publish_count;
    send_lang_set(APP_LANG_ZH);
    assert(i18n_get_lang() == APP_LANG_EN);
    assert(s_nvs_buf[0] == APP_LANG_EN);
    assert(s_publish_count == before);

    set_runner_state(SHOWROOM_STATE_ABORTING);
    assert(i18n_model_is_switch_blocked());
    send_lang_set(APP_LANG_ZH);
    assert(i18n_get_lang() == APP_LANG_EN);
    assert(s_publish_count == before);

    /* 4. Unblocked after returning to RESULT */
    set_runner_state(SHOWROOM_STATE_RESULT);
    assert(!i18n_model_is_switch_blocked());
    send_lang_set(APP_LANG_ZH);
    assert(i18n_get_lang() == APP_LANG_ZH);
    assert(s_nvs_buf[0] == APP_LANG_ZH);
    assert(s_publish_count == before + 1);

    /* 5. Invalid values rejected */
    before = s_publish_count;
    send_lang_set(99);
    assert(i18n_get_lang() == APP_LANG_ZH);
    assert(s_publish_count == before);

    /* A dropped event is retried, or the pages would keep the old language */
    s_drop_next = 3;
    send_lang_set(APP_LANG_EN);
    assert(s_drop_next == 0);
    assert(s_publish_count == before + 1 && s_last_published == APP_LANG_EN);

    /* Selecting the active language again republishes it */
    send_lang_set(APP_LANG_EN);
    assert(s_publish_count == before + 2 && s_last_published == APP_LANG_EN);

    /* 6. Stored invalid byte / wrong length fall back to ZH */
    s_nvs_has = true;
    s_nvs_buf[0] = 0xFF;
    s_nvs_len = 1;
    assert(i18n_decode_stored(s_nvs_buf, s_nvs_len, true) == APP_LANG_ZH);
    s_nvs_buf[0] = APP_LANG_EN;
    s_nvs_len = 4;
    assert(i18n_decode_stored(s_nvs_buf, s_nvs_len, true) == APP_LANG_ZH);

    printf("i18n model host tests: ALL PASSED\n");
    return 0;
}
"""

MODEL_STUBS = {
    "esp_err.h": """
        #pragma once
        typedef int esp_err_t;
        #define ESP_OK 0
        #define ESP_ERR_NVS_NOT_FOUND 0x1102
    """,
    "esp_log.h": """
        #pragma once
        #define ESP_LOGI(tag, ...) ((void)(tag))
        #define ESP_LOGW(tag, ...) ((void)(tag))
    """,
    "storage_nvs.h": """
        #pragma once
        #include <stddef.h>
        #include "esp_err.h"
        int indicator_nvs_init(void);
        esp_err_t indicator_nvs_read(char *p_key, void *p_data, size_t *p_len);
        esp_err_t indicator_nvs_write(char *p_key, void *p_data, size_t len);
    """,
    "esp_heap_caps.h": """
        #pragma once
        #include <stdlib.h>
        #define MALLOC_CAP_SPIRAM 1
        #define MALLOC_CAP_8BIT   2
        static inline void *heap_caps_malloc(size_t s, unsigned c) { (void)c; return malloc(s); }
        static inline void *heap_caps_calloc(size_t n, size_t s, unsigned c) { (void)c; return calloc(n, s); }
    """,
    "freertos/FreeRTOS.h": """
        #pragma once
        #define portMAX_DELAY 0xffffffffU
        #define pdMS_TO_TICKS(ms) (ms)
    """,
    "freertos/task.h": """
        #pragma once
        static inline void vTaskDelay(unsigned t) { (void)t; }
    """,
    "freertos/semphr.h": """
        #pragma once
        typedef int *SemaphoreHandle_t;
        static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { return NULL; }
        static inline void xSemaphoreTake(SemaphoreHandle_t m, unsigned t) { (void)m; (void)t; }
        static inline void xSemaphoreGive(SemaphoreHandle_t m) { (void)m; }
    """,
}


class I18nTests(unittest.TestCase):
    def test_string_table_completeness_and_printf_parity(self) -> None:
        entries = parse_def_entries(DEF_FILE)
        self.assertGreater(len(entries), 100)
        seen: set[str] = set()
        for entry_id, zh, en in entries:
            with self.subTest(id=entry_id):
                self.assertNotIn(entry_id, seen, f"Duplicate id: {entry_id}")
                seen.add(entry_id)
                self.assertTrue(zh.strip(), f"Empty zh string for {entry_id}")
                self.assertTrue(en.strip(), f"Empty en string for {entry_id}")
                zh_specs = extract_printf_specs(zh)
                en_specs = extract_printf_specs(en)
                self.assertEqual(
                    zh_specs, en_specs,
                    f"Printf spec mismatch for {entry_id}: zh={zh_specs} ({zh!r}) vs en={en_specs} ({en!r})",
                )

    def test_no_hardcoded_user_visible_strings_in_pages_and_modals(self) -> None:
        targets = [
            *sorted(PAGES_DIR.glob("*.c")),
            ROOT / "main" / "settings" / "settings_view.c",
            ROOT / "main" / "display" / "display_view.c",
            ROOT / "main" / "wifi" / "wifi_view.c",
            ROOT / "main" / "wifi" / "wifi_connect_screen.c",
            ROOT / "main" / "ha" / "ha_config.c",
        ]
        offenders = find_hardcoded_ui_strings(targets)
        self.assertEqual(
            [], offenders,
            "Hard-coded user-visible strings outside main/i18n/i18n_strings.def: "
            + ", ".join(f"{f}:{ln} {s!r}" for f, ln, s in offenders)
            + ". Fix: add an X(I18N_..., zh, en) entry to main/i18n/i18n_strings.def, "
            "look it up via i18n_get(), and regenerate CJK fonts if new Chinese glyphs were added.",
        )

    def test_core_c_unit_suite(self) -> None:
        proc = compile_and_run_c_test(
            CORE_HARNESS_C,
            sources=[
                I18N_DIR / "i18n.c",
                SHOWROOM_DIR / "showroom_protocol.c",
                PAGES_DIR / "page_showroom_text.c",
            ],
            include_dirs=[I18N_DIR, SHOWROOM_DIR, PAGES_DIR],
            ldflags=["-lm"],
            binary_name="test_i18n_core",
        )
        self.assertEqual(proc.returncode, 0)

    def test_model_persistence_and_blocking(self) -> None:
        proc = compile_and_run_c_test(
            MODEL_HARNESS_C,
            sources=[
                I18N_DIR / "i18n.c",
                I18N_DIR / "i18n_model.c",
                SHOWROOM_DIR / "showroom_protocol.c",
                SHOWROOM_DIR / "showroom_store.c",
            ],
            include_dirs=[I18N_DIR, SHOWROOM_DIR, ROOT / "main", ROOT / "main" / "view_event"],
            stub_headers=MODEL_STUBS,
            extra_cflags=["-DESP_PLATFORM"],
            ldflags=["-lm"],
            binary_name="test_i18n_model",
        )
        self.assertEqual(proc.returncode, 0)

    def test_all_i18n_chinese_text_covered_by_fonts(self) -> None:
        text = DEF_FILE.read_text(encoding="utf-8") + (I18N_DIR / "i18n.c").read_text(encoding="utf-8")
        needed = {f"U+{ord(ch):04X}" for ch in text if CJK_RE.match(ch)}
        for size in (18, 24, 32):
            font = (ROOT / "main" / "assets" / f"ui_font_zh{size}.c").read_text(encoding="utf-8")
            missing = sorted({cp for cp in needed if f"/* {cp} */" not in font})
            self.assertEqual(
                [],
                missing,
                f"main/assets/ui_font_zh{size}.c is missing {len(missing)} glyph(s): {missing}. "
                "Fix: run `python3 scripts/generate_showroom_fonts.py --runner-glyphs "
                "main/showroom/runner_glyphs.txt`.",
            )


if __name__ == "__main__":
    unittest.main(verbosity=2)
