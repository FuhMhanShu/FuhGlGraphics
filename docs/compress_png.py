#!/usr/bin/env python3
"""Re-compress the checked-in doc screenshots.

The C++ screenshot writer (examples/screenshot/png_writer.hpp) already writes compressed
PNGs (adaptive filters + LZ77/Huffman). This script squeezes them further before they are
checked in:

* default (lossless): same pixels, opaque images stored as RGB. With Pillow the PNG is
  re-encoded with `optimize=True`; without it a pure-Python encoder (per-row None/Sub/Up
  filtering + zlib level 9) is used. Byte-identical pixels, so the CI perceptual diff
  (docs/screenshot_diff.py) is unaffected.
* `--lossy` (needs Pillow): 256-colour palette with Floyd-Steinberg dithering for images
  that are *only* illustrations (typically 3-4x smaller than lossless, PSNR ~39-45 dB).
  Every CI reference image — a file whose name the docs-screenshots job of
  .github/workflows/ci.yml renders into docs/images/ci/ — stays lossless automatically,
  so the PSNR gate keeps comparing against exact pixels. A palette is only kept when it
  saves at least 25 %.

    python3 docs/compress_png.py docs/images                   # lossless, one directory
    python3 docs/compress_png.py --lossy -r docs/images        # recursive, palette where allowed
    python3 docs/compress_png.py docs/images/g17_bloom_on.png  # single files

Exit code 0 on success, 1 on any decode/encode error.
"""

import io
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from screenshot_diff import read_png_rgba  # noqa: E402


def _chunk(ctype, data):
    return struct.pack(">I", len(data)) + ctype + data + struct.pack(">I", zlib.crc32(ctype + data) & 0xFFFFFFFF)


def write_png_rgba(path, w, h, rgba, level=9):
    """Encodes 8-bit RGBA with per-row best-of-{None,Sub,Up} filtering + zlib level."""
    stride = w * 4
    raw = bytearray()
    prev = bytearray(stride)
    for y in range(h):
        row = rgba[y * stride : (y + 1) * stride]
        best = None
        best_cost = None
        for ftype in (0, 1, 2):
            f = bytearray(stride)
            cost = 0
            if ftype == 0:
                f[:] = row
            elif ftype == 1:  # Sub
                for i in range(stride):
                    left = row[i - 4] if i >= 4 else 0
                    v = (row[i] - left) & 255
                    f[i] = v
                    cost += v if v < 128 else 256 - v
            else:  # Up
                for i in range(stride):
                    v = (row[i] - prev[i]) & 255
                    f[i] = v
                    cost += v if v < 128 else 256 - v
            if best is None or cost < best_cost:
                best = f
                best_cost = cost
                best_type = ftype
        raw.append(best_type)
        raw += best
        prev = row
    comp = zlib.compress(bytes(raw), level)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)  # 8-bit RGBA
    png = b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", comp) + _chunk(b"IEND", b"")
    with open(path, "wb") as fh:
        fh.write(png)
    return len(png)


ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class _CiReferences:
    """Names (and --prefix stems) the CI docs-screenshots job renders into docs/images/ci/.

    Most steps write `--out docs/images/ci/<name>.png`; multi-shot examples write
    `--prefix docs/images/ci/<stem>` and produce `<stem>_*.png`, which are references too.
    """

    def __init__(self, names, stems):
        self.names, self.stems = names, stems

    def __contains__(self, name):
        return name in self.names or any(name.startswith(s + "_") for s in self.stems)


def ci_reference_names():
    """Names of the PNGs the CI docs-screenshots job compares against docs/images/."""
    try:
        with open(os.path.join(ROOT, ".github", "workflows", "ci.yml"), encoding="utf-8") as fh:
            text = fh.read()
    except OSError:
        return _CiReferences(set(), set())
    names = set(re.findall(r"docs/images/ci/([\w.-]+\.png)", text))
    stems = {m for m in re.findall(r"docs/images/ci/([\w-]+)(?![\w./-])", text) if m != "manual"}
    return _CiReferences(names, stems)


def _pil_encode(im, **kw):
    buf = io.BytesIO()
    im.save(buf, format="PNG", optimize=True, **kw)
    return buf.getvalue()


def compress_file_pil(path, lossy, protected):
    from PIL import Image

    before = os.path.getsize(path)
    im = Image.open(path)
    im.load()
    w, h = im.size
    if im.mode not in ("RGB", "RGBA", "P", "L"):
        im = im.convert("RGBA")
    if im.mode == "RGBA" and im.getextrema()[3][0] == 255:
        im = im.convert("RGB")  # fully opaque: drop the alpha channel
    candidates = [_pil_encode(im)]
    kind = "lossless"
    if lossy and os.path.basename(path) not in protected and im.mode in ("RGB", "RGBA"):
        q = im.convert("RGB").quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.FLOYDSTEINBERG)
        pal = _pil_encode(q)
        if len(pal) < 0.75 * len(candidates[0]):
            candidates = [pal]
            kind = "palette"
    data = min(candidates, key=len)
    if len(data) >= before:
        return before, before, w, h, "kept"
    with open(path, "wb") as fh:
        fh.write(data)
    return before, len(data), w, h, kind


def compress_file(path):
    before = os.path.getsize(path)
    w, h, px = read_png_rgba(path)
    after = write_png_rgba(path, w, h, px)
    # verify: decode again and compare pixels byte-for-byte
    w2, h2, px2 = read_png_rgba(path)
    assert (w2, h2) == (w, h) and bytes(px2) == bytes(px), f"{path}: pixel mismatch after re-encode"
    return before, after, w, h


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("-")]
    lossy = "--lossy" in argv
    recursive = "-r" in argv or "--recursive" in argv
    if not args:
        print(__doc__)
        return 1
    try:
        import PIL  # noqa: F401
        have_pil = True
    except ImportError:
        have_pil = False
        if lossy:
            print("--lossy needs Pillow (pip install pillow); falling back to lossless")
    protected = ci_reference_names()
    paths = []
    for a in args:
        if os.path.isdir(a):
            if recursive:
                for d, _dirs, files in os.walk(a):
                    if os.path.basename(d) == "ci":
                        continue  # CI render output, not references
                    paths += sorted(os.path.join(d, f) for f in files if f.endswith(".png"))
            else:
                paths += sorted(os.path.join(a, f) for f in os.listdir(a) if f.endswith(".png"))
        else:
            paths.append(a)
    total_before = total_after = 0
    for p in paths:
        if have_pil:
            before, after, w, h, kind = compress_file_pil(p, lossy, protected)
        else:
            before, after, w, h = compress_file(p)
            kind = "lossless"
        total_before += before
        total_after += after
        print(f"{p}: {w}x{h}  {before/1e6:.2f} MB -> {after/1e6:.2f} MB  ({100.0*after/max(before,1):.1f}%, {kind})")
    print(f"TOTAL: {total_before/1e6:.1f} MB -> {total_after/1e6:.1f} MB "
          f"({100.0*total_after/max(total_before,1):.1f}%) over {len(paths)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
