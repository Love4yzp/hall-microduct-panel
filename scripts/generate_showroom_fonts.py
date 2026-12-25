#!/usr/bin/env python3
"""Generate LVGL 9 CJK subset fonts for the Showroom QA Controller panel.

Extracts required glyphs from (all inside this repository):
  1. main/showroom/runner_glyphs.txt  text the runner may send (scenario labels/say,
     mode/stage names, runner messages). Exported by the deployment with
     `showroom-runner glyphs` and passed in via --runner-glyphs; see
     microduck-factory-qa tools/showroom/PROTOCOL.md section 9.
  2. Panel UI strings     (explicit showroom UI vocabulary, main/pages/page_showroom*.c,
     main/showroom/showroom_protocol.c notices,
     main/pages/page_wled.c, main/wled/wled_presets.h)
  3. Printable ASCII      (0x20-0x7E)

Renders 4-bpp antialiased bitmaps via system FreeType2 (Noto Sans CJK SC) and
writes LVGL 9 `lv_font_fmt_txt_dsc_t` C files under `main/assets/`.

Re-run whenever the runner's scenario text or the panel UI copy changes:
    python3 scripts/generate_showroom_fonts.py [--runner-glyphs exported.txt]
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PANEL_ROOT = Path(__file__).resolve().parent.parent
RUNNER_GLYPHS = PANEL_ROOT / "main" / "showroom" / "runner_glyphs.txt"
PAGES_DIR = PANEL_ROOT / "main" / "pages"
ASSETS_DIR = PANEL_ROOT / "main" / "assets"

DEFAULT_FONT_PATHS = (
    Path("/usr/share/fonts/noto-cjk/NotoSansCJK-Medium.ttc"),
    Path("/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"),
    Path("/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc"),
    Path("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"),
)
# NotoSansCJK-*.ttc face index 2 is Simplified Chinese (Noto Sans CJK SC).
DEFAULT_TTC_INDEX = 2

# Explicit panel UI copy (covers all 7 states, maintenance tile, overlays, notices).
PANEL_UI_STRINGS = """
展厅质检 质检演示 演示控制器 维护 维护页 系统维护
待机 自检中 就绪 质检中 正在复位 质检结果 已锁定 等待连接
重新自检 开始 中止 长按中止 长按2秒中止 继续按住 再测一次 返回
鸭子 鸭子连接 脚本 产测脚本 相机A 相机B 灯箱 电量 电池 电压
正在自检 正在复位 请稍候 正在连接 等待控制器状态
请选择演示模式 当前模式 预计 约 秒 分 用时 耗时 进度 阶段 步骤
通过 未通过 没测成 设备异常 已中止 全部通过 异常项 失败项 共项
请联系技术人员 连续系统性失败 请进入维护页解除锁定
控制器离线 请检查网络或控制器服务 控制器未响应 请稍后重试 命令被拒绝 控制器忙碌
鸭子复位 灯箱开 灯箱关 灯箱控制 解除锁定 在线 离线 已连接 未连接
大屏地址 扫码查看详情 维护功能 滑动返回主演示页
未知状态 准备 正面灯 侧面灯 左侧灯 右侧灯 动作 灯光 摄像头
·…：（）「」—，。、！？/+-×✓✕●○
"""

C_RENDERER_SOURCE = r"""
#include <ft2build.h>
#include FT_FREETYPE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint32_t cp;
    uint32_t bitmap_index;
    uint16_t adv_w;
    uint16_t box_w;
    uint16_t box_h;
    int16_t  ofs_x;
    int16_t  ofs_y;
} glyph_info_t;

