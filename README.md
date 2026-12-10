# EleksTube Reborn

**English** · [Русский](README.ru.md)

Unofficial firmware for the **EleksTube IPS PR1** (Gen2, ESP32, 4 MB). Four screens show hours and minutes. Use the other two for a weekday strip and a monthly calendar, or bring the seconds back.

**[Download 1.4.0](https://github.com/kirillpankov123/EleksTube-Reborn/releases/tag/v1.4.0)** · [USB installation](#usb) · [Test coverage](#tested)

> [!WARNING]
> **Tested on a single EleksTube IPS PR1 (Gen2, 4 MB). Flash at your own risk.**
>
> A clean install erases the factory firmware and settings. Flashing the wrong revision or interrupting a write may leave the clock unable to boot. First make and verify two full backups of your own clock. Without them, restoring the factory firmware may be impossible.
>
> The firmware is provided as is, without warranty to the extent permitted by law. See [GPL-3.0 sections 15–17](LICENSE#L589-L619) for warranty and liability terms.

![EleksTube PR1 · VFD](docs/img/pr1-vfd.jpg)

## On the clock

### Six clock faces

The clock draws every digit and widget in code. Each face has its own matching calendar.

- **Neon** — warm orange segments glow like bent neon tubes.
- **LED** — a 5 × 7 grid of round lights forms each digit.
- **VFD** — the cyan glow of a vacuum fluorescent display, with a red option inspired by vintage car stereos.
- **Thin** — fine, pale strokes leave plenty of space around each digit.
- **CRT** — a green terminal with visible scanlines. Weekends glow amber on the calendar.
- **Pixel** — chunky pixels with a coloured shadow. Choose Classic, Red or Green, or dial in your own hue with Custom.

**Side screens.** Each can show the date, a weekday, a week strip with today highlighted, a monthly calendar or seconds. Put one widget at each end or group them together on the left or right.

**Night mode.** Dim the digits on a schedule and optionally switch the whole palette to red.

![Six clock faces and side widget options](docs/img/faces-widgets.png)

### Nine animated effects

An RGB LED behind each display shines backwards, casting a halo around the screen. In Ambient mode, the colour and brightness of each halo follow the animation.

- **Matrix** — columns of green symbols fall down the screens. Individual characters flicker and change in the fading trails.
- **Warp** — the view from the cockpit as you accelerate. Stars rush out from the centre and stretch into streaks of light.
- **Waves** — three coloured waves cross all six displays. Their motion accounts for the gaps between the tubes.
- **Rocket** — a rocket flies through a star field. Watch for the occasional satellite or fireball.
- **Lava** — blobs of glowing wax merge and split in a lava lamp. Choose from seven palettes, from Classic to Candy.
- **Fire** — each tube has its own flame. The light behind it flickers in sync.
- **Snow** — flakes fall at different speeds and drift sideways in gusts of wind.
- **Aurora** — three translucent curtains of northern lights ripple against a sky of twinkling stars.
- **Jelly** — jellyfish contract their bells, then glide. Their tentacles trace the path they just took.

| Waves | Aurora | Rocket |
|:---:|:---:|:---:|
| ![Waves](docs/img/waves.gif) | ![Aurora](docs/img/aurora.gif) | ![Rocket](docs/img/rocket.gif) |

<details>
<summary>All six clock faces and nine effects in the simulator</summary>

![Clock faces and effects](docs/img/overview.png)

</details>

### One menu across six screens

Press **A** and each screen gets a job. From left to right, the first three show what the four buttons do, which setting you're on and the available options. The next two preview your changes. The last one explains the selected option.

Scroll through Pixel palettes and the digits change colour as you go. Pick the calendar and a diagram shows which tube it will appear in. Night mode even has a little clock dial showing the selected hours.

![Four menu examples in the simulator — Pixel palette, calendar placement, brightness and night mode](docs/img/on-device-menu.png)

**A** opens a setting and confirms your selection. **B** and **C** move through the menu or change a value. **D** takes you back one level. The clock saves your settings when you exit the menu.

<a id="usb"></a>

## First installation over USB

Download **`EleksTube_Gen2_v1.4.0_full.bin`** and **`SHA256SUMS`** from [Releases](https://github.com/kirillpankov123/EleksTube-Reborn/releases/tag/v1.4.0). Put both files in one folder and open a terminal there. Install Python 3, connect the clock with a USB data cable and close other applications using its serial port. You may need a CH340 driver.

**Check the model and flash size — PR1 Gen2, 4 MB.** The factory firmware is tied to your clock. Keep both backups private and safe. They may contain passwords. Stop on any error. Do not proceed until you see `Backup OK`.

<details>
<summary><b>Windows · PowerShell</b></summary>

Find the clock under Ports (COM & LPT) in Device Manager. Replace `COM5` with that port. The Windows commands use esptool 5 syntax and have not been tested on Windows.

```powershell
$Port = 'COM5'
$Image = 'EleksTube_Gen2_v1.4.0_full.bin'
$ErrorActionPreference = 'Stop'
$Expected = (Get-Content .\SHA256SUMS | Where-Object { $_.EndsWith("  $Image") }) -split '\s+'
if ((Get-FileHash $Image -Algorithm SHA256).Hash -ne $Expected[0]) { throw 'Image checksum mismatch' }
py -m pip install 'esptool>=5,<6'
if ($LASTEXITCODE) { throw 'Installation failed' }
$Backup = Join-Path $HOME ("EleksTube-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $Backup -ErrorAction Stop
foreach ($Name in 'a.bin','b.bin') {
    $File = Join-Path $Backup $Name
    py -m esptool --chip esp32 --port $Port --baud 115200 --after no-reset read-flash 0x0 0x400000 $File
    if ($LASTEXITCODE -or (Get-Item $File).Length -ne 4194304) { throw 'Backup failed' }
}
if ((Get-FileHash "$Backup\a.bin").Hash -ne (Get-FileHash "$Backup\b.bin").Hash) { throw 'Backups differ' }
"Backup OK — $Backup"
```

Only after **Backup OK**, run the following command in the same terminal. It erases the entire flash.

```powershell
py -m esptool --chip esp32 --port $Port --baud 115200 write-flash --erase-all 0x0 $Image
```

</details>

<details>
<summary><b>macOS · Linux</b></summary>

Replace `/dev/ttyUSB0` with your port. On macOS, look for a name starting with `/dev/cu.`. Use Bash or Zsh.

```bash
PORT='/dev/ttyUSB0'
IMAGE='EleksTube_Gen2_v1.4.0_full.bin'
python3 -m venv .venv &&
source .venv/bin/activate &&
python -m pip install 'esptool>=5,<6' &&
python -c 'import hashlib,pathlib,sys; p=pathlib.Path(sys.argv[1]); sys.exit(0 if hashlib.sha256(p.read_bytes()).hexdigest()+"  "+p.name in pathlib.Path("SHA256SUMS").read_text().splitlines() else "Image checksum mismatch")' "$IMAGE" &&
BACKUP=$(mktemp -d "$HOME/EleksTube-backup.XXXXXXXX") &&
echo "$BACKUP" &&
python -m esptool --chip esp32 --port "$PORT" --baud 115200 --after no-reset read-flash 0x0 0x400000 "$BACKUP/a.bin" &&
python -m esptool --chip esp32 --port "$PORT" --baud 115200 --after no-reset read-flash 0x0 0x400000 "$BACKUP/b.bin" &&
test "$(wc -c < "$BACKUP/a.bin")" -eq 4194304 &&
cmp "$BACKUP/a.bin" "$BACKUP/b.bin" && echo 'Backup OK'
```

Only after **Backup OK**, run the following command in the same terminal. It erases the entire flash.

```bash
python -m esptool --chip esp32 --port "$PORT" --baud 115200 write-flash --erase-all 0x0 "$IMAGE"
```

</details>

When **WEB SETUP** appears, join the Wi-Fi network shown on the clock with your phone and open `http://192.168.4.1`. The setup network is open, so use it in a trusted location. Enter a 2.4 GHz Wi-Fi network and select **Save and restart**. MQTT is optional. For offline use, select **Close without changes**. Reopen web setup from the clock menu.

To restore the original firmware, replace the last argument of the write command with the full path to your own `a.bin` in quotes. Only use a backup from this clock.

<a id="tested"></a>

## Test coverage

- On one PR1, the 1.4.0 release candidate passed a clean USB install, web setup, offline startup, switching through all six clock faces and restoring the original backup.
- A separate 1.4.0 test build on the same clock connected to Wi-Fi, NTP and MQTT with certificate verification, then fell back to Neon after two induced crashes. The downloadable image excludes the fault injection, personal settings and broker certificate.
- The simulator passed 1,057 checks. No 24-hour soak test or testing on other revisions was performed.

## Build

Use Python, Bash and PlatformIO. Run these commands in a Python virtual environment at the root of a fresh checkout. Keep any existing custom `_USER_DEFINES.h`.

```bash
python -m pip install platformio 'esptool>=5,<6'
cp -n 'include/_USER_DEFINES - empty.h' include/_USER_DEFINES.h
pio run -e EleksTube_Gen2
bash tools/make_release_bins.sh EleksTube_Gen2 release
```

## Networking and diagnostics

- The blank template disables OTA and web crash reports. For a personal build, set `OTA_PASSWORD` and `PR1_DIAG_TOKEN` in your local `include/_USER_DEFINES.h` before building. Keep those binaries private.
- The `*_ota.bin` file contains only the application. Use `*_full.bin` for the first installation. Installing a blank-template build over OTA disables subsequent wireless updates until you flash over USB.
- MQTT supports Home Assistant discovery. Port 8883 uses TLS. Set `MQTT_TLS_CA_PEM` to validate the broker certificate. Without it, the clock cannot verify the server's identity. Keep ports 3232 and 8080 off the public internet.

## Test without a clock

The [simulator](sim/README.md) and [tests](tests/README.md) require Emscripten and Node.js.

```bash
bash sim/build.sh sim/out
node tests/smoke.mjs sim/out/pr1sim.js
```

Reborn is a modified version of EleksTubeHAX dated 11 December 2026. Changes include rendering, widgets, menus and network setup. This project is independent of EleksMaker.

## Credits and license

Built on the work of the authors of [EleksTubeHAX](https://github.com/aly-fly/EleksTubeHAX): Mark Smith (Smitty), who
started the open firmware, Aljaz Ogrin (aly-fly), Clemens Sutor (Martinius79), the Home Assistant work of @victorvuelma and
@gamba69, and the other contributors listed in [README_UPSTREAM.md](README_UPSTREAM.md) and [README_OLD.md](README_OLD.md).
Libraries: TFT_eSPI (Bodmer), NTPClient, RTC_RX8025T, SparkFun APDS9960 (modified copies in `lib/modified_*` keep their own
licenses), Adafruit NeoPixel, PubSubClient, ArduinoJson.

Licensed under the **GNU General Public License v3.0**, see [LICENSE](LICENSE). The modules `lib/esp32-guard`,
`lib/esp32-par` and `lib/rgb565-shade` were written for this project and are also available under the MIT license (see the
`LICENSE` file in each of them).
