#!/usr/bin/env python3
"""
Varmintz Director 8.5.1 Static Asset & Lingo Bytecode Extractor / C++ Codegen.

Parses Afterburner XFIR/ABMP/FGEI archives, extracts Lnam symbols, Lscr
46-byte handler records, Lscr literal tables (string/int/float), and rac-world
STXT level definitions. Never touches or bypasses Xtras/ValidateKeyXtra.x32.
"""
from __future__ import annotations

import json
import struct
import sys
import zipfile
import zlib
from collections import Counter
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
                clen_stored, dp = read_varint(dec, dp)
                ulen, dp = read_varint(dec, dp)
                ctype, dp = read_varint(dec, dp)
                ctag = dec[dp : dp + 4][::-1].decode("latin1", "replace")
                dp += 4
                abmp[cid] = (ctag, off, clen_stored, ulen, ctype)

    chunks: dict[int, tuple[str, bytes]] = {}
    if ils_offset is None:
        return abmp, chunks

    for cid, (ctag, off, clen_stored, ulen, _ctype) in abmp.items():
        if ctag == "ILS ":
            raw = data[ils_offset + off : ils_offset + off + clen_stored]
            ils_data = zlib.decompress(raw) if clen_stored != ulen else raw
            ip = 0
            while ip < len(ils_data):
                rcid, ip = read_varint(ils_data, ip)
                if rcid in abmp:
                    rt, _ro, _rcs, ru, _rty = abmp[rcid]
                    chunks[rcid] = (rt, ils_data[ip : ip + ru])
                    ip += ru
                else:
                    break

    for cid, (ctag, off, clen_stored, ulen, ctype) in abmp.items():
        if cid not in chunks and ctag != "ILS " and off != 0 and clen_stored > 0:
            raw = data[ils_offset + off : ils_offset + off + clen_stored]
            try:
                dec = zlib.decompress(raw) if (ctype == 0 and clen_stored != ulen) else raw
            except zlib.error:
                dec = raw
            chunks[cid] = (ctag, dec)
    return abmp, chunks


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


def parse_stxt(buf: bytes) -> str:
    if len(buf) < 12:
        return ""
    hdr_len = struct.unpack_from(">I", buf, 0)[0]
    txt_len = struct.unpack_from(">I", buf, 4)[0]
    return buf[hdr_len : hdr_len + txt_len].decode("latin1", "replace")


def parse_lscr_literals(buf: bytes) -> list[dict]:
    if len(buf) < 0x5C:
        return []
    lcnt = struct.unpack_from(">H", buf, 0x4E)[0]
    loff = struct.unpack_from(">I", buf, 0x50)[0]
    doff = struct.unpack_from(">I", buf, 0x58)[0]
    out = []
    for i in range(lcnt):
        ep = loff + i * 8
        if ep + 8 > len(buf):
            break
        tp, val = struct.unpack_from(">II", buf, ep)
        if tp == 1 and doff + val + 4 <= len(buf):
            slen = struct.unpack_from(">I", buf, doff + val)[0]
            sval = buf[doff + val + 4 : doff + val + 4 + slen].rstrip(b"\x00").decode("latin1", "replace")
            out.append({"type": 1, "str": sval})
        elif tp == 4:
            # 32-bit signed integer literal
            ival = struct.unpack(">i", struct.pack(">I", val))[0]
            out.append({"type": 4, "int": ival})
        elif tp == 9 and doff + val + 8 <= len(buf):
            # IEEE-754 double or float literal
            flen = struct.unpack_from(">I", buf, doff + val)[0]
            fraw = buf[doff + val + 4 : doff + val + 4 + flen]
            if len(fraw) == 8:
                fval = struct.unpack(">d", fraw)[0]
            elif len(fraw) == 4:
                fval = struct.unpack(">f", fraw)[0]
            else:
                fval = 0.0
            out.append({"type": 9, "float": fval})
        else:
            out.append({"type": tp, "int": val})
    return out


