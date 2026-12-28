# GNSS Info

Status of the GNSS receiver on the M5Stack CardputerZero, in the Cap LoRa-1262, on the Grove port or on USB: position, satellites, signal strength, fix quality, time, trip, a sketch of your way, an offline map, a compass and raw NMEA, on fifteen pages (fourteen without a magnetometer). Records GPX tracks.

**Shows what the receiver reports. Writes to it only to turn its satellite sentences back on, and never saves anything in it.**

<p>
  <img src="docs/images/overview.png" width="320" alt="Overview: position, DOP, satellites per system and a small sky plot">
  <img src="docs/images/dashboard.png" width="320" alt="Dashboard: speed, course, altitude, satellites, HDOP and fix in large tiles">
  <img src="docs/images/sky.png" width="320" alt="Sky plot with PRN numbers and a table of used and visible satellites per system">
  <img src="docs/images/signal.png" width="320" alt="C/N0 bars for every satellite, coloured by system, with the mean of used satellites">
</p>

Screenshots from the desktop build, which replays a synthetic recording (`testdata/sample.nmea`). Map data in the pictures: © OpenStreetMap contributors, Protomaps, © Mapterhorn.

## Why

The Cap LoRa-1262 has a multi-constellation receiver (AT6668 in an ATGM336H module) that tracks GPS, GLONASS, Galileo, BeiDou, QZSS and SBAS. Most apps use it for a position and nothing else. GNSS Info shows everything the receiver says about itself: which satellites it sees and uses, how strong each signal is, how good the geometry is, how long the first fix took, and the raw sentences.

It also explains what is wrong when something is: no data on the port, a port that cannot be opened, or a receiver that another app has told to stop sending satellite data.

## Devices

| Device | Tested |
|---|---|
| M5Stack CardputerZero with Cap LoRa-1262 (AT6668, ATGM336H) | Debian 13, APPLaunch 0.6.111 |

