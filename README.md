# GNSS Info

Status of the GNSS receiver on the M5Stack CardputerZero with the Cap LoRa-1262: position, satellites, signal strength, fix quality, time, trip and raw NMEA, on twelve pages.

**Shows what the receiver reports. Writes to it only to turn its satellite sentences back on, and never saves anything in it.**

<p>
  <img src="docs/images/overview.png" width="320" alt="Overview: position, DOP, satellites per system and a small sky plot">
  <img src="docs/images/dashboard.png" width="320" alt="Dashboard: speed, course, altitude, satellites, HDOP and fix in large tiles">
  <img src="docs/images/sky.png" width="320" alt="Sky plot with PRN numbers and a table of used and visible satellites per system">
  <img src="docs/images/signal.png" width="320" alt="C/N0 bars for every satellite, coloured by system, with the mean of used satellites">
</p>

Screenshots from the desktop build, which replays a synthetic recording (`testdata/sample.nmea`).

## Why

The Cap LoRa-1262 has a multi-constellation receiver (AT6668 in an ATGM336H module) that tracks GPS, GLONASS, Galileo, BeiDou, QZSS and SBAS. Most apps use it for a position and nothing else. GNSS Info shows everything the receiver says about itself: which satellites it sees and uses, how strong each signal is, how good the geometry is, how long the first fix took, and the raw sentences.

It also explains what is wrong when something is: no data on the port, a port that cannot be opened, or a receiver that another app has told to stop sending satellite data.

## Devices

| Device | Tested |
|---|---|
| M5Stack CardputerZero with Cap LoRa-1262 (AT6668, ATGM336H) | Debian 13, APPLaunch 0.6.111 |

The app reads NMEA 0183 from `/dev/ttyS0` at 115200 baud. Another receiver that sends NMEA there should work too; the automatic satellite output request only applies to CASIC receivers (AT6558, AT6668).

## What it does

Keys `4` and `5` switch pages; `6` and `7` do what the key bar above them says.

| Page | Shows | `6` | `7` |
|---|---|---|---|
| **Overview** | position, altitude, speed, course, date and time, DOP, satellites per system, small sky plot | coordinate format | PRN labels |
| **Dashboard** | speed (with trip maximum), course, altitude, satellites, HDOP, fix and its age, in large tiles | speed unit | |
| **Sky** | sky plot (used, tracked, not heard) and used/visible per system with mean C/N0 | PRN labels | |
| **Signal** | C/N0 of every satellite as bars, with the mean of the used ones | filter: all, used, GPS, GLO, GAL, BDS, QZSS | sort: system, C/N0, elevation |
| **Systems** | per system: visible, tracked, used, mean and maximum C/N0, signals (L1 C/A, E1 B/C, B1I …) | mean of all or used | |
| **Fix** | fix type, quality, mode, status, satellites, time to first fix, fix age, DGPS, PDOP/HDOP/VDOP with a rating, altitudes and geoid separation, accuracy from GST | | |
| **Coords** | the position as DEG, DMS, DDM, UTM, MGRS, Maidenhead locator, Plus Code and geohash | | |
| **Time** | UTC and local time, day of year, ISO week, GPS week and time of week, Unix time, GPS−UTC, offset of the system clock | | |
| **Trip** | distance, moving and elapsed time, average and maximum speed, ascent and descent, altitude range, distance and bearing to start | reset (press twice) | |
| **History** | the last 15 minutes as a graph: satellites, C/N0 or HDOP, with a fix strip | value | 2, 5 or 15 min |
| **NMEA** | raw sentences, coloured by talker, with counters and errors | pause | all, wrapped, without satellite sentences, statistics |
| **Settings** | theme, start page, units, coordinate format, PRN labels, satellite output; version, port and config file | next row | change |

<p>
  <img src="docs/images/systems.png" width="320" alt="Systems page">
  <img src="docs/images/fix.png" width="320" alt="Fix page">
  <img src="docs/images/coords.png" width="320" alt="Coordinates in eight formats">
  <img src="docs/images/time.png" width="320" alt="Time page">
  <img src="docs/images/trip.png" width="320" alt="Trip page">
  <img src="docs/images/history.png" width="320" alt="History graph of satellites over five minutes">
  <img src="docs/images/nmea.png" width="320" alt="Raw NMEA sentences">
  <img src="docs/images/settings.png" width="320" alt="Settings page">
</p>

The status bar shows the fix, satellites used/visible, the battery and the time on every page. The light theme (`8`) looks like this:

<p>
  <img src="docs/images/dashboard-light.png" width="320" alt="Dashboard in the light theme">
  <img src="docs/images/sky-light.png" width="320" alt="Sky page in the light theme">
</p>

### What it changes

- **The receiver.** Only when data arrives but no satellite sentences (GSV) for 5 seconds. Some apps switch the receiver to position sentences only; the Sky, Signal and Systems pages would then stay empty. Seen with MeshZero 0.3.0: its Meshtastic radio sets the receiver to RMC and GGA when it starts, and the receiver keeps that after MeshZero closes, because the Cap stays powered. GNSS Info sends `$PCAS03,,,1,1,,,,,,,,,,,,,,*02`, which turns GSA and GSV on and leaves every other sentence as it was. It is not saved in the receiver (no `$PCAS00`), so it lasts until the receiver loses power. Two attempts, at most six per run, so it never keeps fighting another app. Every step is shown and logged. `auto_satellite_output=no` turns it off; then the app never writes to the port.
- **Power for the Cap.** The app switches the Cap's 5 V supply (`ext_5v_out`) on if it is off, and off again on exit only if it switched it on.
- **Its own settings**, in `~/.config/gnss-info/gnss-info.conf`, and only when you change one. Nothing else is written. Screenshots (`fn` + `J`) go to `~/Pictures/Screenshots/`.

