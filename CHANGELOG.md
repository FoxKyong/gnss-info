# Changelog

## 1.3.0 (2026-12-28)

- New Map page: an offline vector map around you from PMTiles files in `~/maps` ([ivaldimaps](https://github.com/FoxKyong/ivaldimaps) makes them), with streets, buildings, places with symbols, and contours and marked trails when the map has them; your way, position and course, fourteen zoom levels, a light and a dark look. Enter opens a list of layers to switch off or on, `F`, `X`, `Z` and `C` move the map and Esc returns to you.
- The Map page shows the estimated accuracy as a number and as a ring around you.
- The part of your way that is recorded as a GPX track is red on the Track and Map pages.
- The line of your way no longer starts with a jump: while you stand, its start moves to better fixes, fixes worse than about 15 m add nothing, and drift while standing is not drawn. GPX tracks are recorded as before.
- The licence is now GPL-3.0-or-later. Versions up to 1.2.0 stay under MIT. The package carries the notices of all bundled components.

## 1.2.0 (2026-12-26)

- New Track page: a sketch of your way since the start or the last Trip reset, north up, with the start, your position and course, a scale bar and seven zoom steps. Drawn also without recording; no map behind it.
- New Compass page on devices with the BMM150 magnetometer: heading of the top edge, true (WMM2025 at your position) or magnetic, corrected for tilt, with a calibration that is kept, and a warning when iron or a magnet disturbs it.
- Other receivers: Settings > Receiver chooses the Cap, the Grove port (UART) or a USB serial port; `receiver=/dev/...` in the config file names any other port. The Grove port's 5 V and UART mode are switched when needed and restored on exit.
- Settings > Baud rate: a fixed rate, or Auto, which finds the rate by listening and starts with the last one that worked (the Cap keeps 115200).
- The Cap is switched on again when another app switches its power off while GNSS Info runs. Errant Map 0.3.4 does that five minutes after it was closed; until now GNSS Info stayed without data.
- "GNSS PORT IN USE" when another app keeps the port for itself, instead of asking whether the Cap is attached.
- Help on the Trip page fits the screen; the last lines ran over the key hints.
- "NO NMEA IN THE DATA" when bytes arrive but no sentence can be read, instead of an endless "no fix".
- The Settings page can be used while there is no data; the notice no longer covers it. While a "no data" notice is shown, `6`, Enter or Esc hides it and `7` opens Settings at the Receiver row.
- NavIC is always listed on the Sky and Systems pages and in the Signal filter, like the other systems. The Cap's receiver does not track it; some other receivers do.
- Dual band receivers: hexadecimal signal ids (BeiDou B2I and others) are read, and SBAS L5 has a name. The number of used satellites is right also when the receiver counts signals instead (it could exceed the satellites in view), and BeiDou B2a of Locosys receivers has its name.
- Receivers other than the Cap may send satellite data every few seconds: it counts as missing after 12 seconds, not 5.

## 1.1.1 (2026-12-20)

- SBAS is listed on the Sky and Systems pages also with no SBAS satellite in view, like the other systems; the Signal filter has an SBAS step.
- The journal's "first fix" line named the fix and the used satellites from the second before the fix (for example "first fix NO FIX after 5.1 s, used 0/14"); the time was right. It now waits until the whole second has arrived.
- The journal no longer calls a start with the Cap switched on a cold start with no satellite data: once the receiver had a fix 5 s after the Cap had been off for 28 minutes. It now says only that the Cap was off and switched on.
- Signal page: "No satellites in view" (for example a system filter with nothing in view) is one line instead of wrapping over three.
- Checked on the device: three first fix lines in a row read 3D with 6–7 used satellites; on a 15-minute walk the course behaved as in 1.1.0 (about 4.6° per second, never shown while standing).

## 1.1.0 (2026-12-18)

- GPX track recording: `7` on the Trip page starts and stops it; a red dot in the status bar while it runs. A point every second while moving, every 30 s while standing, a new segment after a gap of more than 5 s. Files in `~/.local/share/gnss-info/tracks/`, valid GPX after every write (every 10 s).
- The journal says whether the receiver started cold (GNSS Info switched the Cap on) or the Cap was already powered, also in the first fix line.
- A notice when MeshZero's radio (`meshtasticd`) is running: it reads the same port and switches the receiver to position sentences only.
- Steadier course: averaged over the last seconds (up to 5 s when walking, newer seconds count more) and shown only while moving, the same on Overview, Dashboard and the sky plots. Overview no longer shows a random course when standing. Tested on two walks: the shown course changes about 4–5° per second instead of 10–12°.
- Optional raw NMEA file next to each GPX track (Settings > Track files: `GPX + NMEA`, `record_nmea=yes`), to replay a walk in the simulator. The desktop tool `gnss-info_course_replay` compares the receiver's course with the smoothed one in such a file.
- The main loop sleeps until the next LVGL timer is due, as in the updated CardputerZero template.

## 1.0.0 (2026-12-11)

First public release.

- Twelve pages: Overview, Dashboard, Sky, Signal, Systems, Fix, Coords, Time, Trip, History, NMEA and Settings.
- GPS, GLONASS, Galileo, BeiDou and QZSS on every page that lists systems; SBAS when present.
- Coordinates in eight formats: DEG, DMS, DDM, UTM, MGRS, Maidenhead locator, Plus Code and geohash.
- Help for every page on fn + `H`.
- Settings saved in `~/.config/gnss-info/gnss-info.conf`, on top of the defaults in `/etc/gnss-info.conf`: theme, start page (including the last page used), speed unit, coordinate format, PRN labels, automatic satellite output.
- Clear messages when the port cannot be opened, when no data arrives, and when the receiver sends no satellite sentences.
- When a CASIC receiver (AT6668) sends position sentences only, GNSS Info asks it to send GSA and GSV again with `$PCAS03`, without saving anything in the receiver. Tested on the Cap LoRa-1262, also after MeshZero had switched the receiver to RMC and GGA.
- The Cap's 5 V supply is switched on when needed, and off again on exit only if GNSS Info switched it on.
- Journal log: first sentence and first fix with their times, fix lost and regained, data gaps, satellite output requests, and a summary with memory use every minute.
- Arrow keys and Enter on the Settings page, as recommended for the CardputerZero keyboard.
- About 3 % of one CPU core and 11 MiB of memory on the CardputerZero (measured on the device).
