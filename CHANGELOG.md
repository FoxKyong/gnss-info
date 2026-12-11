# Changelog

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
