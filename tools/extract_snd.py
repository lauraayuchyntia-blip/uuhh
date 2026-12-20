#!/usr/bin/env python3
"""
Varmintz Director 8.5.1 Mac 'snd ' Audio Extractor.

Parses classic Macintosh snd resource format 1 and format 2 chunks from
rac-snd.cct into standard PCM WAV files and emits generated/sounds_manifest.json.
"""
from __future__ import annotations

import json
import struct
import sys
import wave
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


def parse_mac_snd(buf: bytes) -> tuple[int, int, int, bytes] | None:
    """Returns (sample_rate, channels, sample_width_bytes, pcm_bytes)."""
    if len(buf) < 36:
        return None
    fmt = struct.unpack_from(">H", buf, 0)[0]
    if fmt == 2:
        cmd_count = struct.unpack_from(">H", buf, 4)[0]
        cmd_pos = 6
    elif fmt == 1:
        num_mods = struct.unpack_from(">H", buf, 2)[0]
        cmd_pos = 4 + num_mods * 6
        if cmd_pos + 2 > len(buf):
            return None
        cmd_count = struct.unpack_from(">H", buf, cmd_pos)[0]
        cmd_pos += 2
    else:
        return None

    data_off = None
    for _ in range(cmd_count):
        if cmd_pos + 8 > len(buf):
            break
        cmd, _param1, param2 = struct.unpack_from(">HHI", buf, cmd_pos)
        cmd_pos += 8
        # bufferCmd (0x0051 / 0x8051) or soundCmd (0x0050 / 0x8050)
        if (cmd & 0x7FFF) in (0x0050, 0x0051):
            data_off = param2
            break

    if data_off is None or data_off + 22 > len(buf):
        return None

    # SoundHeader
    length_or_ch = struct.unpack_from(">I", buf, data_off + 4)[0]
    sr_fixed = struct.unpack_from(">I", buf, data_off + 8)[0]
    sample_rate = max(8000, min(96000, sr_fixed >> 16))
    encode = buf[data_off + 20]

    if encode == 0x00:
        # Standard uncompressed 8-bit unsigned PCM
        pcm_start = data_off + 22
        pcm_len = min(length_or_ch, len(buf) - pcm_start)
        return sample_rate, 1, 1, buf[pcm_start : pcm_start + pcm_len]
    if encode == 0xFF and data_off + 64 <= len(buf):
        # Extended SoundHeader (may be 8-bit or 16-bit signed BE PCM)
        channels = max(1, min(2, length_or_ch))
        num_frames = struct.unpack_from(">I", buf, data_off + 22)[0]
        sample_size = struct.unpack_from(">H", buf, data_off + 48)[0]
        width = 2 if sample_size == 16 else 1
        pcm_start = data_off + 64
        expected = num_frames * channels * width
        raw = buf[pcm_start : pcm_start + min(expected, len(buf) - pcm_start)]
        if width == 2:
            # Convert big-endian signed 16-bit to little-endian signed 16-bit for WAV
            samples = len(raw) // 2
            raw_le = bytearray(samples * 2)
            for i in range(samples):
                raw_le[i * 2] = raw[i * 2 + 1]
                raw_le[i * 2 + 1] = raw[i * 2]
            return sample_rate, channels, 2, bytes(raw_le)
        return sample_rate, channels, 1, raw
    return None


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: extract_snd.py <varmintz-installed.zip> <output_dir>")
        return 1

    zip_path = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    snd_dir = out_dir / "generated" / "sounds"
    snd_dir.mkdir(parents=True, exist_ok=True)

    manifest = {"sounds": [], "total_decoded": 0, "total_skipped": 0}
    with zipfile.ZipFile(zip_path) as zf:
        chunks = parse_afterburner(zf.read("Varmintz/components/rac-snd.cct"))
        for cid, (tag, buf) in sorted(chunks.items()):
            if tag != "snd ":
                continue
            parsed = parse_mac_snd(buf)
            if parsed is None:
                manifest["total_skipped"] += 1
                continue
            sr, ch, width, pcm = parsed
            wav_path = snd_dir / f"snd_{cid}.wav"
            with wave.open(str(wav_path), "wb") as wf:
                wf.setnchannels(ch)
                wf.setsampwidth(width)
                wf.setframerate(sr)
                wf.writeframes(pcm)
            manifest["sounds"].append(
                {
                    "chunk_id": cid,
                    "sample_rate": sr,
                    "channels": ch,
                    "bits": width * 8,
                    "bytes": len(pcm),
                    "file": str(wav_path.relative_to(out_dir)),
                }
            )
            manifest["total_decoded"] += 1

    (out_dir / "generated" / "sounds_manifest.json").write_text(
        json.dumps(manifest, indent=2), encoding="utf-8"
    )
    print(
        f"Decoded {manifest['total_decoded']} WAV clips "
        f"(skipped {manifest['total_skipped']})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