def parse_lscr_handlers(buf: bytes, symbols: list[str]) -> list[dict]:
    if len(buf) < 92:
        return []
    handler_count = struct.unpack_from(">H", buf, 0x48)[0]
    handlers_off = struct.unpack_from(">I", buf, 0x4A)[0]
    handlers = []
    for i in range(handler_count):
        hp = handlers_off + i * 46
        if hp + 12 > len(buf):
            break
        name_id, vec_pos = struct.unpack_from(">HH", buf, hp)
        code_len, code_off = struct.unpack_from(">II", buf, hp + 4)
        if code_len == 0 or code_off + code_len > len(buf):
            continue
        name = symbols[name_id] if name_id < len(symbols) else f"sym_{name_id}"
        handlers.append(
            {
                "name_id": name_id,
                "vec_pos": vec_pos,
                "name": name,
                "code_len": code_len,
                "code_off": code_off,
                "bytecode": buf[code_off : code_off + code_len],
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
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif 32 <= o < 127:
            out.append(ch)
        else:
            out.append(f"\\x{o:02x}")
    return "".join(out)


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
    worlds_dir = gen_meta / "worlds"
    worlds_dir.mkdir(parents=True, exist_ok=True)

    manifest: dict = {"archives": {}, "totals": {}}
    symbols: list[str] = []
    all_scripts: list[dict] = []
    op_counts: Counter[int] = Counter()
    world_count = 0

    with zipfile.ZipFile(zip_path) as zf:
        for fn in sorted(n for n in zf.namelist() if n.endswith((".dcr", ".cct"))):
            short = Path(fn).name
            abmp, chunks = parse_afterburner(zf.read(fn))
            tag_counts: dict[str, int] = {}
            for ctag, _off, _cs, _ul, _ct in abmp.values():
                tag_counts[ctag] = tag_counts.get(ctag, 0) + 1
            manifest["archives"][short] = {
                "abmp_entries": len(abmp),
                "decoded_chunks": len(chunks),
                "tags": dict(sorted(tag_counts.items())),
            }

            if short == "rac-code.cct":
                for cid, (tag, buf) in sorted(chunks.items()):
                    if tag == "Lnam":
                        symbols = parse_lnam(buf)
                for cid, (tag, buf) in sorted(chunks.items()):
                    if tag == "Lscr":
                        hlist = parse_lscr_handlers(buf, symbols)
                        lits = parse_lscr_literals(buf)
                        all_scripts.append(
                            {
                                "chunk_id": cid,
                                "size": len(buf),
                                "handlers": hlist,
                                "literals": lits,
                            }
                        )
                        for h in hlist:
                            bc = h["bytecode"]
                            cp = 0
                            while cp < len(bc):
                                op = bc[cp]
                                cp += 1
                                op_counts[op] += 1
                                if op >= 0xC0:
                                    cp += 4
                                elif op >= 0x80:
                                    cp += 2
                                elif op >= 0x40:
                                    cp += 1

            elif short == "rac-world.cct":
                for cid, (tag, buf) in sorted(chunks.items()):
                    if tag == "STXT":
                        txt = parse_stxt(buf)
                        (worlds_dir / f"world_{cid}.lingo.txt").write_text(txt, encoding="utf-8")
                        world_count += 1

    # Write symbols header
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
        '    return id < kSymbolCount ? kSymbolNames[id] : "<unknown>";',
        "}",
        "",
        "} // namespace varmintz::gen",
        "",
    ]
    (gen_cpp / "lingo_symbols.h").write_text("\n".join(sym_lines), encoding="utf-8")

    # Build flat literals array & per-script index
    lit_entries = []
    script_lit_ranges = []
    for sc in all_scripts:
        start = len(lit_entries)
        for lit in sc["literals"]:
            tp = lit["type"]
            if tp == 1:
                lit_entries.append((1, 0, 0.0, lit["str"]))
            elif tp == 9:
                lit_entries.append((9, 0, float(lit["float"]), ""))
            else:
                lit_entries.append((4, int(lit.get("int", 0)), 0.0, ""))
        script_lit_ranges.append((sc["chunk_id"], start, len(sc["literals"])))

    # Write bytecode header
    bc_lines = [
        "#pragma once",
        "// Auto-generated from rac-code.cct Lscr chunks (46-byte records + literals)",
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
        "struct LiteralDesc {",
        "    std::uint8_t type; // 1=string, 4=int, 9=float",
        "    std::int32_t intVal;",
        "    double floatVal;",
        "    const char* strVal;",
        "};",
        "",
        "struct ScriptLitRange {",
        "    std::uint16_t scriptChunkId;",
        "    std::uint32_t start;",
        "    std::uint32_t count;",
        "};",
        "",
        "inline constexpr ScriptLitRange kScriptLitRanges[] = {",
    ]
    for cid, st, cnt in script_lit_ranges:
        bc_lines.append(f"    {{{cid}, {st}u, {cnt}u}},")
    bc_lines += [
        "};",
        f"constexpr std::size_t kScriptLitRangeCount = {len(script_lit_ranges)};",
        "",
        "inline constexpr LiteralDesc kLiterals[] = {",
    ]
    for tp, iv, fv, sv in lit_entries:
        bc_lines.append(f'    {{{tp}, {iv}, {fv!r}, "{c_escape(sv)}"}},')
    bc_lines += [
        "};",
        f"constexpr std::size_t kLiteralCount = {len(lit_entries)};",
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
            bc_lines.append(f"    {{{sc['chunk_id']}, {h['name_id']}, {off}u, {len(bc)}u}},")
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
        bc_lines.append("    " + ", ".join(f"0x{b:02x}" for b in chunk) + ",")
    bc_lines += ["};", "", "} // namespace varmintz::gen", ""]
    (gen_cpp / "varmintz_bytecode.h").write_text("\n".join(bc_lines), encoding="utf-8")

    manifest["totals"] = {
        "symbols": len(symbols),
        "scripts": len(all_scripts),
        "handlers": handler_count,
        "literals": len(lit_entries),
        "bytecode_bytes": len(blob),
        "instructions": sum(op_counts.values()),
        "unique_opcodes": len(op_counts),
        "worlds_extracted": world_count,
    }
    (gen_meta / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    (gen_meta / "opcode_census.json").write_text(
        json.dumps({f"0x{k:02x}": v for k, v in op_counts.most_common()}, indent=2),
        encoding="utf-8",
    )
    print(
        f"Generated: {len(symbols)} symbols, {len(all_scripts)} scripts, "
        f"{handler_count} handlers, {len(lit_entries)} literals, "
        f"{len(blob)} bytecode bytes, {sum(op_counts.values())} instructions, "
        f"{len(op_counts)} unique opcodes, {world_count} world STXT files"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
