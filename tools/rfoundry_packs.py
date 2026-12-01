#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Install the CJK resource packs into a radio's data flash (docs/spec/cjk-pack.md 8).

The packs are not part of the image: they live in the data flash, which only the radio can write, so this drives the
debug link's PACK command (docs/spec/debuglink.md 3.31) over the cable. Build them first:

    make BOARD=<board> packs     (its inputs are in build/cjk-inputs: docs/spec/cjk-pack.md 8)

then write them:

    tools/rfoundry_packs.py --port /dev/ttyUSB0 --a build/<board>/pack/pack-a.bin --b build/<board>/pack/pack-b.bin

--port may be left out when one radio running RadioFoundry is on USB: the debug link's 1FC9:0094 is what
rfoundry flash's stub route finds too (rfoundry.stubroute.run), so the same radio is written without naming its port.

The input method's learning table, which the radio wrote and which is in pack B's last sector, survives: it is read
first, written back after pack B, and a table that does not verify is left alone rather than carried over.
"""
import argparse
import os
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "rfoundry"))

from rfoundry import debuglink, packs                     # noqa: E402


def pick_port(given=None):
    """(port, "") or ("", why): the port given, else the only radio running RadioFoundry on USB (1FC9:0094, or a radio
    in network mode), which is the find the flasher's stub route makes. More than one is not guessed between."""
    if given:
        return given, ""
    ports = debuglink.find_ports() or debuglink.find_network_radios()
    if len(ports) == 1:
        return ports[0], ""
    if not ports:
        return "", ("no radio running RadioFoundry found on USB (1FC9:0094): plug it in and switch it on (not its "
                    "bootloader), or give --port PORT")
    return "", "more than one RadioFoundry radio found (%s): give --port" % ", ".join(ports)


def main():
    ap = argparse.ArgumentParser(description="Install the CJK resource packs over the debug link")
    ap.add_argument("--port", help="the debug link's serial port, or udp:HOST:PORT for the bench (default: the only "
                                   "radio running RadioFoundry on USB, 1FC9:0094)")
    ap.add_argument("--a", required=True, help="pack A the generator wrote")
    ap.add_argument("--b", required=True, help="pack B the generator wrote")
    ap.add_argument("--c", help="pack C, the GBK reverse table, when the radio has an area for it")
    ap.add_argument("--check", action="store_true",
                    help="read the packs back and check them, write nothing (after a write that did not report back)")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    say = (lambda m: None) if args.quiet else print
    kept = None
    link = None
    port, why = pick_port(args.port)
    if why:
        print("failed: %s" % why, file=sys.stderr)
        return 1
    if not args.port:
        say("port: %s (the radio on USB)" % port)
    try:
        pack_a = packs.Pack(args.a, "A")
        pack_b = packs.Pack(args.b, "B")
        pack_c = packs.Pack(args.c, "C") if args.c else None
        say("pack A: %d bytes, pack B: %d bytes" % (pack_a.size, pack_b.size))
        try:
            import serial  # noqa: F401  the debug link's transport; a message of its own when it is missing
        except ImportError:
            print("failed: the debug link needs pyserial: python -m pip install pyserial", file=sys.stderr)
            return 1
        try:
            link = debuglink.Link(port)
        except Exception as e:                     # pyserial missing, the port busy: both are "no link"
            print("failed: cannot open %s: %s" % (port, e), file=sys.stderr)
            return 1
        device = packs.DebugLinkDevice(link, log=say)
        say("data flash: pack A at 0x%06X (%d bytes), pack B at 0x%06X (%d bytes)" %
            (device.cjk_addr, device.cjk_size, device.ime_addr, device.ime_size))
        say("reverse table: 0x%06X (%d bytes)" % (device.aux_addr, device.aux_size))
        if args.check:
            packs.verify(device, pack_a, pack_b, device.cjk_addr, device.ime_addr, log=say,
                         pack_c=pack_c, aux_addr=device.aux_addr)
            say("checked: the radio holds these packs")
            return 0
        try:
            kept = packs.install(device, pack_a, pack_b, device.cjk_addr, device.ime_addr,
                                 device.cjk_size, device.ime_size, log=say,
                                 pack_c=pack_c, aux_addr=device.aux_addr, aux_size=device.aux_size)
        except (packs.PackError, debuglink.LinkError) as e:
            # A radio can reset by itself at the end of the last write, and then the read-back that ends an install
            # gets no answer. The bytes are in place by then: reopen the link and check them before calling the
            # write a failure, which would send the operator through eleven minutes of writing again.
            print("verify: no answer after the write (%s)" % e, file=sys.stderr)
            print("verify: reopening %s after 3 s and reading the packs back" % port, file=sys.stderr)
            link.close()
            link = None
            time.sleep(3)
            link = debuglink.Link(port)
            device = packs.DebugLinkDevice(link, log=say)
            packs.verify(device, pack_a, pack_b, device.cjk_addr, device.ime_addr, log=say,
                         pack_c=pack_c, aux_addr=device.aux_addr)
            print("verify: the radio reads the packs back, so the write was fine", file=sys.stderr)
    except packs.PackError as e:
        print("failed: %s" % e, file=sys.stderr)
        return 1
    except debuglink.LinkError as e:
        print("failed: the radio did not answer: %s" % e, file=sys.stderr)
        return 1
    except OSError as e:
        print("failed: cannot open %s: %s" % (port, e), file=sys.stderr)
        return 1
    finally:
        if link is not None:
            link.close()
    if kept is None:
        say("done: the packs verified (the learning table is as the write left it)")
    else:
        say("done: %s" % ("the radio's learning table was kept" if kept else
                          "the radio starts with an empty learning table"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
