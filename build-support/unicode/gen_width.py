#!/usr/bin/env python3
"""Generate src/core/unicode_width_table.h from the Unicode Character Database.

Usage:
    python3 -I build-support/unicode/gen_width.py <ucd-dir> > src/core/unicode_width_table.h

<ucd-dir> holds four files of the pinned version, at these paths:
    EastAsianWidth.txt
    extracted/DerivedGeneralCategory.txt
    PropList.txt
    emoji/emoji-data.txt

Run by hand, never by make. Standard library only. The rules are those of
docs/superpowers/specs/2026-12-05-wide-characters-design.md section 6.3.
"""
import hashlib
import os
import re
import sys

UNICODE_VERSION = "16.0.0"
MAX_CP = 0x10FFFF
FAST_PATH = 0x300  # below this every codepoint is width 1 and is left out

INPUTS = [
    "EastAsianWidth.txt",
    "extracted/DerivedGeneralCategory.txt",
    "PropList.txt",
    "emoji/emoji-data.txt",
]
# emoji-data.txt carries no version in its first line; its header names the
# Emoji Version instead (checked in read()). The other three name the Unicode one.
EMOJI_VERSION = "16.0"
VERSIONED = {"EastAsianWidth.txt", "extracted/DerivedGeneralCategory.txt", "PropList.txt"}

RANGE_RE = re.compile(r"^\s*([0-9A-Fa-f]+)(?:\.\.([0-9A-Fa-f]+))?\s*;\s*([A-Za-z_]+)")
MISSING_RE = re.compile(r"^#\s*@missing:\s*([0-9A-Fa-f]+)\.\.([0-9A-Fa-f]+)\s*;\s*([A-Za-z_]+)")


def fail(msg):
    sys.stderr.write("gen_width: " + msg + "\n")
    sys.exit(1)


def read(ucd, name):
    path = os.path.join(ucd, name)
    try:
        with open(path, "rb") as f:
            raw = f.read()
    except OSError as e:
        fail("cannot read %s: %s" % (path, e))
    text = raw.decode("utf-8")
    if name in VERSIONED:
        first = text.split("\n", 1)[0].strip()
        want = "-%s.txt" % UNICODE_VERSION
        if not first.startswith("#") or not first.endswith(want):
            fail("%s: first line %r does not name version %s" % (name, first, UNICODE_VERSION))
    if name == "emoji/emoji-data.txt":
        m = re.search(r"^# Used with Emoji Version (\S+)", text, re.M)
        if not m or m.group(1) != EMOJI_VERSION:
            fail("%s: header does not say 'Used with Emoji Version %s' (found %s)"
                 % (name, EMOJI_VERSION, m.group(1) if m else "none"))
    return raw, text


def parse_property(text):
    """Return (missing, explicit): lists of (lo, hi, value) in file order."""
    missing, explicit = [], []
    for line in text.split("\n"):
        m = MISSING_RE.match(line)
        if m:
            missing.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
            continue
        line = line.split("#", 1)[0]
        m = RANGE_RE.match(line)
        if m:
            lo = int(m.group(1), 16)
            hi = int(m.group(2), 16) if m.group(2) else lo
            explicit.append((lo, hi, m.group(3)))
    return missing, explicit


def fill(missing, explicit):
    """Per-codepoint value: @missing defaults first, explicit lines over them."""
    vals = [None] * (MAX_CP + 1)
    for lo, hi, v in missing + explicit:
        for cp in range(lo, hi + 1):
            vals[cp] = v
    return vals


def ranges_of(pred):
    out = []
    lo = None
    for cp in range(MAX_CP + 2):
        on = cp <= MAX_CP and pred(cp)
        if on and lo is None:
            lo = cp
        elif not on and lo is not None:
            out.append((lo, cp - 1))
            lo = None
    return out


def main():
    if len(sys.argv) != 2:
        fail("usage: gen_width.py <ucd-dir>")
    ucd = sys.argv[1]
    raws, texts = {}, {}
    for name in INPUTS:
        raws[name], texts[name] = read(ucd, name)

    eaw = fill(*parse_property(texts["EastAsianWidth.txt"]))
    gc = fill(*parse_property(texts["extracted/DerivedGeneralCategory.txt"]))
    _, props = parse_property(texts["PropList.txt"])
    _, emoji = parse_property(texts["emoji/emoji-data.txt"])

    pcm = set()
    for lo, hi, v in props:
        if v == "Prepended_Concatenation_Mark":
            pcm.update(range(lo, hi + 1))
    if not pcm:
        fail("PropList.txt lists no Prepended_Concatenation_Mark")
    emoji_pres = set()
    for lo, hi, v in emoji:
        if v == "Emoji_Presentation":
            emoji_pres.update(range(lo, hi + 1))
    if not emoji_pres:
        fail("emoji-data.txt lists no Emoji_Presentation")

    def zero(cp):
        if cp == 0xAD or cp in pcm:
            return False
        return (gc[cp] in ("Mn", "Me", "Cf")
                or 0x1160 <= cp <= 0x11FF or 0xD7B0 <= cp <= 0xD7FF)

    def wide(cp):
        return eaw[cp] in ("W", "F") and not zero(cp)

    bad = sorted(cp for cp in emoji_pres
                 if not 0x1F1E6 <= cp <= 0x1F1FF and not wide(cp))
    if bad:
        fail("Emoji_Presentation codepoints that are not wide: "
             + " ".join("U+%04X" % cp for cp in bad))

    def tail(pred):
        return [(lo, hi) for lo, hi in ranges_of(pred) if hi >= FAST_PATH]

    def clip(rs):
        return [(max(lo, FAST_PATH), hi) for lo, hi in rs]

    zr = clip(tail(zero))
    wr = clip(tail(wide))
    if not zr or not wr:
        fail("a generated table would be empty (zero-width %d, wide %d ranges)" % (len(zr), len(wr)))

    out = []
    out.append("/* Generated by build-support/unicode/gen_width.py from Unicode %s. Do not edit.\n" % UNICODE_VERSION)
    out.append(" * Included by unicode_width.c only.\n")
    for name in INPUTS:
        out.append(" * SHA-256 %s  %s\n" % (hashlib.sha256(raws[name]).hexdigest(), name))
    out.append(" */\n")
    out.append("#define UC_WIDTH_UNICODE_VERSION \"%s\"\n\n" % UNICODE_VERSION)
    for ident, rs in (("UC_ZERO_WIDTH", zr), ("UC_WIDE", wr)):
        out.append("static const UcRange %s[] = {\n" % ident)
        for lo, hi in rs:
            out.append("    {0x%04X, 0x%04X},\n" % (lo, hi))
        out.append("};\n\n")
    sys.stdout.write("".join(out).rstrip("\n") + "\n")


main()
