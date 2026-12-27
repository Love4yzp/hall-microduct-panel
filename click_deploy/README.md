# SenseCAP Indicator Click Deploy

This folder is a packaging scaffold for a firmware bundle that can flash both
chips in the SenseCAP Indicator:

- ESP32-S3 screen-side firmware
- RP2040 sensor coprocessor firmware

The repository does not commit generated firmware images or flashing tool
binaries. Build outputs are copied into this folder when preparing a release
package.

## Maintainer workflow

From the repository root:

```sh
./dev build
./dev rp2040 build
./click_deploy/sync_from_build.sh
```

Then zip the `click_deploy/` folder. A complete zip should contain:

```text
click_deploy/
  firmware/
    esp32s3/
      bootloader.bin
      partition-table.bin
      indicator_ha.bin
      flasher_args.json
    rp2040/
      firmware.elf
      firmware.uf2
  tools/
    esptool/
    picotool/
  macos_linux/
  windows/
```

The flashing scripts prefer bundled tools under `tools/`. If bundled tools are
not present, they fall back to `esptool`, `esptool.py`, and `picotool` on PATH.

## macOS / Linux

```sh
cd click_deploy
./macos_linux/install.sh
./macos_linux/flash_all.sh
```

To pin serial ports:

```sh
ESPPORT=/dev/cu.usbmodemXXXX ./macos_linux/flash_esp32s3.sh
RP2040_PORT=/dev/cu.usbmodemYYYY ./macos_linux/flash_rp2040.sh
```

## Windows PowerShell

```powershell
cd click_deploy
.\windows\flash_all.ps1
```

To pin serial ports:

```powershell
$env:ESPPORT = "COM7"
$env:RP2040_PORT = "COM8"
.\windows\flash_all.ps1
```

## After flashing

1. Open the Settings gear icon and configure Wi-Fi on the Indicator.
2. Configure the LAN MQTT broker IP in the Settings MQTT modal (plaintext
   `mqtt://<ip>:1883`), or use `setmqtt` / `setmqttca` on the 115200-baud serial
   console for credentials or `mqtts://` TLS.
3. Swipe across the three default tiles:
   - **Tile 0 (`showroom`)**: Light and Motion checks with judged photos.
   - **Tile 1 (`wled`)**: WLED light strip power, brightness, and 6 presets.
   - **Tile 2 (`showroom_maint`)**: Device health, Re-check / Lamp off / Unlock,
     and runner dashboard QR code.
4. Switch between **中文** and **English** at any time (except while a check is
   running or resetting) from Settings.

### Optional: Home Assistant integration

Home Assistant support stays active in the firmware alongside the showroom
pages (legacy HA tiles are not registered by default):

1. In Home Assistant, open **Settings → Devices & services**. Select the
   ESPHome device if discovered, or choose **Add Integration → ESPHome** and
   enter the Indicator's IP address or resolvable hostname with port **6053**.
2. Leave the encryption-key field blank when no Native PSK is configured. If a
   PSK is configured, enter the same base64 key used on the device.

Native API is enabled by default and needs no MQTT broker or MQTT YAML. The
ESPHome device page contains the 12 entities; add dashboard cards separately if
needed. MQTT remains optional for existing broker/topic integrations.

See the [main README's Native API and MQTT guide](../README.md#home-assistant-native-api-and-mqtt)
for entity behavior, PSK security, console commands, and the MQTT alternative.
