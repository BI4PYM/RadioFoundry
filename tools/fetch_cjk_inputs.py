#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Fetch the CJK packs' inputs, and check the ones already fetched (docs/spec/cjk-pack.md 8).

The generator reads four upstream releases the tree does not carry: GNU Unifont's .hex, Unicode's Unihan readings and
emoji test data, and Twemoji's 72 px PNGs. They are pinned by SHA-256 in tools/cjk_inputs.txt, one line an input:

    kind  name  url  member  sha256

kind is `file` (one download, `member` is `-`), `zip` (one file out of an archive) or `zipdir` (a whole directory out of
one, `member` ending in `/`). `name` is where it lands under the destination. So a release's packs can be rebuilt byte
for byte; a hash left `-` is a file no maintainer has pinned yet, and --verify says so rather than pretending it matches.

    tools/fetch_cjk_inputs.py                 fetch what is missing into build/cjk-inputs
    tools/fetch_cjk_inputs.py --verify         check what is there against the pinned hashes, fetch nothing
    tools/fetch_cjk_inputs.py --record         fetch, then print each hash to pin it (a maintainer's step)
    tools/fetch_cjk_inputs.py --self-test      the fetching, the pinning and the check, on files it makes up
"""
import argparse
import hashlib
import os
import sys
import tempfile
import tarfile
import urllib.request
import zipfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
MANIFEST = os.path.join(ROOT, "tools", "cjk_inputs.txt")
KINDS = ("file", "zip", "zipdir", "tar", "tardir")


def read_manifest(path=None):
    """(kind, name, url, member, sha256) per line; a missing hash is `-`"""
    out = []
    path = MANIFEST if path is None else path
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            parts = line.split()
            if len(parts) != 5 or parts[0] not in KINDS:
                raise SystemExit("%s: %s: kind, name, url, member, hash" % (path, line))
            out.append(tuple(parts))
    return out


def digest(path):
    h = hashlib.sha256()
    if os.path.isdir(path):
        for name in sorted(os.listdir(path)):
            h.update(name.encode())
            h.update(digest(os.path.join(path, name)).encode())
    else:
        with open(path, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
    return h.hexdigest()


def fetch(url, path, tries=3):
    """One download, through a temporary name so a cut connection leaves no half file behind. A large file over a slow
    link is worth three attempts: the proxy behind it drops one now and then"""
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    tmp = path + ".part"
    for attempt in range(tries):
        try:
            with urllib.request.urlopen(url, timeout=300) as r, open(tmp, "wb") as f:
                while True:
                    chunk = r.read(1 << 20)
                    if not chunk:
                        break
                    f.write(chunk)
            os.replace(tmp, path)
            return
        except Exception:
            if os.path.exists(tmp):
                os.remove(tmp)
            if attempt == tries - 1:
                raise


def take(kind, url, member, dest, path):
    """Get one input into path: a file, a member of an archive, or a directory of one"""
    if kind == "file":
        fetch(url, path)
        return
    archive = path + ".zip"
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    fetch(url, archive)
    try:
        _take_from_archive(kind, url, member, path, archive)
    finally:
        os.remove(archive)


def _take_from_archive(kind, url, member, path, archive):
    if kind in ("zip", "zipdir"):
        with zipfile.ZipFile(archive) as z:
            if kind == "zip":
                with z.open(member) as src, open(path, "wb") as dst:
                    dst.write(src.read())
                return
            os.makedirs(path, exist_ok=True)
            for info in z.infolist():
                if info.filename.startswith(member) and not info.is_dir():
                    out = os.path.join(path, os.path.basename(info.filename))
                    with z.open(info) as src, open(out, "wb") as dst:
                        dst.write(src.read())
    else:
        # The same for a tarball: a member, or every file under a directory of it
        with tarfile.open(archive) as t:
            if kind == "tar":
                src = t.extractfile(member)
                if src is None:
                    raise SystemExit("%s: %s is not a file in %s" % (name, member, url))
                with open(path, "wb") as dst:
                    dst.write(src.read())
                return
            os.makedirs(path, exist_ok=True)
            for info in t.getmembers():
                if info.isfile() and info.name.startswith(member):
                    out = os.path.join(path, os.path.basename(info.name))
                    with open(out, "wb") as dst:
                        dst.write(t.extractfile(info).read())
    os.remove(archive)


def run(dest, verify_only=False, record=False):
    entries = read_manifest()
    missing, bad, unpinned = [], [], []
    for kind, name, url, member, want in entries:
        path = os.path.join(dest, name)
        if not os.path.exists(path):
            if verify_only:
                missing.append(name)
                continue
            print("fetching %s" % name)
            try:
                take(kind, url, member, dest, path)
            except Exception as e:
                bad.append("%s: %s" % (name, e))
                continue
        got = digest(path)
        if want == "-":
            if record:
                print("pin %s %s" % (name, got))
            else:
                unpinned.append(name)
        elif got != want:
            bad.append("%s: %s, pinned %s" % (name, got, want))
    failed = bool(missing or bad)
    for m in missing:
        print("missing: %s" % m, file=sys.stderr)
    for b in bad:
        print("does not match: %s" % b, file=sys.stderr)
    if not failed:
        if unpinned:
            print("not pinned yet: %s (a maintainer's --record fills tools/cjk_inputs.txt)" % ", ".join(unpinned))
        else:
            print("inputs: %d, all pinned and accounted for" % len(entries))
    return 1 if failed else 0


def self_test():
    ok = True

    def check(cond, what):
        nonlocal ok
        if not cond:
            print("FAIL %s" % what, file=sys.stderr)
            ok = False

    with tempfile.TemporaryDirectory() as d:
        src = os.path.join(d, "src")
        os.makedirs(src)
        with open(os.path.join(src, "one.bin"), "wb") as f:
            f.write(b"the packs' inputs\n")
        want = digest(os.path.join(src, "one.bin"))
        url = "file://" + os.path.join(src, "one.bin").replace(os.sep, "/")

        # An archive with two members and a directory to take out of it
        with zipfile.ZipFile(os.path.join(src, "a.zip"), "w") as z:
            z.writestr("readings.txt", b"kMandarin\n")
            z.writestr("72x72/1f600.png", b"\x89PNG")
            z.writestr("72x72/1f601.png", b"\x89PNG2")
        zurl = "file://" + os.path.join(src, "a.zip").replace(os.sep, "/")

        manifest = os.path.join(d, "inputs.txt")
        with open(manifest, "w", encoding="utf-8") as f:
            f.write("file one.bin %s - -\n" % url)
        out = os.path.join(d, "out")
        global MANIFEST
        real, MANIFEST = MANIFEST, manifest
        try:
            check(run(out) == 0, "an unpinned input is fetched and not a failure")
            check(digest(os.path.join(out, "one.bin")) == want, "and it is the source's bytes")

            with open(manifest, "w", encoding="utf-8") as f:
                f.write("file one.bin %s - %s\n" % (url, want))
            check(run(out, verify_only=True) == 0, "a pinned match passes")

            with open(os.path.join(out, "one.bin"), "ab") as f:
                f.write(b"x")
            check(run(out, verify_only=True) == 1, "a tampered file fails")
            os.remove(os.path.join(out, "one.bin"))
            check(run(out, verify_only=True) == 1, "a missing file fails")
            check(run(out) == 0 and digest(os.path.join(out, "one.bin")) == want, "and fetching restores it")

            # A member, then a directory, out of one archive
            with open(manifest, "w", encoding="utf-8") as f:
                f.write("zip readings.txt %s readings.txt -\n" % zurl)
                f.write("zipdir emoji %s 72x72/ -\n" % zurl)
            check(run(out) == 0, "an archive's member and its directory come out")
            check(open(os.path.join(out, "readings.txt"), "rb").read() == b"kMandarin\n", "the member's bytes")
            pngs = sorted(os.listdir(os.path.join(out, "emoji")))
            check(pngs == ["1f600.png", "1f601.png"], "and the directory's files: %s" % pngs)
        finally:
            MANIFEST = real
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description="Fetch and check the CJK packs' inputs")
    ap.add_argument("--dest", default=os.path.join(ROOT, "build", "cjk-inputs"),
                    help="where the inputs go (default build/cjk-inputs)")
    ap.add_argument("--verify", action="store_true", help="check what is there against the pinned hashes, fetch nothing")
    ap.add_argument("--record", action="store_true", help="print the hash of each input, to pin it")
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    return run(args.dest, verify_only=args.verify, record=args.record)


if __name__ == "__main__":
    sys.exit(main())
