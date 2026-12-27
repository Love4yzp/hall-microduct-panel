# sim-preview — Cross-platform headless screenshot of the PC simulator

Invoke this skill to render the current 480×480 LVGL 9.6.0 UI on Linux or macOS
without a physical display, window focus, or external image conversion tools.

The simulator supports headless rendering under `SDL_VIDEODRIVER=dummy` and
writes 480×480 PNG files directly when `SIM_SCREENSHOT=<path.png>` is set
(compositing `lv_screen_active()` with `lv_layer_top()` by default so top-layer
modals like Settings render cleanly).

## Quick Capture (all sample scenes)

From the repository root:

```bash
./dev sim-shot
SIM_LANG=en ./dev sim-shot
```

This builds `sim/` (automatically reusing `managed_components/lvgl__lvgl` if
present, or fetching LVGL `v9.6.0` otherwise) and writes 31 PNGs defined by
`SIM_SHOT_TARGETS` in `scripts/dev.py` under `sim/build/screenshots/`,
including:

- **Tile 0 (`showroom`)**: `showroom_idle.png`, `showroom_preflight.png`,
  `showroom_ready.png`, `showroom_ready_partial.png`, `showroom_running.png`,
  `showroom_running_fail.png`, `showroom_motion.png`,
  `showroom_motion_pass.png`, `showroom_motion_timeout.png`,
  `showroom_motion_sit_timeout.png`, `showroom_motion_nophoto.png`,
  `showroom_motion_zoom.png`, `showroom_aborting.png`, `showroom_result.png`,
  `showroom_result_pass.png`, `showroom_result_photos.png`,
  `showroom_result_photos_missing.png`, `showroom_result_photos_zoom.png`,
  `showroom_result_many_reasons.png`, `showroom_site_problem.png`,
  `showroom_device_error.png`, `showroom_offline.png`, `showroom_locked.png`
- **Tile 1 (`wled`)**: `wled.png`, `wled_offline.png`
- **Tile 2 (`showroom_maint`)**: `showroom_maint.png`
- **Modals**: `settings.png`, `settings_locked.png`, `display.png`,
  `wifi.png`, `mqtt.png`

Pass `-o <dir>` to write screenshots to another directory, or `--lvgl-dir <path>`
to point at an existing local LVGL 9.6.0 checkout.

## Manual Build & Single-Screen Capture

1. **Configure and build** (incremental; auto-uses `managed_components/lvgl__lvgl` when present):
   ```bash
   cmake -S sim -B sim/build && cmake --build sim/build --parallel
   ```
   To specify a custom local LVGL path (offline builds):
   ```bash
   cmake -S sim -B sim/build -DLVGL_DIR=/path/to/lvgl && cmake --build sim/build --parallel
   ```

2. **Render a single screen headlessly** (exits automatically after saving PNG):
   ```bash
   SDL_VIDEODRIVER=dummy SIM_TILE=0 SIM_SHOWROOM_STATE=ready SIM_SCREENSHOT=/tmp/showroom_ready.png ./sim/build/sensecap_sim
   SDL_VIDEODRIVER=dummy SIM_TILE=0 SIM_SHOWROOM_STATE=result_photo SIM_SCREENSHOT=/tmp/showroom_light_result.png ./sim/build/sensecap_sim
   SDL_VIDEODRIVER=dummy SIM_TILE=1 SIM_SCREENSHOT=/tmp/wled.png ./sim/build/sensecap_sim
   SDL_VIDEODRIVER=dummy SIM_TILE=2 SIM_SHOWROOM_STATE=ready SIM_SCREENSHOT=/tmp/showroom_maint.png ./sim/build/sensecap_sim
   SDL_VIDEODRIVER=dummy SIM_OPEN_SETTINGS=1 SIM_SHOWROOM_STATE=ready SIM_SCREENSHOT=/tmp/settings.png ./sim/build/sensecap_sim
   ```

3. **View**: inspect the resulting `.png` file directly with the file/image viewer (`Read`).

## Interactive Simulator

```bash
./dev sim
./dev sim --lang en
./dev sim --tile 1
./dev sim --showroom-state result_photo
```

## Environment Variables

- `SDL_VIDEODRIVER=dummy`: headless SDL2 backend (no X11/Wayland/Aqua window required).
- `SIM_LANG=zh|en`: UI language (`zh` default).
- `SIM_TILE=0|1|2`: jump immediately (`LV_ANIM_OFF`) to the specified nav tile (`0=showroom`, `1=wled`, `2=showroom_maint`).
- `SIM_SHOWROOM_STATE=<state>`: select showroom sample state (see `sim/mock/mock_showroom.c`).
- `SIM_SHOWROOM_ZOOM=<0|1>`: open judged photo slot zoomed on startup.
- `SIM_WLED_STATE=offline`: render the WLED strip page in offline state.
- `SIM_OPEN_SETTINGS=1`, `SIM_OPEN_DISPLAY=1`, `SIM_OPEN_WIFI=1`, `SIM_OPEN_MQTT=1`: open the corresponding modal on `lv_layer_top()`.
- `SIM_SCREENSHOT=<path>`: write screenshot and exit (`.png` by default; `.bmp` still supported).
- `SIM_SCREENSHOT_LAYER=composite|active|top`: select composited (default), active screen only, or top layer only.