Your position stays on the device. The app has no network code.

## Installing

**From the Store:** open the Store on the CardputerZero and find **GNSS Info**, or enter the share code `GNSS`.

**From a package:** copy `gnss-info_<version>_rev1_arm64.deb` from the [releases page](../../releases) to the device and run:

```sh
sudo apt install ./gnss-info_<version>_rev1_arm64.deb
```

GNSS Info then appears in APPLaunch. It runs as the normal user (`pi`), who needs the `dialout` and `gpio` groups; the factory image has both.

## Using it

| Key | Action |
|---|---|
| `4`, `Z`, fn + `Z` (left) | previous page |
| `5`, `C`, fn + `C` (right) | next page |
| `6`, `7` | page actions, see the key bar |
| `F`, `X`, fn + `F`/`X` (up, down), Enter | move and change on the Settings page |
| `8` | dark or light theme |
| fn + `H` | help for the page: what it shows and what its keys do; any key closes it |
| Esc | back to Overview; on Overview it shows how to exit |
| Esc, held | exit |
| fn + `J` | screenshot |

### When something is missing

| Message | Meaning |
|---|---|
| **NO GNSS DATA** | the port is open but nothing arrives. Is the Cap attached? Is another app using the port? (Two programs reading the same serial port each get only part of the sentences.) |
| **CANNOT OPEN GNSS PORT** | `/dev/ttyS0` cannot be opened; the message says why |
| **NO SATELLITE DATA** | position works but the receiver sends no GSV. GNSS Info asks it to send them again (see above) and shows how that went |
| `SAT 26/?` in the status bar | the same: satellites used are known, visible ones are not |

A first fix after a long time off takes a few minutes under open sky; indoors it may not come at all. The Fix page shows the time to first fix, or how long it has been trying.

### Settings

The Settings page saves every change at once. The file can also be edited:

```ini
[application]
dark_mode=yes
# overview, dashboard or last
start_page=overview

[display]
# kmh, ms, kn or mph
speed_unit=kmh
# deg, dms or ddm
coordinates=deg
sky_prn=no

[gnss]
auto_satellite_output=yes
```

Comments go on their own lines.

`/etc/gnss-info.conf` holds the defaults; `~/.config/gnss-info/gnss-info.conf` overrides them.

### Log

The app writes to the journal through APPLaunch: the first sentence and first fix with their times, fix lost and regained, no data and data back, satellite sentences missing and the requests sent, and a summary every minute and on exit. Never the position.

```sh
journalctl --user -u APPLaunch.service | grep gnss-info
```

## Limitations

- The port and baud rate are fixed (`/dev/ttyS0`, 115200).
- No map, no track recording; Trip keeps its numbers only while the app runs.
- Only NMEA. Binary protocols (UBX, CASIC binary) are not read.
- The satellite output request is for CASIC receivers. Others ignore it, and GNSS Info stops after two attempts.
- Altitude and distance are metric only.
- When the Cap was off, the receiver starts cold: it has to find the satellites without any saved data, so the first fix takes about a minute outdoors and may not come at all behind coated window glass. GNSS Info switches the Cap off again on exit if it switched it on, so the next start is cold too.

## Building

The app is C++17 with [LVGL](https://lvgl.io/) 9.5, built with CMake, and started from the [CardputerZero Template](https://github.com/CardputerZero/Template).

### Desktop simulator

Linux needs SDL2, FreeType, libpng, libjpeg, fmt and Ninja (Debian: `libsdl2-dev libfreetype-dev libpng-dev libjpeg-dev libfmt-dev zlib1g-dev ninja-build`).

```sh
cmake --preset linux-x86-64
cmake --build --preset linux-x86-64-dbg
./build/linux-x86-64/Debug/gnss-info
```

It replays `testdata/sample.nmea`. Environment variables choose another source:

| Variable | Use |
|---|---|
| `GNSS_INFO_REPLAY=file.nmea` | replay a recording, one epoch per second |
| `GNSS_INFO_DEVICE=/dev/ttyUSB0` | read a serial port |
| `GNSS_INFO_BAUD=9600` | baud rate for the port |

The tests run with `ctest --test-dir build/linux-x86-64 -C Debug`.

### Device package

The device build needs a Debian 13 host with the arm64 cross compiler, as on the device (GCC 14, glibc 2.41). `tools/Containerfile` describes one:

```sh
podman build -t cp0-builder tools
podman run --rm --userns=keep-id -v "$PWD":/src:Z cp0-builder \
    cmake --workflow --preset cp0-cross-package
```

The package lands in `dist/`. The first configure downloads the CardputerZero sysroot into `.cache/`.

### Tools

| Tool | Purpose |
|---|---|
| `tools/fake_casic_receiver.py` | a receiver on a pseudo terminal that sends only RMC and GGA until it gets `$PCAS03`, to test the satellite output request with `GNSS_INFO_DEVICE` |
| `tools/make_sample_nmea.py` | generates the synthetic `testdata/sample.nmea` |
| `tools/key_codes.py` | prints the key codes of the device keyboard, to map more keys |
| `tools/make_icon.sh` | renders the launcher and store icons from `assets/images/gnss-info.svg` (needs `rsvg-convert` and ImageMagick 7) |

## License

[MIT](LICENSE), © Radim Vančo (FoxKyong). Third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
