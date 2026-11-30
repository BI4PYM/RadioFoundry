# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Drive a radio over its debug link: take a screenshot, press keys.

    python tools/remote.py --port COM7 shot out.png
    python tools/remote.py --port COM7 key ok [down ...]
    python tools/remote.py --port COM7 keys "ok 5 ok ctx"     a sequence

The screenshot is the frame buffer as the panel holds it (SCREENSHOT 0x05, the RGB565 form, docs/spec/debuglink.md
3.3); the keys are the debug link's logical actions (KEY 0x06, kind 0, 3.4), so debounce, the gesture engine and the
UI behave as for a real key. Both are what a host test uses to walk the radio without touching it.
"""
import argparse
import struct
import sys
import time

sys.path.insert(0, __file__.rsplit("tools", 1)[0] + "tools/rfoundry")
from rfoundry import debuglink

# hal_input.h's actions, and the gestures the KEY command takes
ACTIONS = {
    "up": 1, "down": 2, "left": 3, "right": 4, "ok": 5, "back": 6, "quick": 7, "ctx": 8,
    "0": 9, "1": 10, "2": 11, "3": 12, "4": 13, "5": 14, "6": 15, "7": 16, "8": 17, "9": 18,
    "ptt": 19, "monitor": 20, "talk": 21, "emergency": 22, "enc": 23,
    "user1": 24, "user2": 25, "user3": 26, "user4": 27,
}
GESTURES = {"press": 0, "long": 1, "repeat": 2, "down": 3, "up": 4}


def lz4_unpack(src, out_len):
    """The LZ4 block format (docs/spec/cps-fast.md 5): literals and matches, the last sequence literals only."""
    out = bytearray()
    i = 0
    while i < len(src):
        token = src[i]
        i += 1
        lit = token >> 4
        if lit == 15:
            while i < len(src):
                b = src[i]; i += 1; lit += b
                if b != 255:
                    break
        out += src[i:i + lit]
        i += lit
        if i >= len(src):
            break
        off = src[i] | (src[i + 1] << 8)
        i += 2
        mlen = token & 0x0F
        if mlen == 15:
            while i < len(src):
                b = src[i]; i += 1; mlen += b
                if b != 255:
                    break
        mlen += 4
        at = len(out) - off
        for k in range(mlen):
            out.append(out[at + k])
    return bytes(out[:out_len])


def shot(link, path):
    """The frame buffer, packed (SCREENSHOT 0x05, format 3), written as a PNG (docs/spec/debuglink.md 3.3)."""
    from PIL import Image

    off = 0
    stream = bytearray()
    meta = None
    while True:
        r = link.request(0x05, struct.pack("<I", off) + bytes([3]))
        if len(r) < 27:
            raise SystemExit("screenshot: short reply (%d bytes)" % len(r))
        # the link's driver hands over the payload after the status byte, so the header starts at 0
        w, h, bpp, fmt = struct.unpack_from("<HHBB", r, 0)
        insets = r[6:10]
        total, chunk_off, frame_bytes = struct.unpack_from("<III", r, 10)
        hdr = 27 + (32 if bpp == 4 else 0)
        if meta is None:
            meta = (w, h, bpp, bytes(r[27:59]) if bpp == 4 else b"", frame_bytes, bytes(insets))
        if len(stream) < total:
            stream.extend(b"\0" * (total - len(stream)))
        stream[chunk_off:chunk_off + len(r) - hdr] = r[hdr:]
        off = chunk_off + len(r) - hdr
        if off >= total:
            break
    w, h, bpp, pal, frame_bytes, insets = meta
    buf = lz4_unpack(bytes(stream), frame_bytes)
    im = Image.new("RGB", (w, h))
    px = im.load()
    cols = []
    if bpp == 4:
        for k in range(16):
            v = pal[2 * k] | (pal[2 * k + 1] << 8)
            r5, g6, b5 = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
            cols.append((r5 * 255 // 31, g6 * 255 // 63, b5 * 255 // 31))
    stride = (w * bpp + 7) // 8
    for y in range(h):
        for x in range(w):
            if bpp == 4:
                b = buf[y * stride + (x >> 1)]
                v = (b >> 4) if (x & 1) == 0 else (b & 0x0F)
                px[x, y] = cols[v]
            else:
                i = 2 * (y * w + x)
                if i + 1 < len(buf):
                    v = buf[i] | (buf[i + 1] << 8)
                    r5, g6, b5 = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
                    px[x, y] = (r5 * 255 // 31, g6 * 255 // 63, b5 * 255 // 31)
    im = im.resize((w * 3, h * 3), Image.NEAREST)
    im.save(path)
    return w, h


def key(link, name, gesture="press"):
    if name in ("enc", "enc+", "enc-"):
        # The up/down rocker is a rotary encoder on this family: the UI sees ACT_ENC_STEP with a direction, and an
        # injected NAV_UP/NAV_DOWN is not the same event (a text field pages its row only on the encoder's step). The
        # input task takes a step only as a GESTURE_DOWN with a direction (core/input/input_task.c)
        step = -1 if name == "enc-" else 1
        link.request(0x06, bytes([0, ACTIONS["enc"], GESTURES["down"]]) + struct.pack("<b", step))
        time.sleep(0.3)
        return
    a = ACTIONS.get(name)
    if a is None:
        raise SystemExit("unknown key %r" % name)
    # Up / Down on a list only move with a repeat (kind 0, gesture REPEAT, one of them); every other key is a held
    # key for 80 ms, which releases cleanly. Mixing them is what kept the input task responsive
    # (docs/spec/debuglink.md 3.4)
    # One shape for every key: hold the key that gives the action for 100 ms, which the engine turns into a press and
    # a release. The REPEAT form left a key held on the radio and the next keys were refused
    link.request(0x06, bytes([3, a]) + struct.pack("<H", 100))
    time.sleep(0.3)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--port", required=True)
    ap.add_argument("cmd", choices=["shot", "key", "keys"])
    ap.add_argument("arg", nargs="+")
    ap.add_argument("--scale", type=int, default=3, help="the PNG's zoom, nearest neighbour")
    a = ap.parse_args()

    link = debuglink.Link(a.port)
    if a.cmd == "shot":
        w, h = shot(link, a.arg[0])
        print("saved %s (%dx%d)" % (a.arg[0], w, h))
    else:
        seq = a.arg if a.cmd == "keys" else [a.arg[0]]
        for k in seq:
            if k in GESTURES:
                continue
            key(link, k)
            time.sleep(0.12)
        print("keys: %s" % " ".join(seq))
    link.close()


if __name__ == "__main__":
    sys.exit(main())
