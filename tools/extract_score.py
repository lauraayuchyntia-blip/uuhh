#!/usr/bin/env python3
"""
Varmintz Director 8.5.1 Score (VWSC), Stage (DRCF), and Labels (VWLB) Extractor.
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


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: extract_score.py <varmintz-installed.zip> <output_dir>")
        return 1

    zip_path = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    out_dir.joinpath("generated").mkdir(parents=True, exist_ok=True)

    summary = {"stage_width": 640, "stage_height": 480, "vwsc_bytes": 0, "labels": [], "mcsl_bytes": 0}
    with zipfile.ZipFile(zip_path) as zf:
        chunks = parse_afterburner(zf.read("Varmintz/components/varmintz.dcr"))
        for _cid, (tag, b) in sorted(chunks.items()):
            if tag == "VWSC":
                summary["vwsc_bytes"] = len(b)
                summary["vwsc_header_type"] = struct.unpack_from(">i", b, 4)[0] if len(b) >= 8 else 0
            elif tag == "MCsL":
                summary["mcsl_bytes"] = len(b)
            elif tag == "VWLB" and len(b) >= 2:
                cnt = struct.unpack_from(">H", b, 0)[0]
                text_base = 2 + (cnt + 1) * 4
                for i in range(cnt):
                    frame_num, label_off = struct.unpack_from(">HH", b, 2 + i * 4)
                    _, next_off = struct.unpack_from(">HH", b, 2 + (i + 1) * 4)
                    label = b[text_base + label_off : text_base + next_off].decode("latin1", "replace")
                    summary["labels"].append({"frame": frame_num, "label": label})

    out_path = out_dir / "generated" / "score_manifest.json"
    out_path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"Score manifest saved: vwsc={summary['vwsc_bytes']}B, labels={summary['labels']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
