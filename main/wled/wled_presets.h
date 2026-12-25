#ifndef WLED_PRESETS_H
#define WLED_PRESETS_H

/*
 * Single place to edit the strip's topics and preset definitions.
 *
 * X(preset id stored in WLED, i18n title id, i18n subtitle id, swatch color 0xRRGGBB)
 *
 * Ids must match the presets saved on the WLED node. Edit the preset text in
 * main/i18n/i18n_strings.def, then rerun scripts/generate_showroom_fonts.py.
 */
#define WLED_PRESET_LIST(X)                                              \
    X(1, I18N_WLED_PRESET_1_TITLE, I18N_WLED_PRESET_1_SUB, 0xFFC58A)     \
    X(2, I18N_WLED_PRESET_2_TITLE, I18N_WLED_PRESET_2_SUB, 0x2196F3)     \
    X(3, I18N_WLED_PRESET_3_TITLE, I18N_WLED_PRESET_3_SUB, 0xAB47BC)     \
    X(4, I18N_WLED_PRESET_4_TITLE, I18N_WLED_PRESET_4_SUB, 0x43A047)     \
    X(5, I18N_WLED_PRESET_5_TITLE, I18N_WLED_PRESET_5_SUB, 0xE53935)     \
    X(6, I18N_WLED_PRESET_6_TITLE, I18N_WLED_PRESET_6_SUB, 0xFFFFFF)

/*
 * Commands go to the group topic shared by both strip nodes (wled-microduck-c6
 * and wled-microduck-c6-2). Brightness and online feedback follow node 1 only.
 */
#define WLED_TOPIC_API    "wled/microduck/api"
#define WLED_TOPIC_BRI    "wled/microduck-c6/g"
#define WLED_TOPIC_STATUS "wled/microduck-c6/status"

#endif /* WLED_PRESETS_H */
