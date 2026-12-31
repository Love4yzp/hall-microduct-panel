# PROJECT KNOWLEDGE BASE

Scope: SenseCAP Indicator firmware (`ESP32-S3` screen/network/UI + `RP2040` sensor acquisition).

## Stack & Boot

- **ESP-IDF v5.5.6** (fixed baseline), **LVGL 9.6** (ESP Component Manager), desktop SDL2 simulator (`sim/`).
- **Boot order (`main/main.c`)**: `bsp_board_init()` → `lv_port_init()` → `view_event_init()` → `indicator_view_init()` → `indicator_model_init()`.
- Shared MQTT starts before Wi-Fi so early `GOT_IP` events cannot strand pending starts.
- Detailed `main/` layout, LVGL 9 asset format, and compile/runtime troubleshooting live in [`main/AGENTS.md`](main/AGENTS.md).

## Where To Look

| Task | Start Here |
| --- | --- |
| Customizing pages, entities, palette, icons, or fonts | `docs/customize-template.md`, `scripts/new_page.sh` |
| Showroom QA remote (`mdqa-showroom/v1`) | protocol: `tools/showroom/PROTOCOL.md` in `suharvest/microduck-factory-qa` (single source; do not copy); code: `main/showroom/`, `main/pages/page_showroom*.c`; pad keys: `docs/showroom-pad-keys.json`; CJK fonts: `scripts/generate_showroom_fonts.py --runner-glyphs main/showroom/runner_glyphs.txt` |
| LED strip panel (WLED over shared MQTT) | `main/wled/wled_presets.h`, `main/wled/`, `main/pages/page_wled.c` |
| Bilingual UI (`中文` / `English`) | `main/i18n/i18n_strings.def` (single table), `main/i18n/i18n.[ch]`, `main/i18n/i18n_model.[ch]` |
| Boot & wiring | `main/main.c`, `main/indicator_view.c`, `main/indicator_model.c` |
| Events & payloads | `main/view_data_types.h`, `main/view_event/view_event.h` |
| Navigation & business pages | `main/nav/nav.[ch]`, `main/pages/pages.c`, `main/pages/page_style.h` |
| HA Entity Core, MQTT, Native API & bindings | `main/ha/entity_registry.*`, `main/ha/entity_core.*`, `main/ha/ha_control_binding.[ch]`, `main/ha/README.md` |
| System domains | `main/wifi/`, `main/settings/`, `main/mqtt/`, `main/display/`, `main/rp2040/`, `main/sensor/` |
| Simulator & headless preview | `sim/main.c`, `sim/lv_conf.h`, `./dev sim`, `./dev sim-shot` |
| CI/CD & branch protection | `.github/workflows/firmware.yml`, `docs/ci-cd.md` |

## Architecture Invariants

- **Domain boundaries**: Vertical slices under `main/<domain>/`. ESP32-S3 receives sensors from RP2040 (no direct Grove drivers on ESP32-S3). Views (`*_view.c`, `*_screen.c`, `main/pages/`, `ha_control_binding.[ch]`) own LVGL; models and transport adapters stay UI-free.
- **Template boundary**: `main/nav/` never includes `pages/` or `ha/`; `main/pages/` never includes hardware/transport internals and uses Flex/Grid (`static const int32_t` arrays) with zero `lv_obj_set_pos()`.
- **Events & locking**: All cross-domain `VIEW_EVENT_*` traffic goes through `view_event.h`; background tasks update LVGL via `lv_port_sem_take()` / `lv_port_sem_give()`.
- **HA state & security**: `entity_core` owns RAM-only runtime state (survives transport reconnects; local commands stay applied offline). MQTT and Native API have independent enable keys; `view_data_wifi_st.has_ip` gates LAN transports/mDNS (`is_network` is public Internet only). Native without PSK is plaintext; configuring a PSK makes Noise mandatory (`main/ha/README.md`).
- **Build hygiene**: `./dev build` cleans `build/` by default (`--no-clean` for incremental); preserve clean-by-default.

## Single Verification Entry Point

Run all host gates (architecture scan, layout/font parity, i18n, protocol, bad-sample regressions, simulator smoke) through **one** command:

```bash
SIM_SMOKE_REQUIRE=1 python3 scripts/dev_check.py --skip-build
```

Full check including clean ESP32-S3 firmware build:

```bash
python3 scripts/dev_check.py
```

Visual check (interactive / headless PNGs): `./dev sim` · `./dev sim-shot`. Firmware build only: `./dev build`.

## Rule Hardening (L1–L4)

`AGENTS.md` teaches **how** to work; executable checks in `scripts/dev_check.py` and CI (`.github/workflows/firmware.yml` + `main` branch protection) prevent **mistakes**. Do not bloat `AGENTS.md` with long lists of "must/never" prose—promote recurring rules to code.

- **When to harden**:
  - **1× redline** (hardware safety, data loss, release drift, secret leak, unconfirmed hardware prompt) → harden immediately.
  - **2–3× recurring friction** (font/layout drift, hardcoded i18n, boundary import, missed command error) → harden into a check.
  - **Never harden** exploratory prototypes, unsettled aesthetics, or one-off experiments.
- **4-step bug-hardening loop**:
  1. **Keep the bad sample** under `scripts/fixtures/bad_samples/` before fixing.
  2. **Write the regression check** (in `scripts/test_bad_samples.py` or the domain's `scripts/test_*.py`): confirm it fails on the bad sample and passes after the fix.
  3. **Make errors actionable**: state *where it failed + expected state + how to fix*.
  4. **Wire into `scripts/dev_check.py`**: `test_project_knowledge.py` blocks any unregistered `scripts/test_*.py` / `scripts/verify_*.py`.
