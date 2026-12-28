#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fake CASIC (AT6668-like) receiver on a pseudo terminal, for testing GNSS Info
against a receiver whose output was reduced by another app.

Replays NMEA epochs (one per second) from a file but only the sentence types
currently enabled (default: RMC and GGA). Understands $PCAS03 like the CASIC
spec: n>0 enables, 0 disables, an empty field keeps the setting. Prints every
command it receives. Run GNSS Info with GNSS_INFO_DEVICE=<link>.

usage: fake_casic_receiver.py LINK NMEA_FILE [--enabled RMC,GGA] [--ignore-commands]
"""
import argparse
import os
import select
import time
import tty

FIELDS = ["GGA", "GLL", "GSA", "GSV", "RMC", "VTG", "ZDA", "ANT", "DHV", "LPS",
          None, None, "UTC", "GST", None, None, None, "TIM"]


def checksum_ok(line):
    if not line.startswith("$") or "*" not in line:
        return False
    body, cs = line[1:].rsplit("*", 1)
    value = 0
    for ch in body:
        value ^= ord(ch)
    return cs[:2].upper() == f"{value:02X}"


def sentence_type(line):
    address = line[1:].split(",", 1)[0]
    kind = address[2:]
    return "ANT" if kind == "TXT" else kind


def load_epochs(path):
    epochs, current = [], []
    with open(path) as f:
        for raw in f:
            line = raw.strip()
            if not line.startswith("$"):
                continue
            if sentence_type(line) == "RMC" and current:
                epochs.append(current)
                current = []
            current.append(line)
    if current:
        epochs.append(current)
    return epochs


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("link")
    parser.add_argument("nmea")
    parser.add_argument("--enabled", default="RMC,GGA")
    parser.add_argument("--ignore-commands", action="store_true", help="behave like a non-CASIC receiver")
    args = parser.parse_args()

    enabled = set(args.enabled.split(","))
    epochs = load_epochs(args.nmea)
    master, slave = os.openpty()
    tty.setraw(slave)  # no echo of our own output before the app opens the port
    slave_name = os.ttyname(slave)
    if os.path.lexists(args.link):
        os.unlink(args.link)
    os.symlink(slave_name, args.link)
    print(f"fake receiver on {slave_name} -> {args.link}; enabled {sorted(enabled)}", flush=True)

    pending = b""
    index = 0
    next_epoch = time.monotonic()
    try:
        while True:
            timeout = max(0.0, next_epoch - time.monotonic())
            ready, _, _ = select.select([master], [], [], timeout)
            if ready:
                try:
                    pending += os.read(master, 1024)
                except OSError:
                    pending = b""
                while b"\n" in pending:
                    raw, pending = pending.split(b"\n", 1)
                    line = raw.decode(errors="replace").strip()
                    if not line:
                        continue
                    ok = checksum_ok(line)
                    print(f"received {line!r} checksum {'ok' if ok else 'BAD'}", flush=True)
                    if ok and line.startswith("$PCAS03,") and not args.ignore_commands:
                        values = line[1:].rsplit("*", 1)[0].split(",")[1:]
                        for name, value in zip(FIELDS, values):
                            if name is None or value == "":
                                continue
                            (enabled.add if int(value) > 0 else enabled.discard)(name)
                        print(f"enabled now {sorted(enabled)}", flush=True)
                continue
            for line in epochs[index % len(epochs)]:
                if sentence_type(line) in enabled:
                    os.write(master, (line + "\r\n").encode())
            index += 1
            next_epoch += 1.0
    except KeyboardInterrupt:
        pass
    finally:
        os.unlink(args.link)


if __name__ == "__main__":
    main()
