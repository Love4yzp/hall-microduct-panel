# main/AGENTS.md — Firmware Code Guide

代码层开发参考。全局边界、验证入口与规则固化流程见根目录 [`AGENTS.md`](../AGENTS.md)；增删业务页、改 HA 实体、换主题配色或加子集字体先读 [`docs/customize-template.md`](../docs/customize-template.md)。

---

## 目录速查

```
main/
  main.c              入口（bsp → lv_port → view_event_init() → view → model）
  indicator_view.c    视图初始化（nav → modals → ha_control_binding → pages → wifi → settings）
  indicator_model.c   模型初始化（Core/HA/Native 先于 Wi-Fi/MQTT）
  view_data_types.h   事件 ID + payload 结构体权威定义
  view_event/         跨域事件 deep module（公开 seam：view_event.h）
  lv_port.c           ⚠️ BSP 硬件边界（见禁区）
  lv_mem_psram.c      LVGL 分配器后端（CONFIG_LV_USE_CUSTOM_MALLOC → PSRAM）

  nav/                动态 lv_tileview 导航宿主（NAV_TILE_MAX = 12）
  pages/              业务 tile 页（pages.[ch], page_style.[ch], page_showroom*.[ch], page_wled.[ch]）
  assets/             LVGL 9 图像/字体资源（固件与模拟器共用）
  showroom/           展厅 QA 客户端、工位编号（showroom_stations.h）与字库清单
  wled/               展厅灯带（WLED）协议与预设（wled_presets.h）
  i18n/               唯一双语表（i18n_strings.def）、翻译器与 NVS 语言模型
  ha/                 Entity Registry/Core、MQTT/Native API、ha_control_binding.[ch]
  wifi/ display/ settings/ sensor/ rp2040/ btn/ mqtt/ storage/ cmd/ lvgl_health/ util/
```

---

## 导航与新建页面

- 默认业务页在 `main/pages/pages.c` 的 `k_default_pages[]` 注册（`showroom` / `wled` / `showroom_maint`），固件与 `sim/main.c` 共用 `pages_register_all()`。
- **Showroom 约定**：READY 按协议 `modes[].label` / `ok` / `msg` 显示 `light` 与 `motion` 两排；鸭子编号与已确认手柄键位只在 `main/showroom/showroom_stations.h` 配置（须与 `docs/showroom-pad-keys.json` 一致）；文案统一放 `main/i18n/i18n_strings.def`。
- **WLED 约定**：亮度滑块按 200 ms 节流并补发松手值；MQTT 离线时直接丢弃命令。
- **新建全屏 Tile 业务页（两步）**：
  1. `./scripts/new_page.sh my_page` 生成 `main/pages/page_my_page.[ch]`。
  2. 在 `main/pages/pages.c` 的 `k_default_pages[]` 追加 `{ .id = "my_page", .create = ..., .subscribe = ... }`（CMake 自动收集 `main/pages/*.c`）。
- **新建系统 Modal 弹窗**：`./scripts/new_page.sh <name> modal`（挂在 `lv_layer_top()`），按脚本提示接入 `main/CMakeLists.txt` 和 `main/indicator_view.c`。

---

## 跨域通信（`view_event.h`）

```c
struct view_data_sensor_data data = { .sensor_type = SHT41_SENSOR_TEMP, .value = 25.3f };
view_event_delivery_t res = view_event_publish_state(VIEW_EVENT_SENSOR_DATA, &data, sizeof(data));
// 订阅：view_event_subscribe(VIEW_EVENT_SENSOR_DATA, my_handler, NULL);
```

- 关键命令使用 `view_event_post_command()` 且必须显式处理返回值（`architecture_scan.py` 自动门禁）。
- 所有事件 ID/payload 定义在 `main/view_data_types.h`，并附行内 payload/生命周期注释。

---

## LVGL 9 资源与禁区

- **头文件与 API**：`#include "lvgl.h"`（非 `lvgl/lvgl.h`）；事件用 `lv_obj_send_event(obj, LV_EVENT_CLICKED, NULL)`；Grid 描述数组必须为 `static const int32_t`。
- **图像格式（RGB565 + A8）**：
  ```c
  const lv_image_dsc_t ui_img_xxx = {
      .header.magic  = LV_IMAGE_HEADER_MAGIC,
      .header.cf     = LV_COLOR_FORMAT_RGB565A8,
      .header.flags  = 0,
      .header.w      = W,
      .header.h      = H,
      .header.stride = W * 2,
      .data_size     = sizeof(ui_img_xxx_data),
      .data          = ui_img_xxx_data,
  };
  ```
- **禁区**（非硬件/依赖任务不动）：`main/lv_port.c`、`components/bsp/`、`managed_components/`。

---

## 验证入口

统一通过根目录单一入口执行（详见 [`AGENTS.md`](../AGENTS.md)）：

```bash
SIM_SMOKE_REQUIRE=1 python3 scripts/dev_check.py --skip-build
./dev build
```

---

## 常见编译与运行错误速查

| 错误信息 | 原因 | 修复 |
| --- | --- | --- |
| `lvgl/lvgl.h: No such file` | 旧 LVGL 8 路径 | 改为 `#include "lvgl.h"` |
| `lv_event_send` / `LV_IMG_CF_TRUE_COLOR_ALPHA` | 旧 LVGL 8 API | 改用 `lv_obj_send_event` / `LV_COLOR_FORMAT_RGB565A8` + `header.stride` |
| Grid 布局错乱或崩溃 | 栈上局部数组传给 `lv_obj_set_grid_dsc_array` | 改为 `static const int32_t` |
| 模拟器有字体但固件链接报错 | `sdkconfig.defaults` 与 `sim/lv_conf.h` 字号不同步 | 同步两边字号（`dev_check.py` 会直接指出缺失字号） |
| `ui_font_zh*.c` 缺字 | `i18n_strings.def` 新增汉字未重生成字库 | 运行 `python3 scripts/generate_showroom_fonts.py --runner-glyphs main/showroom/runner_glyphs.txt` |
| LVGL assert / crash | 未持锁访问 LVGL | 加 `lv_port_sem_take()` / `lv_port_sem_give()` |
| `Error create mqtt task` | LVGL 控件挤占内部 RAM | 保持 `CONFIG_LV_USE_CUSTOM_MALLOC=y`、`main/lv_mem_psram.c` 与 `-u lv_mem_init` |
