# hall-microduct-panel

Showroom control panel firmware for the
[Seeed Studio SenseCAP Indicator](https://www.seeedstudio.com/SenseCAP-Indicator-D1-p-5643.html)
(ESP32-S3 + RP2040), built with ESP-IDF v5.5.6 and LVGL 9.

It serves as the touchscreen remote and display for robot-duck visual
inspection: starting checks, showing live step prompts, displaying the judged
photos and pose skeletons for each run, controlling two WLED light strips, and
exposing a maintenance screen. Image capture and detection run externally on
reCamera units and a showroom runner over MQTT.

> **Showroom booth overview (中文):** For the full booth walkthrough, hardware
> BOM, architecture, and real reCamera debug photos, see
> [`docs/showroom-visual-inspection-overview.md`](docs/showroom-visual-inspection-overview.md).

[![Firmware CI](https://github.com/Love4yzp/hall-microduct-panel/actions/workflows/firmware.yml/badge.svg)](https://github.com/Love4yzp/hall-microduct-panel/actions/workflows/firmware.yml)

## What it looks like

> **Note on screenshots:** The UI screenshots below are rendered by the desktop
> SDL2 simulator (`./dev sim-shot --lang en`) using synthetic sample photos
> ([`sim/assets/make_test_photos.py`](sim/assets/make_test_photos.py)), not
> real booth captures. The device supports switching between **中文** and
> **English** in Settings. For real reCamera debug photos (Cam A light & Cam B
> motion), see
> [`docs/showroom-visual-inspection-overview.md`](docs/showroom-visual-inspection-overview.md).

<table>
  <tr>
    <td align="center" width="50%">
      <img src="assets/showroom-ready.png" alt="Showroom checks home screen showing two independent cards: Light check (automatic on #27) and Motion check (#24 using gamepad button A), each with a Start button." width="300"/><br/>
      <strong>Showroom Home (Tile 0)</strong><br/>
      <sub>Ready state with independent <em>Light</em> (#27, automatic) and <em>Motion</em> (#24, gamepad A key) cards.</sub>
    </td>
    <td align="center" width="50%">
      <img src="assets/showroom-running-motion.png" alt="Motion check in progress at step 3 of 5 on Camera B, with a progress bar, large prompt asking the visitor to make the duck stand up, elapsed time, and a hold-to-abort button." width="300"/><br/>
      <strong>Check in Progress</strong><br/>
      <sub>Live step prompt for <em>Motion</em> (step 3/5, Camera B), progress bar, counters, and hold-to-abort button.</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="assets/showroom-result-light-photos.png" alt="Light check failed result screen showing side-by-side judged photos for lamp on and lamp off with yellow lamp ring and cyan head ROI box, plus a plain-language failure reason and Retry/Back buttons." width="300"/><br/>
      <strong>Light Result &amp; Judged Photos</strong><br/>
      <sub>Failed light run showing the judged <em>on</em> / <em>off</em> photos with lamp ring (yellow), head box (cyan), and reason.</sub>
    </td>
    <td align="center" width="50%">
      <img src="assets/showroom-result-motion-skeletons.png" alt="Motion check passed result screen showing side-by-side standing and sitting pose skeleton images from Camera B with Retry and Back buttons." width="300"/><br/>
      <strong>Motion Result &amp; Skeletons</strong><br/>
      <sub>Passed motion run showing focus-cropped <em>stand</em> and <em>sit</em> pose skeleton frames. Tap any photo to zoom.</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="assets/wled-strip-control.png" alt="WLED light strip control screen showing online status, master power toggle, brightness slider at 71 percent, and six preset buttons: Standby, Tech Blue, Rainbow, PASS, FAIL, and Always On." width="300"/><br/>
      <strong>LED Strip Control (Tile 1)</strong><br/>
      <sub>Shared WLED group control: online badge, power toggle, brightness slider, and 6 presets.</sub>
    </td>
    <td align="center" width="50%">
      <img src="assets/showroom-maintenance.png" alt="System maintenance screen showing runner online status, Re-check, Lamp off, and Unlock action buttons, device health rows for #27, Camera A, and Camera B, and a dashboard QR code with placeholder address 192.168.1.10." width="300"/><br/>
      <strong>Maintenance (Tile 2)</strong><br/>
      <sub>Runner status, Re-check / Lamp off / Unlock controls, raw device health, and dashboard QR code (placeholder URL).</sub>
    </td>
  </tr>
</table>

## How it works

The SenseCAP Indicator is only the control panel and display. It shares one
MQTT connection across the showroom client (`mdqa/showroom/v1/*`), WLED strip
control (`wled/*`), and optional Home Assistant integration:

```mermaid
flowchart LR
    subgraph Indicator["SenseCAP Indicator"]
        S3["ESP32-S3<br/>Display, touch, Wi-Fi,<br/>MQTT, UI, Native API"]
        RP["RP2040<br/>Onboard / Grove sensors"]
        RP -- "UART COBS 115200" --> S3
    end

    Broker["MQTT Broker (LAN)"]
    Runner["Showroom Runner<br/>(external program)"]
    CamA["reCamera A<br/>Duck #27 (light)"]
    CamB["reCamera B<br/>Duck #24 (motion)"]
    WLED["WLED Strips (2 nodes)<br/>wled/microduck/api"]
    HA["Home Assistant (optional)<br/>Native API :6053 / MQTT"]

    S3 <-- "mdqa/showroom/v1/*" --> Broker
    S3 <-- "wled/*" --> Broker
    Broker <-- "state, step, result, photo, cmd" --> Runner
    Runner --> CamA
    Runner --> CamB
    Broker --> WLED
    S3 <-. "optional" .-> HA
```

For the complete booth architecture, station layout, and real reCamera debug
photos, see [`docs/showroom-visual-inspection-overview.md`](docs/showroom-visual-inspection-overview.md).
The showroom MQTT protocol contract is maintained separately in the private
`suharvest/microduck-factory-qa` repository (`tools/showroom/PROTOCOL.md`).

### Default pages

Three swipeable tiles are registered by default in [`main/pages/pages.c`](main/pages/pages.c):

| Tile | Page | Purpose |
| --- | --- | --- |
| 0 | `showroom` | **Light** (`#27`, Cam A, automatic) and **Motion** (`#24`, Cam B, gamepad `A` key), live step prompts, and result screen with tap-to-zoom judged photos |
| 1 | `wled` | Shared WLED strip control: power toggle, brightness slider, and 6 presets (`Standby`, `Tech Blue`, `Rainbow`, `PASS`, `FAIL`, `Always On`) |
| 2 | `showroom_maint` | Runner status, raw device health (`#27`, Cam A, Cam B), **Re-check** / **Lamp off** / **Unlock** actions, and dashboard QR code |

### Key behavior

- **Bilingual UI (中文 / English):** Switch immediately from the Settings gear
  modal without rebooting (persisted in NVS, disabled mid-run).
- **Current-round judged photos only:** Starting a check clears previous
  photos; missing frames are explicitly marked rather than reusing old images.
- **Broker setup:** Configure plaintext `mqtt://<ip>:1883` from Settings, or
  use the 115200-baud serial console (`setmqtt`, `setmqttca`, `mqtthelp`) for
  credentials and `mqtts://` TLS.
- **Weak Wi-Fi tolerance:** Joins the strongest AP with Wi-Fi power saving off
  and reconnects MQTT automatically.

## Quick start

### Build and flash (ESP32-S3)

Requires **ESP-IDF v5.5.6**:

```bash
git clone https://github.com/Love4yzp/hall-microduct-panel.git
cd hall-microduct-panel

export IDF_PATH=/path/to/esp-idf
./dev build              # clean ESP32-S3 build (--no-clean for incremental)
./dev flash              # pass -p /dev/ttyUSB0 if multiple serial ports exist
./dev monitor            # 115200-baud serial console
```

On Windows, use `dev.bat build`, `dev.bat flash`, and `dev.bat monitor`.

For RP2040 coprocessor builds (only needed when sensor/UART code changes), run
`./dev rp2040 build` and `./dev rp2040 upload`; see
[`rp2040/README.md`](rp2040/README.md).

### Desktop simulator & host checks

The desktop simulator requires CMake, `pkg-config`, and SDL2:

```bash
./dev sim                                  # 480x480 interactive window (default: Chinese)
./dev sim --lang en                        # launch in English
./dev sim --tile 1                         # launch on Tile 1 (WLED)
./dev sim --showroom-state result_photo    # jump to a showroom sample state
./dev sim-shot                             # render headless PNGs to sim/build/screenshots/
```

Run the no-hardware verification suite (architecture boundaries, protocol,
WLED, i18n, layout/font parity, and headless simulator smoke tests):

```bash
SIM_SMOKE_REQUIRE=1 python3 scripts/dev_check.py --skip-build
```

## Documentation

| Document | Contents |
| --- | --- |
| [`docs/showroom-visual-inspection-overview.md`](docs/showroom-visual-inspection-overview.md) | Booth overview, visitor workflow, hardware BOM, and real reCamera debug photos (中文) |
| [`docs/showroom-acceptance.md`](docs/showroom-acceptance.md) | Showroom acceptance criteria (paired with [`docs/showroom-pad-keys.json`](docs/showroom-pad-keys.json)) |
| [`docs/customize-template.md`](docs/customize-template.md) | Customizing pages, palette, icons, and fonts |
| [`main/ARCHITECTURE.md`](main/ARCHITECTURE.md) | Firmware boot sequence, module boundaries, and event delivery |
| [`docs/ci-cd.md`](docs/ci-cd.md) | GitHub Actions CI, automatic SemVer tagging, and release pipeline |
| [`main/ha/README.md`](main/ha/README.md) | Optional Home Assistant Native API / MQTT support, serial commands, and security boundaries |

## Project layout

| Path | Responsibility |
| --- | --- |
| `main/pages/` | Active tiles (`page_showroom*.c`, `page_wled.c`) and optional Home Assistant pages |
| `main/showroom/` | Showroom MQTT protocol tracker, photo store/JPEG decode, station mapping |
| `main/wled/` | WLED presets, payload builder, throttle, and UI-free model |
| `main/i18n/` | Single bilingual (`zh` / `en`) string table, runner-key translation, NVS persistence |
| `main/ha/` | Entity Registry/Core, Native API (Noise/mDNS), HA MQTT adapter, broker modal |
| `main/mqtt/`, `main/wifi/`, `main/cmd/` | Shared MQTT lifecycle, Wi-Fi state/scanning, serial console commands |
| `main/nav/`, `main/settings/`, `main/display/` | Dynamic tileview host, per-tile Settings modal, backlight/sleep |
| `main/rp2040/`, `main/sensor/`, `rp2040/` | ESP32-S3 UART/COBS ingress, sensor cache, RP2040 PlatformIO firmware |
| `sim/` | Hardware-free 480×480 SDL2 simulator and synthetic test photos |
| `docs/` | Showroom visual inspection overview & debug photos (`docs/images/showroom/`), acceptance criteria, customization, CI/CD, and stability records |
