#ifndef WLED_PRESETS_H
#define WLED_PRESETS_H

/*
 * Single place to edit the strip's topics and preset buttons.
 *
 * X(preset id stored in WLED, button title, subtitle, swatch color 0xRRGGBB)
 *
 * Ids must match the presets saved on the WLED node. After changing any text,
 * rerun scripts/generate_showroom_fonts.py so the CJK subset has the glyphs.
 */
#define WLED_PRESET_LIST(X)                  \
    X(1, "待机",   "暖白", 0xFFC58A)         \
    X(2, "科技蓝", "流动", 0x2196F3)         \
    X(3, "彩虹",   "氛围", 0xAB47BC)         \
    X(4, "PASS",   "绿",   0x43A047)         \
    X(5, "FAIL",   "红",   0xE53935)         \
    X(6, "常亮",   "白光", 0xFFFFFF)

/*
 * Commands go to the group topic shared by both strip nodes (wled-microduck-c6
 * and wled-microduck-c6-2). Brightness and online feedback follow node 1 only.
 */
#define WLED_TOPIC_API    "wled/microduck/api"
#define WLED_TOPIC_BRI    "wled/microduck-c6/g"
#define WLED_TOPIC_STATUS "wled/microduck-c6/status"

#endif /* WLED_PRESETS_H */
