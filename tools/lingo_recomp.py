#!/usr/bin/env python3
"""
Varmintz Director 8.5.1 Static Asset & Lingo Bytecode Extractor / C++ Codegen.

Parses Afterburner XFIR/ABMP/FGEI (.dcr/.cct) archives directly without touching
or bypassing any Windows Xtras (e.g. ValidateKeyXtra.x32). Generates:
  - generated/lingo_symbols.h     (symbol table enum + string array)
  - generated/varmintz_bytecode.h (embedded script handler metadata & raw bytecode)
  - generated/manifest.json       (chunk inventory across all .dcr/.cct archives)
"""
from __future__ import annotations

import json
import os
import re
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


def parse_afterburner(data: bytes) -> tuple[dict[int, tuple], dict[int, tuple[str, bytes]]]:
    if len(data) < 12 or data[:4] != b"XFIR":
        raise ValueError("Not an XFIR Afterburner archive")

    pos = 12
    abmp: dict[int, tuple[str, int, int, int, int]] = {}
    ils_offset = None

    while pos + 4 <= len(data):
        tag = data[pos : pos + 4][::-1]
        pos += 4
        if tag == b"FGEI":
            _, pos = read_varint(data, pos)
            ils_offset = pos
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
            count, dp = read_varint(dec, dp)
            for _ in range(count):
                cid, dp = read_varint(dec, dp)
                off, dp = read_varint(dec, dp)
                ulen, dp = read_varint(dec, dp)
                clen2, dp = read_varint(dec, dp)
                ctype, dp = read_varint(dec, dp)
                ctag = dec[dp : dp + 4][::-1].decode("latin1", "replace")
                dp += 4
                abmp[cid] = (ctag, off, ulen, clen2, ctype)

    ils_chunks: dict[int, tuple[str, bytes]] = {}
    if ils_offset is None:
        return abmp, ils_chunks

    for cid, (ctag, off, ulen, clen2, _ctype) in abmp.items():
        if ctag == "ILS ":
            raw = data[ils_offset + off : ils_offset + off + ulen]
            try:
                ils_data = zlib.decompress(raw) if ulen != clen2 else raw
            except zlib.error:
                ils_data = raw
            ip = 0
            while ip < len(ils_data):
                rcid, ip = read_varint(ils_data, ip)
                if rcid in abmp:
                    rt, _ro, _ru, rc, _rty = abmp[rcid]
                    ils_chunks[rcid] = (rt, ils_data[ip : ip + rc])
                    ip += rc
                else:
                    break
    return abmp, ils_chunks


def parse_lnam(buf: bytes) -> list[str]:
    if len(buf) < 20:
        return []
    count = struct.unpack_from(">H", buf, 18)[0]
    pos = 20
    names: list[str] = []
    for _ in range(count):
        if pos >= len(buf):
            break
        slen = buf[pos]
        pos += 1
        names.append(buf[pos : pos + slen].decode("latin1", "replace"))
        pos += slen
    return names


def parse_lscr_handlers(buf: bytes, symbols: list[str]) -> list[dict]:
    if len(buf) < 92:
        return []
    handler_count = struct.unpack_from(">H", buf, 0x48)[0]
    handlers_off = struct.unpack_from(">I", buf, 0x4A)[0]
    handlers = []
    for i in range(handler_count):
        hp = handlers_off + i * 42
        if hp + 42 > len(buf):
            break
        name_id = struct.unpack_from(">H", buf, hp)[0]
        code_len = struct.unpack_from(">I", buf, hp + 4)[0]
        code_off = struct.unpack_from(">I", buf, hp + 8)[0]
        name = symbols[name_id] if name_id < len(symbols) else f"sym_{name_id}"
        code = b""
        if 0 < code_len < len(buf) and code_off + code_len <= len(buf):
            code = buf[code_off : code_off + code_len]
        handlers.append(
            {
                "name_id": name_id,
                "name": name,
                "code_len": len(code),
                "code_off": code_off,
                "bytecode": code,
            }
        )
    return handlers


def c_escape(s: str) -> str:
    out = []
    for ch in s:
        o = ord(ch)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif 32 <= o < 127:
            out.append(ch)
        else:
            out.append(f"\\x{o:02x}")
    return "".join(out)


