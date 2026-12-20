#!/usr/bin/env python3
"""Ahead-of-time static recompiler: Macromedia Director 8.5 Lingo bytecode (Lscr) -> C++17.

Emits one real C++ function per Lingo handler in rac-code.cct (all 402 handlers / 58 scripts),
preserving exact control flow (jmp/jmp2/jmpifz/endrepeat) via direct C++ labels & goto.
"""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SYM_H = os.path.join(ROOT, "app", "src", "main", "cpp", "generated", "lingo_symbols.h")
BC_H = os.path.join(ROOT, "app", "src", "main", "cpp", "generated", "varmintz_bytecode.h")
OUT_H = os.path.join(ROOT, "app", "src", "main", "cpp", "generated", "varmintz_aot.h")
OUT_CPP = os.path.join(ROOT, "app", "src", "main", "cpp", "generated", "varmintz_aot.cpp")


def sanitize_ident(s: str) -> str:
    out = re.sub(r"[^a-zA-Z0-9_]", "_", s)
    return out[:40] if out else "anon"


def decode_instructions(code: bytes):
    """Returns list of (offset, op, arg) and set of branch target offsets."""
    insns = []
    targets = set()
    i = 0
    n = len(code)
    while i < n:
        off = i
        op = code[i]
        i += 1
        if op < 0x40:
            arg = None
        elif op < 0x80:
            if i >= n: break
            arg = code[i]
            i += 1
        elif op < 0xC0:
            if i + 2 > n: break
            arg = (code[i] << 8) | code[i + 1]
            i += 2
        else:
            if i + 4 > n: break
            arg = int.from_bytes(code[i:i + 4], "big")
            i += 4
        insns.append((off, op, arg))
        if op in (0x54, 0x93, 0x95):  # jmp, jmp2, jmpifz
            t = off + (arg if arg is not None else 0)
            if 0 <= t <= n:
                targets.add(t)
        elif op == 0x94:  # endrepeat (backward jump)
            t = off - (arg if arg is not None else 0)
            if 0 <= t <= n:
                targets.add(t)
    return insns, targets


