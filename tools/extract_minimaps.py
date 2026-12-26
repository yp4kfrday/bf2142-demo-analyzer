#!/usr/bin/env python3
"""
Extract BF2142 minimap textures (Hud/Minimap/ingameMap.dds) from
<game_dir>/mods/bf2142/Levels/*/client.zip into PNG files for replay-viewer.

Uses Pillow (PIL) when available; otherwise uses a built-in pure-Python
DDS (DXT1, DXT3, DXT5, 24-bit RGB/BGR, 32-bit RGBA/BGRA) decoder + PNG encoder
with zero third-party dependencies.

Usage:
    python tools/extract_minimaps.py "<path-to-BF2142>"
    python tools/extract_minimaps.py "<path-to-BF2142>" --out replay-viewer/public/maps
"""

from __future__ import annotations

import argparse
import io
import re
import struct
import sys
import zipfile
import zlib
from pathlib import Path
from typing import Optional, Tuple

try:
    from PIL import Image as PilImage  # type: ignore
except ImportError:
    PilImage = None


TARGET_DDS_REL = "hud/minimap/ingamemap.dds"
MAX_DDS_BYTES = 32 * 1024 * 1024  # 32 MB safety cap against malformed archives
SAFE_MAP_NAME_RE = re.compile(r"^[a-z0-9_-]+$")


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(tag)
    crc = zlib.crc32(payload, crc) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)


def encode_rgba_to_png(width: int, height: int, rgba: bytes | bytearray) -> bytes:
    """Encodes raw RGBA8888 bytes into a valid PNG byte stream."""
    stride = width * 4
    raw_rows = bytearray((stride + 1) * height)
    mv = memoryview(rgba)
    dst_pos = 0
    for y in range(height):
        raw_rows[dst_pos] = 0  # Filter type 0 (None)
        dst_pos += 1
        src_off = y * stride
        raw_rows[dst_pos : dst_pos + stride] = mv[src_off : src_off + stride]
        dst_pos += stride

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw_rows), level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )


def _rgb565_to_rgb888(c: int) -> Tuple[int, int, int]:
    r = (c >> 11) & 0x1F
    g = (c >> 5) & 0x3F
    b = c & 0x1F
    return (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)