Without any setting the app reads NMEA 0183 from the Cap. Receivers on the Grove port or on USB are chosen in Settings, see [Other receivers](#other-receivers). The automatic satellite output request only applies to CASIC receivers (AT6558, AT6668).

## What it does

Keys `4` and `5` switch pages; `6` and `7` do what the key bar above them says.

| Page | Shows | `6` | `7` |
|---|---|---|---|
| **Overview** | position, altitude, speed, course, date and time, DOP, satellites per system, small sky plot | coordinate format | PRN labels |
| **Dashboard** | speed (with trip maximum), course, altitude, satellites, HDOP, fix and its age, in large tiles | speed unit | |
| **Sky** | sky plot (used, tracked, not heard) and used/visible per system with mean C/N0 | PRN labels | |
| **Signal** | C/N0 of every satellite as bars, with the mean of the used ones | filter: all, used, GPS, GLO, GAL, BDS, QZSS, NavIC, SBAS | sort: system, C/N0, elevation |
| **Systems** | per system: visible, tracked, used, mean and maximum C/N0, signals (L1 C/A, E1 B/C, B1I …) | mean of all or used | |
| **Fix** | fix type, quality, mode, status, satellites, time to first fix, fix age, DGPS, PDOP/HDOP/VDOP with a rating, altitudes and geoid separation, accuracy from GST | | |
| **Coords** | the position as DEG, DMS, DDM, UTM, MGRS, Maidenhead locator, Plus Code and geohash | | |
| **Time** | UTC and local time, day of year, ISO week, GPS week and time of week, Unix time, GPS−UTC, offset of the system clock | | |
| **Trip** | distance, moving and elapsed time, average and maximum speed, ascent and descent, altitude range, distance and bearing to start, GPX track state | reset (press twice) | record a GPX track, or stop |
| **Track** | sketch of your way since the start or the last Trip reset (the recorded part in red), north up, with a scale bar; distance, way back to the start, speed | zoom (whole way, 100 m to 5 km around you) | record a GPX track |
| **Map** | offline vector map around you with your way since the start or the last Trip reset, position and course, scale bar; see [Map](#map) | zoom in | zoom out |
| **Compass** | heading of the top edge of the device, true or magnetic, with a turning rose, declination, field strength and tilt; the GNSS course as a green dot. Only on a CardputerZero with the BMM150 magnetometer | true or magnetic north | calibrate |
| **History** | the last 15 minutes as a graph: satellites, C/N0 or HDOP, with a fix strip | value | 2, 5 or 15 min |
| **NMEA** | raw sentences, coloured by talker, with counters and errors | pause | all, wrapped, without satellite sentences, statistics |
| **Settings** | theme, start page, units, coordinate format, PRN labels, receiver and baud rate, satellite output, track files; version, port and config file | next row | change |

<p>
  <img src="docs/images/systems.png" width="320" alt="Systems page">
  <img src="docs/images/fix.png" width="320" alt="Fix page">
  <img src="docs/images/coords.png" width="320" alt="Coordinates in eight formats">
  <img src="docs/images/time.png" width="320" alt="Time page">
  <img src="docs/images/trip.png" width="320" alt="Trip page recording a GPX track">
  <img src="docs/images/track.png" width="320" alt="Track page: a sketch of the way with a scale bar">
  <img src="docs/images/map.png" width="320" alt="Map page: contours, marked trails, summit names and the position">
  <img src="docs/images/compass.png" width="320" alt="Compass page: heading, declination and field strength">
  <img src="docs/images/history.png" width="320" alt="History graph of satellites over two minutes">
  <img src="docs/images/nmea.png" width="320" alt="Raw NMEA sentences">
  <img src="docs/images/settings.png" width="320" alt="Settings page">
</p>

The course on Overview, Dashboard and the sky plots is averaged over the last seconds (up to 5 s when walking, 1 s from 25 km/h) and shown only while moving: from 2.5 km/h, hidden again below 1.5 km/h. The receiver's own course jumps by several degrees every second at walking speed.

The status bar shows the fix, satellites used/visible, the battery and the time on every page, and a red dot while a track is recorded. The light theme (`8`) looks like this:

<p>
  <img src="docs/images/dashboard-light.png" width="320" alt="Dashboard in the light theme">
  <img src="docs/images/sky-light.png" width="320" alt="Sky page in the light theme">
  <img src="docs/images/map-light.png" width="320" alt="Map page in the light theme">
</p>

### Map

The app comes without maps. [ivaldimaps](https://github.com/FoxKyong/ivaldimaps) makes them on your computer for a region, a country or a rectangle, for example:

```sh
ivaldi regions czech                                   # names of regions
ivaldi build --region liberecky -o liberecky.pmtiles   # with contour lines and marked trails
ssh pi@DEVICE mkdir -p maps
scp liberecky.pmtiles pi@DEVICE:maps/
```

A region takes about 50 to 100 MB, all of Czechia 1.3 GB. Copy the map files (`*.pmtiles`) to `~/maps` on the device and open the Map page again; with several files it takes the smallest one that covers the place shown. No network is needed or used.

Maps from elsewhere work, too, when they have the right format: one [PMTiles](https://docs.protomaps.com/pmtiles/) v3 file with vector tiles in the layers of the [Protomaps basemap](https://docs.protomaps.com/basemaps/layers). The more detailed the file, the more there is to see: tiles up to zoom 15 hold the most, those up to zoom 14 lack many street names, bus stops and smaller places. Two more layers are drawn when the file has them: `contours` (`ele`, and `idx` = 1 for the main ones) and `hiking` (marked trails, `color`; `n` and `i` when several marks share a way). Maps made of pictures (PNG, JPG, WebP) are refused.

What is shown depends on the zoom, from towns and main roads to street names, bus stops, restaurants and guideposts. Enter opens a list of layers to switch off or on: contour lines, marked trails, street names, buildings and four groups of places. The choice is kept.

<p>
  <img src="docs/images/map-layers.png" width="320" alt="List of map layers to switch on and off">
</p>

The violet line is your way since the start or the last Trip reset, also without recording; the part recorded as a GPX track is red with a white edge. The number in the upper left corner and the blue ring around you (when it is larger than the marker) are the estimated accuracy: from GST if the receiver sends it, otherwise a rough guess of 5 m times HDOP (3 m with DGPS). About two of three positions are inside it in the open; next to walls and indoors the error can be larger. Fixes worse than about 15 m add nothing to the line.

The map follows your position, north is up. `F` and `X` (up, down) start moving it, then `Z` and `C` move it left and right, too; a cross marks the middle and the upper left corner says how far and in which direction it is from you. Esc returns to your position. While the map only follows, `Z` and `C` change pages as everywhere else.

The credits of the map data are shown for a few seconds after opening the page and in its help (`fn` + `H`).

### Compass

Some CardputerZero units have a magnetometer (BMM150), others do not; without it there is no Compass page. Calibrate it once: press `7` and turn the device slowly in all directions until it says "Calibrated". Do it with the Cap attached if you use it that way, because its screws and electronics shift the reading, and again after attaching or removing a module. Until then, and near iron or magnets, the heading is shown in orange: do not rely on it.

True north comes from the World Magnetic Model (WMM2025) at your position, so it needs one fix after the start; magnetic north works without. The sensors are read only while the page is open.

### What it changes

- **The receiver.** Only when data arrives but no satellite sentences (GSV) for 5 seconds. Some apps switch the receiver to position sentences only; the Sky, Signal and Systems pages would then stay empty. Seen with MeshZero 0.3.0: its Meshtastic radio sets the receiver to RMC and GGA when it starts, and the receiver keeps that after MeshZero closes, because the Cap stays powered. GNSS Info sends `$PCAS03,,,1,1,,,,,,,,,,,,,,*02`, which turns GSA and GSV on and leaves every other sentence as it was. It is not saved in the receiver (no `$PCAS00`), so it lasts until the receiver loses power. Two attempts, at most six per run, so it never keeps fighting another app. Every step is shown and logged. `auto_satellite_output=no` turns it off; then the app never writes to the port.
- **Power for the receiver.** The app switches the Cap's 5 V supply (`ext_5v_out`) on if it is off, and off again on exit only if it switched it on. If another app switches it off while GNSS Info runs (Errant Map does so five minutes after it was closed), it switches it on again. With the receiver set to Grove it does the same with the Grove port (`grove_5v_out`) instead, and switches that port to UART (`grove_fun`) if it was I2C, back again on exit. With USB or a path it switches nothing.
- **Its own settings**, in `~/.config/gnss-info/gnss-info.conf`, and only when you change one or `Auto` finds another baud rate. Screenshots (`fn` + `J`) go to `~/Pictures/Screenshots/`, GPX tracks (and the raw NMEA, if enabled) to `~/.local/share/gnss-info/tracks/`, the compass calibration to `~/.config/gnss-info/compass-calibration.conf`. Nothing else is written.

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
| `F`, `X`, fn + `F`/`X` (up, down), Enter | move and change on the Settings page; move the map and choose its layers, see [Map](#map) |
| `8` | dark or light theme |
| fn + `H` | help for the page: what it shows and what its keys do; any key closes it |
| Esc | back to Overview; on Overview it shows how to exit |
| Esc, held | exit |
| fn + `J` | screenshot |

### When something is missing

| Message | Meaning |
|---|---|
| **NO GNSS DATA** | the port is open but nothing arrives. Is the Cap attached? Is another app using the port? (Two programs reading the same serial port each get only part of the sentences.) |
| **CANNOT OPEN GNSS PORT** | the port of the chosen receiver cannot be opened, or no USB serial port is there; the message says why |
| **NO NMEA IN THE DATA** | bytes arrive but no readable NMEA sentence: usually the wrong baud rate (see [Other receivers](#other-receivers)), or the port is not a GNSS receiver |
| **NO SATELLITE DATA** | position works but the receiver sends no GSV. GNSS Info asks it to send them again (see above) and shows how that went |
| `SAT 26/?` in the status bar | the same: satellites used are known, visible ones are not |
| **Meshtastic radio is running** | MeshZero's radio (`meshtasticd`) runs, for example with its background mode on or a phone connected. It reads the same port and switches the receiver to position sentences only when it starts. GNSS Info checks for it every 5 seconds and names it in the messages above |

The first three cover the page: `6`, Enter or Esc hides the message until something changes, `7` opens Settings at the Receiver row.

A first fix after a long time off takes a few minutes under open sky; indoors it may not come at all. The Fix page shows the time to first fix, or how long it has been trying.

### Recording a track

On the Trip page, `7` starts a GPX track and `7` again stops it; closing the app stops it too. While it records, the status bar shows a red dot on every page and the Trip page counts the points.

- A point every second while moving faster than 2 km/h, one every 30 seconds while standing. Only fixes with HDOP up to 10, as for Trip.
- A gap of more than 5 seconds without a fix starts a new segment, so map apps do not draw a straight line across it.
- Each point has the position, altitude (not for 2D fixes), GNSS time in UTC, fix type, satellites used and HDOP, VDOP and PDOP. The files are GPX 1.1 and open in OsmAnd, Mapy.com, GPXSee, Garmin BaseCamp and the like.
- Files go to `~/.local/share/gnss-info/tracks/`, one per recording, named after the start time in UTC (`2026-12-18_093015.gpx`). Only your user can read them. Copy them with `scp`.
- Points are written to the card every 10 seconds, and the file is complete GPX after each write: if the battery runs out, you lose at most the last 10 seconds.

An hour of walking is about 3,600 points, roughly 650 kB.

**Raw NMEA next to the track.** Settings > Track files > `GPX + NMEA` also saves every line the receiver sends, unchanged, into a `.nmea` file with the same name (`2026-12-18_093015.nmea`). It applies from the next recording and is written together with the GPX every 10 seconds. The AT6668 sends about 1 kB per second, so an hour is about 3.7 MB, roughly six times the GPX. The file plays back in the simulator (`GNSS_INFO_REPLAY=2026-12-18_093015.nmea`), and the desktop build's `gnss-info_course_replay FILE.nmea` compares the receiver's course with the smoothed one (`--csv` for one line per second; it never prints the position). Like the GPX, the file holds your positions: only your user can read it.

### Other receivers

Settings > **Receiver** chooses where the receiver is:

| Receiver | Port | Power |
|---|---|---|
| **Cap** (default) | `/dev/ttyS0` | the Cap's 5 V, switched on when needed |
| **Grove** | `/dev/ttyS0`, Grove port in UART mode | the Grove port's 5 V, switched on when needed |
| **USB** | the first USB serial port: `/dev/ttyACM*`, then `/dev/ttyUSB*` | from USB |

`receiver=/dev/...` in the config file names any other serial port; Settings then offers it, too.

**Baud rate** is `Auto` by default. The Cap uses 115200. For the others GNSS Info listens at the usual rates (9600, 38400, 115200, then the rest) until a sentence with a correct checksum arrives; it sends nothing for this. It takes about 2 seconds per rate; the rate found last is remembered (`last_baud`) and tried first. A fixed rate can be chosen instead.

- A change takes effect 1.5 seconds after the last key press, so stepping past a choice does not switch any power. Trip and a running track go on with the new receiver.
- The Cap and the Grove port share one UART. Do not run two receivers on them at the same time: they garble each other. The Cap LoRa-1262 may stay attached while the Grove port is used, as long as its 5 V supply is off. Attach Cap and Grove modules with the device switched off.
- USB needs the USB switch on the side of the device set to USB Hub. A USB receiver may be plugged in later or come back; GNSS Info looks for it every 2 seconds. With more than one USB serial device it takes the first, which may not be the receiver: name the port in the config file then.
- Receivers that send satellite data (GSV) only every few seconds are fine: except for the Cap, GNSS Info waits 12 seconds instead of 5 before it says that satellite data is missing.
- The receiver must send NMEA. Every receiver that does should work, but only these have been tested on the device so far: the Cap LoRa-1262, on the Grove port the M5Stack Unit GPS SMA (U190), and over USB the Locosys LU23030-V2 (L1 and L5, NavIC) and LS23030-G.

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
# cap, grove, usb or the path of a serial port
receiver=cap
# auto or 4800 to 921600
baud=auto
auto_satellite_output=yes
record_nmea=no

[map]
# layers switched off on the Map page, e.g. contours,shops
hidden=
```

Comments go on their own lines.

`/etc/gnss-info.conf` holds the defaults; `~/.config/gnss-info/gnss-info.conf` overrides them.

### Log

The app writes to the journal through APPLaunch: whether the Cap was already powered or GNSS Info switched it on, the first sentence and first fix with their times, a Meshtastic radio starting or stopping, fix lost and regained, no data and data back, satellite sentences missing and the requests sent, and a summary every minute and on exit. Never the position.

```sh
journalctl --user -u APPLaunch.service | grep gnss-info
```

## Limitations

- The Track page draws only your own way, the Map page needs a map file. Trip and that sketch last only while the app runs; saved GPX files cannot be viewed or deleted in the app. The sketch keeps up to 2,000 points: after 6 km or more it gets coarser, but keeps its start.
- Only NMEA. Binary protocols (UBX, CASIC binary) are not read.
- The satellite output request is for CASIC receivers. Others ignore it, and GNSS Info stops after two attempts.
- Altitude and distance are metric only.
- When the Cap was off, the first fix often takes a minute or more outdoors (1 to 3 minutes on our walks) and may not come at all behind coated window glass. Once it came after 5 s although the Cap had been off for 28 minutes, so the receiver can keep some satellite data without the Cap's power; for how long is not known. GNSS Info switches the Cap off again on exit if it switched it on.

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
| `GNSS_INFO_REPLAY=file.nmea` | replay a recording, one epoch per second; empty (`GNSS_INFO_REPLAY=`) uses the receiver from the settings, as on the device |
| `GNSS_INFO_DEVICE=/dev/ttyUSB0` | read a serial port |
| `GNSS_INFO_BAUD=9600` | baud rate for the port, or `auto` |
| `GNSS_INFO_MAPS=directory` | map files for the Map page instead of `~/maps` |
| `GNSS_INFO_POWER_PATH=file` | file that stands in for the Cap's 5 V switch (`0` or `1`); empty turns power control off |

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
| `tools/course_replay.cpp` | `gnss-info_course_replay` in the desktop build: the receiver's course and the smoothed one in a recorded `.nmea` file, to tune the smoothing |
| `tools/make_icon.sh` | renders the launcher and store icons from `assets/images/gnss-info.svg` (needs `rsvg-convert` and ImageMagick 7) |

## License

[GPL-3.0-or-later](LICENSE), © Radim Vančo (FoxKyong). Whoever passes GNSS Info on, changed or not, passes on its source under the same terms. Versions up to 1.2.0 were published under the MIT licence and stay under it.

The application skeleton comes from the [CardputerZero Template](https://github.com/CardputerZero/Template) by M5Stack under the [MIT licence](LICENSES/CardputerZero-Template-MIT.txt); the header of each file says what applies to it. Other third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

Contributions are welcome under the same licence: by sending one, you license it under GPL-3.0-or-later.