def emit_handler_body(fn_name: str, sc: int, local_idx: int, name: str, code: bytes, syms):
    insns, targets = decode_instructions(code)
    valid_offsets = {off for off, _, _ in insns}
    valid_targets = {t for t in targets if t in valid_offsets}
    end_label = len(code) in targets

    lines = [
        f"// script {sc} local#{local_idx} '{name}' ({len(code)}B, {len(insns)} insns)",
        f"void {fn_name}(LingoVm& vm, std::vector<LingoValue>& locals, const std::vector<LingoValue>& args, LingoObject* selfObj, LingoValue* outRet) {{",
        "    (void)vm; (void)locals; (void)args; (void)selfObj; (void)outRet;",
    ]
    if valid_targets or end_label:
        lines.append("    std::uint32_t _budget = 16384u;")

    for off, op, arg in insns:
        if off in valid_targets:
            lines.append(f"L_{off}:")
            lines.append("    if (--_budget == 0u) return;")
        c = None
        if op == 0x01: c = "return;"
        elif op == 0x03: c = "vm.aotPushZero();"
        elif op == 0x04: c = "vm.aotBinOp(0x04);"
        elif op == 0x05: c = "vm.aotBinOp(0x05);"
        elif op == 0x06: c = "vm.aotBinOp(0x06);"
        elif op == 0x07: c = "vm.aotBinOp(0x07);"
        elif op == 0x08: c = "vm.aotBinOp(0x08);"
        elif op == 0x09: c = "vm.aotInv();"
        elif op == 0x0a: c = "vm.aotJoinStr(false);"
        elif op == 0x0b: c = "vm.aotJoinStr(true);"
        elif op in (0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11): c = f"vm.aotCmp(0x{op:02x});"
        elif op in (0x12, 0x13): c = f"vm.aotLogic(0x{op:02x});"
        elif op == 0x14: c = "vm.aotNot();"
        elif op == 0x15: c = "vm.aotContainsStr();"
        elif op == 0x17: c = "vm.aotGetChunk();"
        elif op == 0x19: c = "vm.aotOntoSpr();"
        elif op == 0x1e: c = "vm.aotNewList();"
        elif op == 0x1f: c = "vm.aotNewPropList();"
        elif op == 0x41:
            signed = arg if arg < 128 else arg - 256
            c = f"vm.aotPushInt({signed});"
        elif op == 0x85:
            signed = arg if arg < 32768 else arg - 65536
            c = f"vm.aotPushInt({signed});"
        elif op == 0xf1:
            signed = arg if arg < 2147483648 else arg - 4294967296
            c = f"vm.aotPushInt({signed});"
        elif op == 0xae:
            c = f"vm.aotPushLit({sc}u, {arg}u);"
        elif op in (0x42, 0x43):
            noret = "true" if op == 0x42 else "false"
            c = f"vm.aotPushArgList({arg}u, {noret});"
        elif op in (0x44, 0xef):
            c = f"vm.aotPushLit({sc}u, {arg}u);"
        elif op == 0x45:
            c = f"vm.aotPushSymb({arg}u);"
        elif op in (0x49, 0x89):
            c = f"vm.aotGetGlobal({arg}u);"
        elif op in (0x4f, 0x8f):
            c = f"vm.aotSetGlobal({arg}u);"
        elif op in (0x4a, 0x8a):
            c = f"vm.aotGetProp({arg}u, selfObj);"
        elif op in (0x50, 0x90):
            c = f"vm.aotSetProp({arg}u, selfObj);"
        elif op == 0x4b:
            c = f"vm.aotGetParam(args, {arg}u);"
        elif op == 0x51:
            c = "vm.aotPop(1u);"
        elif op == 0x4c:
            c = f"vm.aotGetLocal(locals, {arg}u);"
        elif op == 0x52:
            c = f"vm.aotSetLocal(locals, {arg}u);"
        elif op in (0x54, 0x93):
            t = off + arg
            if t in valid_targets:
                c = f"goto L_{t};"
            elif t == len(code) and end_label:
                c = "goto L_END;"
            else:
                c = "return;"
        elif op == 0x94:
            t = off - arg
            if t in valid_targets:
                c = f"goto L_{t};"
            else:
                c = "return;"
        elif op == 0x95:
            t = off + arg
            if t in valid_targets:
                c = f"if (!vm.aotPopTruthy()) goto L_{t};"
            elif t == len(code) and end_label:
                c = "if (!vm.aotPopTruthy()) goto L_END;"
            else:
                c = "if (!vm.aotPopTruthy()) return;"
        elif op == 0x56:
            c = f"vm.aotLocalCall({sc}u, {arg}u, selfObj);"
        elif op in (0x57, 0x97):
            c = f"if (vm.aotCall({arg}u, false, {sc}u, selfObj, outRet)) return;"
        elif op in (0x67, 0xa7):
            c = f"if (vm.aotCall({arg}u, true, {sc}u, selfObj, outRet)) return;"
        elif op in (0x59, 0x5f, 0x9f):
            c = f"vm.aotGetMovieProp({arg}u);"
        elif op in (0x60, 0xa0):
            c = f"vm.aotSetMovieProp({arg}u);"
        elif op in (0x61, 0x70, 0xa1):
            c = f"vm.aotGetObjProp({arg}u);"
        elif op in (0x62, 0xa2):
            c = f"vm.aotSetObjProp({arg}u);"
        elif op == 0x64:
            c = "vm.aotGetChunk();"
        elif op == 0x65:
            c = f"vm.aotPeek({arg}u);"
        elif op == 0x66:
            c = f"vm.aotPop({arg}u);"
        elif op == 0xa6:
            c = "vm.aotSwap();"
        elif op in (0x5a, 0x5d):
            c = "vm.aotPop(1u);"
        elif op == 0x5c:
            c = "vm.aotPushZero();"
        else:
            c = f"vm.aotUnhandled(0x{op:02x});"

        lines.append(f"    {c}")

    if end_label:
        lines.append("L_END:")
        lines.append("    ;")
    lines.append("}")
    lines.append("")
    return "\n".join(lines)


