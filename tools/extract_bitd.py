#!/usr/bin/env python3
"""
Varmintz Director 8.5.1 BITD + ALFA Sprite Extractor.

Decodes 1/8/16/32-bit Director PackBits RLE BITD bitmaps and optional ALFA
alpha masks into RGBA PNG files and emits generated/sprites_manifest.json.
"""
from __future__ import annotations

import json
import struct
import sys
import zipfile
import zlib
from pathlib import Path


def read_varint(data: bytes, pos: int) -> tuple[int, int]:
    val = 0
    while pos < len(data):
        b = data[pos]
        pos += 1
        val = (val << 7) | (b & 0x7F)
        if not (b & 0x80):
            break
    return val, pos


def parse_afterburner(data: bytes) -> dict[int, tuple[str, bytes]]:
    pos = 12
    abmp: dict[int, tuple[str, int, int, int, int]] = {}
    ils_off = None
    while pos + 4 <= len(data):
        tag = data[pos : pos + 4][::-1]
        pos += 4
        if tag == b"FGEI":
            _, pos = read_varint(data, pos)
            ils_off = pos
            break
        clen, pos = read_varint(data, pos)
        body = data[pos : pos + clen]
        pos += clen
        if tag == b"ABMP":
            vp = 0
            _, vp = read_varint(body, vp)
            _, vp = read_varint(body, vp)
            dec = zlib.decompress(body[vp:])
            dp = 0
            _, dp = read_varint(dec, dp)
            _, dp = read_varint(dec, dp)
            cnt, dp = read_varint(dec, dp)
            for _ in range(cnt):
                cid, dp = read_varint(dec, dp)
                off, dp = read_varint(dec, dp)
                cs, dp = read_varint(dec, dp)
                ul, dp = read_varint(dec, dp)
                ct, dp = read_varint(dec, dp)
                ctag = dec[dp : dp + 4][::-1].decode("latin1", "replace")
                dp += 4
                abmp[cid] = (ctag, off, cs, ul, ct)
    chunks: dict[int, tuple[str, bytes]] = {}
    if ils_off is None:
        return chunks
    for cid, (ctag, off, cs, ul, _ct) in abmp.items():
        if ctag == "ILS ":
            raw = data[ils_off + off : ils_off + off + cs]
            ils = zlib.decompress(raw) if cs != ul else raw
            ip = 0
            while ip < len(ils):
                rcid, ip = read_varint(ils, ip)
                if rcid in abmp:
                    rt, _ro, _rcs, ru, _rct = abmp[rcid]
                    chunks[rcid] = (rt, ils[ip : ip + ru])
                    ip += ru
                else:
                    break
    for cid, (ctag, off, cs, ul, ct) in abmp.items():
        if cid not in chunks and ctag != "ILS " and off != 0 and cs > 0:
            raw = data[ils_off + off : ils_off + off + cs]
            try:
                dec = zlib.decompress(raw) if (ct == 0 and cs != ul) else raw
            except zlib.error:
                dec = raw
            chunks[cid] = (ctag, dec)
    return chunks


def decode_packbits(src: bytes, expected_len: int) -> bytes:
    if len(src) >= expected_len:
        return src[:expected_len]
    out = bytearray()
    i = 0
    n = len(src)
    while i < n and len(out) < expected_len:
        hdr = struct.unpack_from("b", src, i)[0]
        i += 1
        if hdr >= 0:
            cnt = hdr + 1
            out.extend(src[i : i + cnt])
            i += cnt
        elif hdr > -128:
            cnt = 1 - hdr
            if i < n:
                out.extend(bytes([src[i]]) * cnt)
                i += 1
    if len(out) < expected_len:
        out.extend(b"\x00" * (expected_len - len(out)))
    return bytes(out[:expected_len])


def mac_system_palette() -> list[tuple[int, int, int]]:
    """Standard 256-color Mac System palette (6x6x6 cube + ramp)."""
    pal: list[tuple[int, int, int]] = []
    for r in (0xFF, 0xCC, 0x99, 0x66, 0x33, 0x00):
        for g in (0xFF, 0xCC, 0x99, 0x66, 0x33, 0x00):
            for b in (0xFF, 0xCC, 0x99, 0x66, 0x33, 0x00):
                pal.append((r, g, b))
    # Fill remaining 40 slots with grayscale ramps
    steps = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    for ch in range(4):
        for v in steps:
            if ch == 0:
                pal.append((v, 0, 0))
            elif ch == 1:
                pal.append((0, v, 0))
            elif ch == 2:
                pal.append((0, 0, v))
            else:
                pal.append((v, v, v))
    pal[0] = (255, 255, 255)
    pal[255] = (0, 0, 0)
    return pal[:256]


MAC_PAL = mac_system_palette()


def write_png_rgba(path: Path, w: int, h: int, rgba: bytes) -> None:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    raw_rows = bytearray()
    stride = w * 4
    for y in range(h):
        raw_rows.append(0)  # filter type None
        raw_rows.extend(rgba[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw_rows), 6)) + chunk(b"IEND", b"")
    path.write_bytes(png)