def _decode_dxt_blocks(
    pixel_data: bytes, width: int, height: int, fourcc: bytes
) -> bytearray:
    """Decodes DXT1 / DXT3 / DXT5 compressed DDS mip-0 into RGBA8888."""
    blocks_w = max(1, (width + 3) // 4)
    blocks_h = max(1, (height + 3) // 4)
    block_size = 8 if fourcc == b"DXT1" else 16
    need = blocks_w * blocks_h * block_size
    if len(pixel_data) < need:
        raise ValueError(f"Truncated {fourcc.decode()} data ({len(pixel_data)} < {need})")

    out = bytearray(width * height * 4)
    stride = width * 4
    is_dxt1 = fourcc == b"DXT1"
    is_dxt3 = fourcc == b"DXT3"
    is_dxt5 = fourcc == b"DXT5"

    offset = 0
    for by in range(blocks_h):
        py_base = by * 4
        for bx in range(blocks_w):
            px_base = bx * 4

            # Alpha block (DXT3 / DXT5)
            alphas = None
            if is_dxt3:
                a_bits = int.from_bytes(pixel_data[offset : offset + 8], "little")
                alphas = [((a_bits >> (i * 4)) & 0xF) * 17 for i in range(16)]
                c_off = offset + 8
            elif is_dxt5:
                a0 = pixel_data[offset]
                a1 = pixel_data[offset + 1]
                a_lut = [a0, a1, 0, 0, 0, 0, 0, 0]
                if a0 > a1:
                    a_lut[2] = (6 * a0 + 1 * a1) // 7
                    a_lut[3] = (5 * a0 + 2 * a1) // 7
                    a_lut[4] = (4 * a0 + 3 * a1) // 7
                    a_lut[5] = (3 * a0 + 4 * a1) // 7
                    a_lut[6] = (2 * a0 + 5 * a1) // 7
                    a_lut[7] = (1 * a0 + 6 * a1) // 7
                else:
                    a_lut[2] = (4 * a0 + 1 * a1) // 5
                    a_lut[3] = (3 * a0 + 2 * a1) // 5
                    a_lut[4] = (2 * a0 + 3 * a1) // 5
                    a_lut[5] = (1 * a0 + 4 * a1) // 5
                    a_lut[6] = 0
                    a_lut[7] = 255
                a_idx_bits = int.from_bytes(pixel_data[offset + 2 : offset + 8], "little")
                alphas = [a_lut[(a_idx_bits >> (i * 3)) & 7] for i in range(16)]
                c_off = offset + 8
            else:
                c_off = offset

            c0, c1, c_indices = struct.unpack_from("<HHI", pixel_data, c_off)
            r0, g0, b0 = _rgb565_to_rgb888(c0)
            r1, g1, b1 = _rgb565_to_rgb888(c1)

            if (not is_dxt1) or (c0 > c1):
                palette = (
                    (r0, g0, b0, 255),
                    (r1, g1, b1, 255),
                    ((2 * r0 + r1) // 3, (2 * g0 + g1) // 3, (2 * b0 + b1) // 3, 255),
                    ((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3, (b0 + 2 * b1) // 3, 255),
                )
            else:
                palette = (
                    (r0, g0, b0, 255),
                    (r1, g1, b1, 255),
                    ((r0 + r1) // 2, (g0 + g1) // 2, (b0 + b1) // 2, 255),
                    (0, 0, 0, 0),
                )

            for i in range(16):
                y = py_base + (i >> 2)
                x = px_base + (i & 3)
                if x < width and y < height:
                    r, g, b, a = palette[(c_indices >> (i * 2)) & 3]
                    if alphas is not None:
                        a = alphas[i]
                    dst = y * stride + x * 4
                    out[dst] = r
                    out[dst + 1] = g
                    out[dst + 2] = b
                    out[dst + 3] = a

            offset += block_size

    return out


def decode_dds_to_rgba(dds_bytes: bytes) -> Tuple[int, int, str, bytearray]:
    """Pure-Python DDS mip-0 decoder supporting DXT1/3/5 and 24/32-bit RGB(A)."""
    if len(dds_bytes) < 128 or dds_bytes[:4] != b"DDS ":
        raise ValueError("Not a valid DDS file (missing 'DDS ' magic)")

    hdr_size, _flags, height, width = struct.unpack_from("<IIII", dds_bytes, 4)
    if hdr_size != 124 or width == 0 or height == 0:
        raise ValueError(f"Invalid DDS header (hdr_size={hdr_size}, {width}x{height})")

    pf_flags, fourcc, bit_count, r_mask, g_mask, b_mask, a_mask = struct.unpack_from(
        "<I4sIIIII", dds_bytes, 80
    )
    pixel_data = dds_bytes[128:]

    DDPF_ALPHAPIXELS = 0x1
    DDPF_FOURCC = 0x4
    DDPF_RGB = 0x40

    if pf_flags & DDPF_FOURCC:
        if fourcc in (b"DXT1", b"DXT3", b"DXT5"):
            rgba = _decode_dxt_blocks(pixel_data, width, height, fourcc)
            return width, height, fourcc.decode("ascii"), rgba
        raise ValueError(f"Unsupported DDS FourCC: {fourcc!r}")

    if pf_flags & DDPF_RGB:
        if bit_count == 32:
            need = width * height * 4
            if len(pixel_data) < need:
                raise ValueError("Truncated 32-bit DDS data")
            out = bytearray(need)
            has_alpha = bool(pf_flags & DDPF_ALPHAPIXELS) and (a_mask != 0)
            is_bgra = (r_mask == 0x00FF0000 and b_mask == 0x000000FF)
            for i in range(0, need, 4):
                c0, c1, c2, c3 = pixel_data[i], pixel_data[i + 1], pixel_data[i + 2], pixel_data[i + 3]
                if is_bgra:
                    out[i] = c2
                    out[i + 1] = c1
                    out[i + 2] = c0
                else:
                    out[i] = c0
                    out[i + 1] = c1
                    out[i + 2] = c2
                out[i + 3] = c3 if has_alpha else 255
            return width, height, "BGRA32" if is_bgra else "RGBA32", out

        if bit_count == 24:
            need = width * height * 3
            if len(pixel_data) < need:
                raise ValueError("Truncated 24-bit DDS data")
            out = bytearray(width * height * 4)
            is_bgr = (r_mask == 0x00FF0000 and b_mask == 0x000000FF)
            dst = 0
            for i in range(0, need, 3):
                c0, c1, c2 = pixel_data[i], pixel_data[i + 1], pixel_data[i + 2]
                if is_bgr:
                    out[dst] = c2
                    out[dst + 1] = c1
                    out[dst + 2] = c0
                else:
                    out[dst] = c0
                    out[dst + 1] = c1
                    out[dst + 2] = c2
                out[dst + 3] = 255
                dst += 4
            return width, height, "BGR24" if is_bgr else "RGB24", out

    raise ValueError(
        f"Unsupported DDS pixel format (flags=0x{pf_flags:X}, bitCount={bit_count}, masks={r_mask:X}/{g_mask:X}/{b_mask:X})"
    )


def convert_dds_bytes_to_png(dds_bytes: bytes, out_path: Path) -> Tuple[int, int, str]:
    """Converts DDS bytes to PNG using Pillow if available, else pure-Python fallback."""
    if PilImage is not None:
        try:
            with PilImage.open(io.BytesIO(dds_bytes)) as img:
                rgba_img = img.convert("RGBA")
                w, h = rgba_img.size
                rgba_img.save(out_path, format="PNG", optimize=True)
                return w, h, f"PIL/{img.format or 'DDS'}"
        except Exception:
            pass

    w, h, fmt, rgba = decode_dds_to_rgba(dds_bytes)
    png_bytes = encode_rgba_to_png(w, h, rgba)
    out_path.write_bytes(png_bytes)
    return w, h, fmt


def find_dds_in_level(level_dir: Path) -> Optional[Tuple[bytes, str]]:
    """Finds Hud/Minimap/ingameMap.dds in loose level dir or client.zip (case-insensitive)."""
    # 1. Check loose files first
    for p in level_dir.rglob("*"):
        if p.is_file():
            rel = p.relative_to(level_dir).as_posix().lower()
            if rel == TARGET_DDS_REL:
                if p.stat().st_size > MAX_DDS_BYTES:
                    raise ValueError(f"Loose DDS exceeds {MAX_DDS_BYTES} byte limit")
                return p.read_bytes(), "loose"

    # 2. Check client.zip (case-insensitive filename match)
    client_zip: Optional[Path] = None
    for child in level_dir.iterdir():
        if child.is_file() and child.name.lower() == "client.zip":
            client_zip = child
            break

    if client_zip is None:
        return None

    with zipfile.ZipFile(client_zip, "r") as zf:
        for info in zf.infolist():
            raw_parts = info.filename.replace("\\", "/").split("/")
            if ".." in raw_parts:
                continue
            norm = "/".join(part for part in raw_parts if part and part != ".").lower()
            if norm == TARGET_DDS_REL:
                if info.file_size > MAX_DDS_BYTES:
                    raise ValueError(f"Zip entry {info.filename} exceeds {MAX_DDS_BYTES} byte limit")
                return zf.read(info), "client.zip"

    return None


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Extract BF2142 minimaps from mods/bf2142/Levels/*/client.zip to PNGs."
    )
    parser.add_argument(
        "game_dir",
        help="Path to BF2142 game directory (containing mods/bf2142/Levels)",
    )
    parser.add_argument(
        "--out",
        default=str(Path(__file__).resolve().parent.parent / "replay-viewer" / "public" / "maps"),
        help="Output directory for PNG minimaps (default: replay-viewer/public/maps)",
    )
    args = parser.parse_args()

    game_dir = Path(args.game_dir)
    levels_dir = game_dir / "mods" / "bf2142" / "Levels"
    if not levels_dir.is_dir():
        # Case-insensitive fallback for 'levels'
        alt = game_dir / "mods" / "bf2142" / "levels"
        if alt.is_dir():
            levels_dir = alt
        else:
            print(f"ERROR: Levels directory not found at: {levels_dir}", file=sys.stderr)
            return 1

    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    level_dirs = sorted(
        [d for d in levels_dir.iterdir() if d.is_dir()],
        key=lambda p: p.name.lower(),
    )

    extracted = []
    skipped = []
    errors = []

    decoder_name = "Pillow (with pure-Python fallback)" if PilImage is not None else "pure-Python DDS decoder"
    print(f"Scanning {len(level_dirs)} level folder(s) in: {levels_dir}")
    print(f"Output directory: {out_dir}")
    print(f"Decoder: {decoder_name}\n")

    out_dir_resolved = out_dir.resolve()
    for level_dir in level_dirs:
        map_key = level_dir.name.lower()
        if not SAFE_MAP_NAME_RE.match(map_key):
            skipped.append(level_dir.name)
            continue

        found = find_dds_in_level(level_dir)
        if found is None:
            skipped.append(level_dir.name)
            continue

        dds_bytes, source = found
        out_png = (out_dir_resolved / f"{map_key}.png").resolve()
        if out_png.parent != out_dir_resolved:
            skipped.append(level_dir.name)
            continue
        try:
            w, h, fmt = convert_dds_bytes_to_png(dds_bytes, out_png)
            size_kb = out_png.stat().st_size / 1024.0
            extracted.append((map_key, w, h, fmt, source, size_kb))
            print(f"  [OK]   {map_key}.png  ({w}x{h}, {fmt}, {size_kb:.0f} KB, from {source})")
        except Exception as exc:
            errors.append((level_dir.name, str(exc)))
            print(f"  [ERR]  {level_dir.name}: {exc}", file=sys.stderr)

    print("\nSummary:")
    print(f"  Extracted: {len(extracted)}")
    print(f"  Skipped (no ingameMap.dds): {len(skipped)}")
    if skipped:
        print(f"    Skipped folders: {', '.join(skipped)}")
    if errors:
        print(f"  Errors: {len(errors)}")
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