int main(int argc, char **argv)
{
    if (argc != 7) {
        fprintf(stderr, "Usage: %s <font_path> <face_idx> <px_size> <symbol_name> <cp_file> <out_c>\n", argv[0]);
        return 2;
    }

    const char *font_path = argv[1];
    long face_idx = strtol(argv[2], NULL, 10);
    int px_size = atoi(argv[3]);
    const char *sym_name = argv[4];
    const char *cp_file = argv[5];
    const char *out_c = argv[6];

    FILE *fp_cp = fopen(cp_file, "r");
    if (!fp_cp) {
        perror("fopen cp_file");
        return 1;
    }

    uint32_t *cps = NULL;
    size_t cp_cap = 0, cp_cnt = 0;
    unsigned int cp_val = 0;
    while (fscanf(fp_cp, "%x", &cp_val) == 1) {
        if (cp_cnt == cp_cap) {
            cp_cap = cp_cap ? cp_cap * 2 : 512;
            cps = (uint32_t *)realloc(cps, cp_cap * sizeof(uint32_t));
            if (!cps) return 1;
        }
        cps[cp_cnt++] = (uint32_t)cp_val;
    }
    fclose(fp_cp);

    FT_Library ft = NULL;
    if (FT_Init_FreeType(&ft) != 0) {
        fprintf(stderr, "FT_Init_FreeType failed\n");
        return 1;
    }

    FT_Face face = NULL;
    if (FT_New_Face(ft, font_path, face_idx, &face) != 0) {
        fprintf(stderr, "FT_New_Face failed: %s (index %ld)\n", font_path, face_idx);
        return 1;
    }

    if (FT_Set_Pixel_Sizes(face, 0, (FT_UInt)px_size) != 0) {
        fprintf(stderr, "FT_Set_Pixel_Sizes failed\n");
        return 1;
    }

    glyph_info_t *glyphs = (glyph_info_t *)calloc(cp_cnt, sizeof(glyph_info_t));
    uint8_t *bitmap_buf = NULL;
    size_t bitmap_len = 0, bitmap_cap = 0;
    size_t valid_cnt = 0;

    int max_top = 0;
    int min_bottom = 0;

    for (size_t i = 0; i < cp_cnt; i++) {
        uint32_t cp = cps[i];
        FT_UInt glyph_idx = FT_Get_Char_Index(face, cp);
        if (glyph_idx == 0 && cp != 0x20) {
            continue; /* Skip missing glyphs gracefully */
        }
        if (FT_Load_Glyph(face, glyph_idx, FT_LOAD_DEFAULT | FT_LOAD_TARGET_NORMAL) != 0) {
            continue;
        }
        if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0) {
            continue;
        }

        FT_Bitmap *bmp = &face->glyph->bitmap;
        uint16_t w = (uint16_t)bmp->width;
        uint16_t h = (uint16_t)bmp->rows;
        int16_t ofs_x = (int16_t)face->glyph->bitmap_left;
        int16_t ofs_y = (int16_t)(face->glyph->bitmap_top - (int)h);
        uint16_t adv_w = (uint16_t)((face->glyph->advance.x + 2) >> 2); /* 26.6 -> 12.4 */

        if (w > 0 && h > 0) {
            int top = ofs_y + h;
            int bottom = ofs_y;
            if (top > max_top) max_top = top;
            if (bottom < min_bottom) min_bottom = bottom;
        }

        size_t total_px = (size_t)w * (size_t)h;
        size_t packed_bytes = (total_px + 1) / 2;

        if (bitmap_len + packed_bytes > bitmap_cap) {
            size_t new_cap = bitmap_cap ? bitmap_cap * 2 : 16384;
            while (new_cap < bitmap_len + packed_bytes) new_cap *= 2;
            bitmap_buf = (uint8_t *)realloc(bitmap_buf, new_cap);
            if (!bitmap_buf) return 1;
            bitmap_cap = new_cap;
        }

        glyph_info_t g;
        g.cp = cp;
        g.bitmap_index = (uint32_t)bitmap_len;
        g.adv_w = adv_w;
        g.box_w = w;
        g.box_h = h;
        g.ofs_x = ofs_x;
        g.ofs_y = ofs_y;
        glyphs[valid_cnt++] = g;

        /* Pack 4-bpp continuously across rows, MSB nibble first */
        uint8_t cur_byte = 0;
        int high_nibble = 1;
        for (int y = 0; y < (int)h; y++) {
            const uint8_t *row = bmp->buffer + y * bmp->pitch;
            for (int x = 0; x < (int)w; x++) {
                uint8_t v4 = (uint8_t)((row[x] * 15 + 127) / 255);
                if (high_nibble) {
                    cur_byte = (uint8_t)(v4 << 4);
                    high_nibble = 0;
                } else {
                    cur_byte |= (v4 & 0x0F);
                    bitmap_buf[bitmap_len++] = cur_byte;
                    cur_byte = 0;
                    high_nibble = 1;
                }
            }
        }
        if (!high_nibble) {
            bitmap_buf[bitmap_len++] = cur_byte;
        }
    }

    int line_height = max_top - min_bottom;
    if (line_height < px_size) line_height = px_size;
    int base_line = -min_bottom;

    FILE *out = fopen(out_c, "w");
    if (!out) {
        perror("fopen out_c");
        return 1;
    }

    fprintf(out, "/* Auto-generated by scripts/generate_showroom_fonts.py — do not edit manually.\n");
    fprintf(out, " * Font: %s (index %ld), Size: %d px, Bpp: 4, Glyphs: %zu, Bitmap: %zu bytes\n",
            font_path, face_idx, px_size, valid_cnt, bitmap_len);
    fprintf(out, " */\n\n");
    fprintf(out, "#include \"lvgl.h\"\n\n");

    fprintf(out, "static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {\n");
    for (size_t i = 0; i < bitmap_len; i++) {
        if (i % 16 == 0) fprintf(out, "    ");
        fprintf(out, "0x%02x", bitmap_buf[i]);
        if (i + 1 < bitmap_len) fprintf(out, ",");
        if (i % 16 == 15 || i + 1 == bitmap_len) fprintf(out, "\n");
        else fprintf(out, " ");
    }
    if (bitmap_len == 0) {
        fprintf(out, "    0x00\n");
    }
    fprintf(out, "};\n\n");

    fprintf(out, "static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {\n");
    fprintf(out, "    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},\n");
    for (size_t i = 0; i < valid_cnt; i++) {
        const glyph_info_t *g = &glyphs[i];
        fprintf(out, "    {.bitmap_index = %u, .adv_w = %u, .box_w = %u, .box_h = %u, .ofs_x = %d, .ofs_y = %d}, /* U+%04X */\n",
                g->bitmap_index, g->adv_w, g->box_w, g->box_h, g->ofs_x, g->ofs_y, g->cp);
    }
    fprintf(out, "};\n\n");

    /* Build sparse cmap(s): split into chunks where (cp - range_start) <= 65535 */
    typedef struct {
        size_t start_idx;
        size_t count;
        uint32_t range_start;
        uint16_t range_length;
    } cmap_chunk_t;

    cmap_chunk_t chunks[16];
    size_t chunk_cnt = 0;
    size_t idx = 0;
    while (idx < valid_cnt && chunk_cnt < 16) {
        uint32_t rstart = glyphs[idx].cp;
        size_t j = idx;
        while (j < valid_cnt && (glyphs[j].cp - rstart) <= 65535u) {
            j++;
        }
        chunks[chunk_cnt].start_idx = idx;
        chunks[chunk_cnt].count = j - idx;
        chunks[chunk_cnt].range_start = rstart;
        chunks[chunk_cnt].range_length = (uint16_t)(glyphs[j - 1].cp - rstart + 1);
        chunk_cnt++;
        idx = j;
    }

    for (size_t c = 0; c < chunk_cnt; c++) {
        fprintf(out, "static const uint16_t unicode_list_%zu[] = {\n", c);
        for (size_t k = 0; k < chunks[c].count; k++) {
            uint16_t delta = (uint16_t)(glyphs[chunks[c].start_idx + k].cp - chunks[c].range_start);
            if (k % 12 == 0) fprintf(out, "    ");
            fprintf(out, "0x%04x", delta);
            if (k + 1 < chunks[c].count) fprintf(out, ",");
            if (k % 12 == 11 || k + 1 == chunks[c].count) fprintf(out, "\n");
            else fprintf(out, " ");
        }
        fprintf(out, "};\n\n");
    }

    fprintf(out, "static const lv_font_fmt_txt_cmap_t cmaps[] = {\n");
    for (size_t c = 0; c < chunk_cnt; c++) {
        fprintf(out, "    {\n");
        fprintf(out, "        .range_start = %u,\n", chunks[c].range_start);
        fprintf(out, "        .range_length = %u,\n", chunks[c].range_length);
        fprintf(out, "        .glyph_id_start = %zu,\n", chunks[c].start_idx + 1);
        fprintf(out, "        .unicode_list = unicode_list_%zu,\n", c);
        fprintf(out, "        .glyph_id_ofs_list = NULL,\n");
        fprintf(out, "        .list_length = %zu,\n", chunks[c].count);
        fprintf(out, "        .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY\n");
        fprintf(out, "    },\n");
    }
    fprintf(out, "};\n\n");

    fprintf(out, "static const lv_font_fmt_txt_dsc_t font_dsc = {\n");
    fprintf(out, "    .glyph_bitmap = glyph_bitmap,\n");
    fprintf(out, "    .glyph_dsc = glyph_dsc,\n");
    fprintf(out, "    .cmaps = cmaps,\n");
    fprintf(out, "    .kern_dsc = NULL,\n");
    fprintf(out, "    .kern_scale = 0,\n");
    fprintf(out, "    .cmap_num = %zu,\n", chunk_cnt);
    fprintf(out, "    .bpp = 4,\n");
    fprintf(out, "    .kern_classes = 0,\n");
    fprintf(out, "    .bitmap_format = 0,\n");
    fprintf(out, "};\n\n");

    fprintf(out, "const lv_font_t %s = {\n", sym_name);
    fprintf(out, "    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,\n");
    fprintf(out, "    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,\n");
    fprintf(out, "    .line_height = %d,\n", line_height);
    fprintf(out, "    .base_line = %d,\n", base_line);
    fprintf(out, "    .subpx = LV_FONT_SUBPX_NONE,\n");
    fprintf(out, "    .underline_position = -2,\n");
    fprintf(out, "    .underline_thickness = 1,\n");
    fprintf(out, "    .dsc = &font_dsc\n");
    fprintf(out, "};\n");

    fclose(out);
    printf("Generated %s: %zu glyphs, %zu bitmap bytes (line_height=%d, base_line=%d)\n",
           out_c, valid_cnt, bitmap_len, line_height, base_line);

    FT_Done_Face(face);
    FT_Done_FreeType(ft);
    free(glyphs);
    free(bitmap_buf);
    free(cps);
    return 0;
}
"""


def find_font_path(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit)
        if not p.is_file():
            raise SystemExit(f"Font file not found: {p}")
        return p
    for candidate in DEFAULT_FONT_PATHS:
        if candidate.is_file():
            return candidate
    raise SystemExit(
        "No Noto Sans CJK font found. Pass --font /path/to/NotoSansCJK.ttc"
    )


def read_runner_glyphs(path: Path) -> set[str]:
    """Characters the runner may send, as exported by `showroom-runner glyphs`."""
    if not path.is_file():
        raise SystemExit(f"missing {path}; export it with `showroom-runner glyphs` "
                         "and pass --runner-glyphs")
    return set(path.read_text(encoding="utf-8"))


def extract_panel_page_chars(pages_dir: Path) -> set[str]:
    """Extract non-ASCII characters from the showroom/LED strip pages and sim mocks."""
    chars: set[str] = set()
    sources = [
        *sorted(pages_dir.glob("page_showroom*.[ch]")),
        pages_dir / "page_wled.c",
        PANEL_ROOT / "main" / "showroom" / "showroom_protocol.c",
        PANEL_ROOT / "main" / "wled" / "wled_presets.h",
        *sorted((PANEL_ROOT / "main" / "i18n").glob("*.def")),
        *sorted((PANEL_ROOT / "main" / "i18n").glob("*.[ch]")),
        PANEL_ROOT / "main" / "settings" / "settings_view.c",
        PANEL_ROOT / "main" / "display" / "display_view.c",
        PANEL_ROOT / "main" / "wifi" / "wifi_view.c",
        PANEL_ROOT / "main" / "wifi" / "wifi_connect_screen.c",
        PANEL_ROOT / "main" / "ha" / "ha_config.c",
    ]
    for path in sources:
        for ch in path.read_text(encoding="utf-8"):
            if ord(ch) >= 0x80:
                chars.add(ch)
    sim_mock = PANEL_ROOT / "sim" / "mock"
    if sim_mock.is_dir():
        for path in sorted(sim_mock.glob("*showroom*.[ch]")):
            for ch in path.read_text(encoding="utf-8"):
                if ord(ch) >= 0x80:
                    chars.add(ch)
    return chars


def collect_codepoints() -> list[int]:
    chars: set[str] = {chr(cp) for cp in range(0x20, 0x7F)}
    chars.update(ch for ch in PANEL_UI_STRINGS if ord(ch) >= 0x20)
    chars.update(read_runner_glyphs(RUNNER_GLYPHS))
    chars.update(extract_panel_page_chars(PAGES_DIR))
    # Drop control / whitespace other than ASCII space
    return sorted(ord(ch) for ch in chars if ord(ch) >= 0x20 and not ch.isspace() or ch == " ")


def compile_renderer(tmpdir: Path) -> Path:
    src = tmpdir / "render_lvgl_font.c"
    exe = tmpdir / "render_lvgl_font"
    src.write_text(C_RENDERER_SOURCE, encoding="utf-8")

    cflags = subprocess.check_output(
        ["pkg-config", "--cflags", "freetype2"], text=True
    ).split()
    libs = subprocess.check_output(
        ["pkg-config", "--libs", "freetype2"], text=True
    ).split()

    cmd = ["cc", "-O2", "-std=c11", str(src), *cflags, *libs, "-o", str(exe)]
    subprocess.run(cmd, check=True)
    return exe


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", help="Path to TTF/OTF/TTC font file")
    parser.add_argument(
        "--index",
        type=int,
        default=DEFAULT_TTC_INDEX,
        help=f"Face index inside TTC (default: {DEFAULT_TTC_INDEX} = Noto Sans CJK SC)",
    )
    parser.add_argument(
        "--runner-glyphs",
        help="Updated charset exported by `showroom-runner glyphs`; copied to "
             "main/showroom/runner_glyphs.txt before generating",
    )
    args = parser.parse_args()
    if args.runner_glyphs:
        text = Path(args.runner_glyphs).read_text(encoding="utf-8").strip()
        RUNNER_GLYPHS.write_text(text + "\n", encoding="utf-8")

    font_path = find_font_path(args.font)
    codepoints = collect_codepoints()
    non_ascii = [cp for cp in codepoints if cp >= 0x80]
    print(
        f"Collected {len(codepoints)} unique codepoints "
        f"({len(codepoints) - len(non_ascii)} ASCII + {len(non_ascii)} CJK/symbols)"
    )

    ASSETS_DIR.mkdir(parents=True, exist_ok=True)
    targets = (
        (18, "ui_font_zh18", ASSETS_DIR / "ui_font_zh18.c"),
        (24, "ui_font_zh24", ASSETS_DIR / "ui_font_zh24.c"),
        (32, "ui_font_zh32", ASSETS_DIR / "ui_font_zh32.c"),
    )

    with tempfile.TemporaryDirectory(prefix="showroom_font_") as tmp:
        tmp_path = Path(tmp)
        renderer = compile_renderer(tmp_path)
        cp_file = tmp_path / "codepoints.txt"
        cp_file.write_text(
            "\n".join(f"{cp:x}" for cp in codepoints) + "\n", encoding="utf-8"
        )

        for px_size, sym_name, out_c in targets:
            subprocess.run(
                [
                    str(renderer),
                    str(font_path),
                    str(args.index),
                    str(px_size),
                    sym_name,
                    str(cp_file),
                    str(out_c),
                ],
                check=True,
            )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