def decode_bitmap_to_rgba(bitd: bytes, w: int, h: int, pitch: int, depth: int, alfa: bytes | None) -> bytes:
    rgba = bytearray(w * h * 4)
    if depth == 8:
        raw = decode_packbits(bitd, pitch * h)
        amap = decode_packbits(alfa, w * h) if alfa else None
        for y in range(h):
            row = raw[y * pitch : y * pitch + w]
            for x in range(w):
                idx = row[x]
                r, g, b = MAC_PAL[idx]
                # Index 0 is white background/colorkey unless ALFA mask overrides
                a = amap[y * w + x] if amap else (0 if idx == 0 else 255)
                o = (y * w + x) * 4
                rgba[o : o + 4] = bytes((r, g, b, a))
    elif depth == 32:
        raw = decode_packbits(bitd, w * h * 4)
        for i in range(w * h):
            a, r, g, b = raw[i * 4 : i * 4 + 4]
            rgba[i * 4 : i * 4 + 4] = bytes((r, g, b, a if a else 255))
    elif depth == 16:
        raw = decode_packbits(bitd, pitch * h)
        for y in range(h):
            for x in range(w):
                if y * pitch + x * 2 + 2 <= len(raw):
                    px = struct.unpack_from(">H", raw, y * pitch + x * 2)[0]
                    r = ((px >> 10) & 0x1F) * 255 // 31
                    g = ((px >> 5) & 0x1F) * 255 // 31
                    b = (px & 0x1F) * 255 // 31
                    o = (y * w + x) * 4
                    rgba[o : o + 4] = bytes((r, g, b, 255))
    elif depth == 1:
        raw = decode_packbits(bitd, pitch * h)
        for y in range(h):
            for x in range(w):
                byte = raw[y * pitch + (x >> 3)]
                bit = (byte >> (7 - (x & 7))) & 1
                v = 0 if bit else 255
                o = (y * w + x) * 4
                rgba[o : o + 4] = bytes((v, v, v, 255))
    return bytes(rgba)


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: extract_bitd.py <varmintz-installed.zip> <output_dir>")
        return 1

    zip_path = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    sprites_root = out_dir / "generated" / "sprites"
    sprites_root.mkdir(parents=True, exist_ok=True)

    target_ccts = [
        "rac-art.cct",
        "rac-enem.cct",
        "rac-obst.cct",
        "rac-paths.cct",
        "rac-plat.cct",
        "rac-bonus.cct",
    ]
    manifest: dict = {"archives": {}, "total_sprites": 0}

    with zipfile.ZipFile(zip_path) as zf:
        for fn in sorted(zf.namelist()):
            short = Path(fn).name
            if short not in target_ccts:
                continue
            chunks = parse_afterburner(zf.read(fn))
            keys = [b for _, (t, b) in chunks.items() if t == "KEY*"]
            if not keys:
                continue
            key = keys[0]
            klen = struct.unpack_from("<I", key, 8)[0]

            bitd_map: dict[int, int] = {}
            alfa_map: dict[int, int] = {}
            for i in range(klen):
                off = 12 + i * 12
                if off + 12 > len(key):
                    break
                sec_id, cast_id, tag_raw = struct.unpack_from("<II4s", key, off)
                tag = tag_raw[::-1].decode("latin1", "replace")
                if tag == "BITD":
                    bitd_map[cast_id] = sec_id
                elif tag == "ALFA":
                    alfa_map[cast_id] = sec_id

            sub = sprites_root / short.replace(".cct", "")
            sub.mkdir(parents=True, exist_ok=True)
            items = []

            for cast_id, sec_id in sorted(bitd_map.items()):
                if cast_id not in chunks or sec_id not in chunks:
                    continue
                cbuf = chunks[cast_id][1]
                if len(cbuf) < 12:
                    continue
                info_len = struct.unpack_from(">I", cbuf, 4)[0]
                spec_len = struct.unpack_from(">I", cbuf, 8)[0]
                spec = cbuf[12 + info_len : 12 + info_len + spec_len]
                if len(spec) < 24:
                    continue
                pitch = struct.unpack_from(">H", spec, 0)[0] & 0x3FFF
                top, left, bottom, right = struct.unpack_from(">hhhh", spec, 2)
                w, h = right - left, bottom - top
                depth = struct.unpack_from(">H", spec, 22)[0]
                if w <= 0 or h <= 0 or w > 2048 or h > 2048 or pitch <= 0:
                    continue

                bitd = chunks[sec_id][1]
                alfa = chunks[alfa_map[cast_id]][1] if (cast_id in alfa_map and alfa_map[cast_id] in chunks) else None
                rgba = decode_bitmap_to_rgba(bitd, w, h, pitch, depth, alfa)
                out_png = sub / f"cast_{cast_id}.png"
                write_png_rgba(out_png, w, h, rgba)
                items.append(
                    {
                        "cast_id": cast_id,
                        "width": w,
                        "height": h,
                        "depth": depth,
                        "has_alfa": alfa is not None,
                        "file": str(out_png.relative_to(out_dir)),
                    }
                )

            manifest["archives"][short] = items
            manifest["total_sprites"] += len(items)
            print(f"{short:14s}: extracted {len(items):3d} PNG sprites")

    (out_dir / "generated" / "sprites_manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(f"TOTAL extracted sprites: {manifest['total_sprites']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
