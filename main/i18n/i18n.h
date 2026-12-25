#ifndef I18N_H
#define I18N_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum app_lang {
    APP_LANG_ZH = 0,
    APP_LANG_EN = 1,
    APP_LANG_COUNT = 2,
};

enum i18n_id {
#define X(id, zh, en) id,
#include "i18n_strings.def"
#undef X
    I18N_COUNT,
};

/* Active language (default: APP_LANG_ZH). */
enum app_lang i18n_get_lang(void);
bool i18n_set_lang(enum app_lang lang);

/* Pure decoders for NVS bytes and CLI/env codes. Invalid input yields default. */
enum app_lang i18n_decode_stored(const uint8_t *buf, size_t len, bool read_ok);
bool i18n_parse_code(const char *code, enum app_lang *out_lang);

/* Self-name in its own language (always "中文" / "English"). */
const char *i18n_lang_name(enum app_lang lang);

/* Table lookup. */
const char *i18n_str(enum i18n_id id);
const char *i18n_str_for(enum app_lang lang, enum i18n_id id);

/* Table introspection for host tests. */
size_t i18n_string_count(void);
const char *i18n_entry_name(size_t idx);
const char *i18n_entry_zh(size_t idx);
const char *i18n_entry_en(size_t idx);

/* Runner-keyed lookups.
 * - In Chinese: prefer runner_text when non-empty.
 * - In English: translate by (mode, key); fall back to runner_text if unknown.
 */
const char *i18n_mode_label_for(
    enum app_lang lang, const char *mode_key, const char *runner_label);
const char *i18n_mode_label(const char *mode_key, const char *runner_label);
const char *i18n_mode_short_for(enum app_lang lang, const char *mode_key);
const char *i18n_mode_short(const char *mode_key);

const char *i18n_stage_label_for(
    enum app_lang lang, const char *mode_key, const char *stage_key,
    const char *runner_label);
const char *i18n_stage_label(
    const char *mode_key, const char *stage_key, const char *runner_label);

const char *i18n_step_label_for(
    enum app_lang lang, const char *mode_key, const char *step_key,
    const char *runner_label);
const char *i18n_step_label(
    const char *mode_key, const char *step_key, const char *runner_label);

const char *i18n_step_say_for(
    enum app_lang lang, const char *mode_key, const char *step_key,
    const char *runner_say);
const char *i18n_step_say(
    const char *mode_key, const char *step_key, const char *runner_say);

/* Reason / error code lookups (NULL when unknown). */
const char *i18n_reason_text_for(enum app_lang lang, const char *reason_code);
const char *i18n_reason_text(const char *reason_code);
const char *i18n_error_code_text_for(enum app_lang lang, const char *error_code);
const char *i18n_error_code_text(const char *error_code);

/* Device names & free-text pattern formatting. */
const char *i18n_device_name_for(enum app_lang lang, const char *device_key);
const char *i18n_device_name(const char *device_key);
void i18n_format_device_problem_for(
    enum app_lang lang, const char *msg, char *buf, size_t size);
void i18n_format_locked_error_for(
    enum app_lang lang, const char *error_code, const char *error_msg,
    int fail_streak, char *buf, size_t size);
void i18n_format_idle_error_for(
    enum app_lang lang, const char *error_code, const char *error_msg,
    char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* I18N_H */