def safe_ident(s: str, idx: int) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9_]", "_", s)
    if not cleaned or cleaned[0].isdigit():
        cleaned = f"S_{cleaned}"
    return f"SYM_{idx}_{cleaned}"


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: lingo_recomp.py <varmintz-installed.zip> <output_dir>")
        return 1

    zip_path = Path(sys.argv[1])
    out_dir = Path(sys.argv[2])
    gen_cpp = out_dir / "app" / "src" / "main" / "cpp" / "generated"
    gen_cpp.mkdir(parents=True, exist_ok=True)
    gen_meta = out_dir / "generated"
    gen_meta.mkdir(parents=True, exist_ok=True)

    manifest = {"archives": {}, "totals": {"scripts": 0, "handlers": 0, "symbols": 0}}
    symbols: list[str] = []
    all_scripts: list[dict] = []

    with zipfile.ZipFile(zip_path) as zf:
        for fn in sorted(n for n in zf.namelist() if n.endswith((".dcr", ".cct"))):
            short = Path(fn).name
            abmp, ils = parse_afterburner(zf.read(fn))
            tag_counts: dict[str, int] = {}
            for ctag, _off, _ulen, _clen2, _ctype in abmp.values():
                tag_counts[ctag] = tag_counts.get(ctag, 0) + 1
            manifest["archives"][short] = {
                "abmp_entries": len(abmp),
                "ils_extracted": len(ils),
                "tags": dict(sorted(tag_counts.items())),
            }

            if short == "rac-code.cct":
                for cid, (tag, buf) in sorted(ils.items()):
                    if tag == "Lnam":
                        symbols = parse_lnam(buf)
                for cid, (tag, buf) in sorted(ils.items()):
                    if tag == "Lscr":
                        hlist = parse_lscr_handlers(buf, symbols)
                        all_scripts.append({"chunk_id": cid, "size": len(buf), "handlers": hlist})

    manifest["totals"]["symbols"] = len(symbols)
    manifest["totals"]["scripts"] = len(all_scripts)
    manifest["totals"]["handlers"] = sum(len(s["handlers"]) for s in all_scripts)

    # Write generated/lingo_symbols.h
    sym_lines = [
        "#pragma once",
        "// Auto-generated from rac-code.cct Lnam chunk by tools/lingo_recomp.py",
        "#include <cstdint>",
        "#include <cstddef>",
        "",
        "namespace varmintz::gen {",
        "",
        f"constexpr std::size_t kSymbolCount = {len(symbols)};",
        "",
        "inline const char* const kSymbolNames[] = {",
    ]
    for s in symbols:
        sym_lines.append(f'    "{c_escape(s)}",')
    sym_lines += [
        "};",
        "",
        "inline const char* symbolName(std::uint16_t id) {",
        "    return id < kSymbolCount ? kSymbolNames[id] : \"<unknown>\";",
        "}",
        "",
        "} // namespace varmintz::gen",
        "",
    ]
    (gen_cpp / "lingo_symbols.h").write_text("\n".join(sym_lines), encoding="utf-8")

    # Write generated/varmintz_bytecode.h (handler table + script blob offsets)
    bc_lines = [
        "#pragma once",
        "// Auto-generated from rac-code.cct Lscr chunks by tools/lingo_recomp.py",
        "#include <cstdint>",
        "#include <cstddef>",
        "",
        "namespace varmintz::gen {",
        "",
        "struct HandlerDesc {",
        "    std::uint16_t scriptChunkId;",
        "    std::uint16_t nameId;",
        "    std::uint32_t codeOffset;",
        "    std::uint32_t codeLength;",
        "};",
        "",
        "inline constexpr HandlerDesc kHandlers[] = {",
    ]
    blob = bytearray()
    handler_count = 0
    for sc in all_scripts:
        for h in sc["handlers"]:
            off = len(blob)
            bc = h["bytecode"]
            blob.extend(bc)
            bc_lines.append(
                f"    {{{sc['chunk_id']}, {h['name_id']}, {off}u, {len(bc)}u}},"
            )
            handler_count += 1
    bc_lines += [
        "};",
        "",
        f"constexpr std::size_t kHandlerCount = {handler_count};",
        f"constexpr std::size_t kBytecodeBlobSize = {len(blob)};",
        "",
        "inline const std::uint8_t kBytecodeBlob[] = {",
    ]
    for i in range(0, max(1, len(blob)), 20):
        chunk = blob[i : i + 20]
        if chunk:
            bc_lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
        else:
            bc_lines.append("    0x00")
    bc_lines += [
        "};",
        "",
        "} // namespace varmintz::gen",
        "",
    ]
    (gen_cpp / "varmintz_bytecode.h").write_text("\n".join(bc_lines), encoding="utf-8")

    (gen_meta / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(
        f"Generated: {len(symbols)} symbols, {len(all_scripts)} scripts, "
        f"{handler_count} handlers, {len(blob)} bytecode bytes"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