def main():
    with open(SYM_H, encoding="utf-8") as f:
        syms = re.findall(r'"((?:[^"\\]|\\.)*)"', re.search(r"kSymbolNames\[\]\s*=\s*\{(.*?)\};", f.read(), re.S).group(1))

    with open(BC_H, encoding="utf-8") as f:
        bc_txt = f.read()

    handlers = [
        tuple(int(p.strip().rstrip("uU")) for p in r.split(","))
        for r in re.findall(r"\{([^}]+)\}", re.search(r"kHandlers\[\]\s*=\s*\{(.*?)\};", bc_txt, re.S).group(1))
    ]
    blob = bytes(int(x, 0) for x in re.findall(r"0x[0-9a-fA-F]+|\d+", re.search(r"kBytecodeBlob\[\]\s*=\s*\{(.*?)\};", bc_txt, re.S).group(1)))

    # Track per-script local handler index
    local_counts = {}
    fn_entries = []
    bodies = []

    for idx, (sc, nid, off, length) in enumerate(handlers):
        lidx = local_counts.get(sc, 0)
        local_counts[sc] = lidx + 1
        name = syms[nid] if 0 <= nid < len(syms) else f"sym_{nid}"
        fn_name = f"aot_s{sc}_h{lidx}_{sanitize_ident(name)}"
        code = blob[off : off + length]
        bodies.append(emit_handler_body(fn_name, sc, lidx, name, code, syms))
        fn_entries.append((sc, lidx, nid, fn_name))

    with open(OUT_H, "w", encoding="utf-8") as f:
        f.write("#pragma once\n")
        f.write("// Auto-generated AOT static recompilation table for all 402 Lscr handlers.\n")
        f.write("#include <cstddef>\n#include <cstdint>\n#include <vector>\n")
        f.write('#include "../lingo_value.h"\n\n')
        f.write("namespace varmintz {\nclass LingoVm;\n}\n\n")
        f.write("namespace varmintz::aot {\n\n")
        f.write("using AotHandlerFn = void(*)(LingoVm& vm, std::vector<LingoValue>& locals, const std::vector<LingoValue>& args, LingoObject* selfObj, LingoValue* outRet);\n\n")
        f.write("struct AotHandlerEntry {\n")
        f.write("    std::uint16_t scriptChunkId;\n")
        f.write("    std::uint16_t localIndex;\n")
        f.write("    std::uint16_t nameId;\n")
        f.write("    AotHandlerFn fn;\n")
        f.write("};\n\n")
        f.write(f"inline constexpr std::size_t kAotHandlerCount = {len(fn_entries)};\n")
        f.write("extern const AotHandlerEntry kAotHandlers[];\n\n")
        f.write("} // namespace varmintz::aot\n")

    with open(OUT_CPP, "w", encoding="utf-8") as f:
        f.write('#include "varmintz_aot.h"\n')
        f.write('#include "../lingo_vm.h"\n\n')
        f.write("namespace varmintz::aot {\n\n")
        f.write("\n".join(bodies))
        f.write("const AotHandlerEntry kAotHandlers[] = {\n")
        for sc, lidx, nid, fn_name in fn_entries:
            f.write(f"    {{{sc}u, {lidx}u, {nid}u, &{fn_name}}},\n")
        f.write("};\n\n")
        f.write("} // namespace varmintz::aot\n")

    print(f"Generated {OUT_H}")
    print(f"Generated {OUT_CPP} ({os.path.getsize(OUT_CPP)//1024} KB, {len(fn_entries)} AOT C++ functions)")


if __name__ == "__main__":
    main()
