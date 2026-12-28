# Third-party software

GNSS Info's own code is under the [GNU General Public License, version 3 or later](LICENSE). The device program also contains, or uses at run time, the projects below under their own licences. Read each project's licence for its full terms.

## Built into the device program

| Component | Version | Licence | Source |
|---|---|---|---|
| CardputerZero Template (application skeleton: startup, display and input drivers, toast, screenshots) | 2026 | MIT | <https://github.com/CardputerZero/Template> |
| LVGL | 9.5.0 | MIT | <https://github.com/lvgl/lvgl> |
| {fmt} | 10.1.1 | MIT | <https://github.com/fmtlib/fmt> |
| World Magnetic Model coefficients (NOAA/NCEI and British Geological Survey) | WMM2025 | public domain | <https://www.ncei.noaa.gov/products/world-magnetic-model> |

LVGL is fetched at the tag pinned in `CMakeLists.txt`, {fmt} at the tag in the same file when the CardputerZero sysroot lacks it. Of LVGL's bundled third-party code the build enables:

| Component in LVGL | Licence |
|---|---|
| TJpgDec (JPEG decoder), `src/libs/tjpgd` | ChaN's free licence (no restriction on use; keep the copyright notice in source) |
| TLSF memory allocator, `src/stdlib/builtin` | BSD-3-Clause |
| printf, `src/stdlib/builtin` | MIT |
| Montserrat font (built-in fallback fonts) | SIL Open Font License 1.1 |
| Font Awesome symbols in the built-in fonts | SIL Open Font License 1.1 |

LVGL's `COPYRIGHTS.md` and `scripts/built_in_font/font_license/` list them with their licence files.

## Used from the system at run time

The package depends on these Debian packages and does not contain them:

| Component | Debian package | Licence |
|---|---|---|
| FreeType | `libfreetype6` | FreeType License (FTL) or GPL-2.0-or-later |
| libpng | `libpng16-16` | libpng license |
| libjpeg-turbo | `libjpeg62-turbo` | IJG, BSD-3-Clause and Zlib |
| zlib | `zlib1g` | Zlib |
| GNU C Library | `libc6` | LGPL-2.1-or-later |
| GCC runtime libraries | `libstdc++6`, `libgcc-s1` | GPL-3.0-or-later with the GCC Runtime Library Exception |
| Noto Sans CJK fonts (the interface font) | `fonts-noto-cjk` | SIL Open Font License 1.1 |
| DejaVu Sans font (names on the map) | `fonts-dejavu-core` | Bitstream Vera Fonts license, with public domain changes |
| DejaVu Sans Mono font (NMEA page) | `fonts-dejavu-mono` | Bitstream Vera Fonts license, with public domain changes |

## Desktop build only

The desktop simulator also uses SDL2 (Zlib licence), from the system or vcpkg. It is not part of the device package.
