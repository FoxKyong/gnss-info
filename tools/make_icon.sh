#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Renders the app icon from assets/images/gnss-info.svg (a satellite sending
# to the ground) with rsvg-convert, then writes the launcher icons (100 and
# 80 px, with the launcher's padding) and the 256 px store icon with
# ImageMagick 7.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

rsvg-convert -w 480 -h 480 assets/images/gnss-info.svg -o "$tmp/icon400.png"

# 8-bit RGBA only (ImageMagick 7 may write 16-bit otherwise). APPLaunch up to
# at least 0.6.111 corrupts its heap on 16-bit PNGs and crashes at every start
# (CardputerZero/launcher#268, fixed in PR #280, not released as of 2026-12-11);
# upstream LVGL rejects 16-bit PNGs (lvgl#9882), and the display is RGB565.
PNG_OPTS=(-depth 8 -define png:bit-depth=8 -define png:color-type=6 -strip -define png:exclude-chunk=date,time)
magick "$tmp/icon400.png" -resize 86x86 -background none -gravity center -extent 100x100 "${PNG_OPTS[@]}" assets/images/gnss-info_100.png
cp assets/images/gnss-info_100.png assets/images/gnss-info.png
magick "$tmp/icon400.png" -resize 69x69 -background none -gravity center -extent 80x80 "${PNG_OPTS[@]}" assets/images/gnss-info_80.png
magick "$tmp/icon400.png" -resize 240x240 -background none -gravity center -extent 256x256 "${PNG_OPTS[@]}" docs/images/icon.png
