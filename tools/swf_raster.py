#!/usr/bin/env python3
"""
Pure-Python + PyCairo SWF (FWS v5/v6) frame rasterizer for Varmintz static recompilation.
Renders genuine Flash DefineShape/2/3, DefineBits*, DefineBitsLossless/2, DefineSprite,
DefineButton/2, PlaceObject2, RemoveObject2 into PNG / raw RGBA textures.
"""
from __future__ import annotations

import io
import math
import struct
import sys
import zlib
from pathlib import Path
from typing import Any

import cairo
from PIL import Image


class BitReader:
    def __init__(self, data: bytes, pos: int = 0):
        self.data = data
        self.pos = pos
        self.bit = 0

    def align(self) -> None:
        if self.bit != 0:
            self.pos += 1
            self.bit = 0

    def read_ub(self, n: int) -> int:
        if n == 0:
            return 0
        val = 0
        while n > 0:
            if self.pos >= len(self.data):
                return val << n
            avail = 8 - self.bit
            take = min(avail, n)
            shift = avail - take
            mask = ((1 << take) - 1) << shift
            bits = (self.data[self.pos] & mask) >> shift
            val = (val << take) | bits
            self.bit += take
            if self.bit == 8:
                self.pos += 1
                self.bit = 0
            n -= take
        return val

    def read_sb(self, n: int) -> int:
        if n == 0:
            return 0
        v = self.read_ub(n)
        if v & (1 << (n - 1)):
            v -= 1 << n
        return v

    def read_fb(self, n: int) -> float:
        return self.read_sb(n) / 65536.0


def read_rect(br: BitReader) -> tuple[int, int, int, int]:
    br.align()
    nb = br.read_ub(5)
    xmin = br.read_sb(nb)
    xmax = br.read_sb(nb)
    ymin = br.read_sb(nb)
    ymax = br.read_sb(nb)
    br.align()
    return xmin, xmax, ymin, ymax


def read_matrix(br: BitReader) -> tuple[float, float, float, float, float, float]:
    """Returns Cairo matrix tuple (xx, yx, xy, yy, x0, y0) in twips."""
    br.align()
    sx, sy = 1.0, 1.0
    if br.read_ub(1):
        nb = br.read_ub(5)
        sx = br.read_fb(nb)
        sy = br.read_fb(nb)
    r0, r1 = 0.0, 0.0
    if br.read_ub(1):
        nb = br.read_ub(5)
        r0 = br.read_fb(nb)
        r1 = br.read_fb(nb)
    nb = br.read_ub(5)
    tx = float(br.read_sb(nb))
    ty = float(br.read_sb(nb))
    br.align()
    # SWF matrix: x' = sx*x + r1*y + tx, y' = r0*x + sy*y + ty
    # Cairo:      cairo.Matrix(xx=sx, yx=r0, xy=r1, yy=sy, x0=tx, y0=ty)
    return (sx, r0, r1, sy, tx, ty)


def read_cxform(br: BitReader, has_alpha: bool) -> tuple[tuple[float, ...], tuple[float, ...]]:
    br.align()
    has_add = br.read_ub(1)
    has_mult = br.read_ub(1)
    nb = br.read_ub(4)
    nch = 4 if has_alpha else 3
    mult = [1.0, 1.0, 1.0, 1.0]
    add = [0.0, 0.0, 0.0, 0.0]
    if has_mult:
        for i in range(nch):
            mult[i] = br.read_sb(nb) / 256.0
    if has_add:
        for i in range(nch):
            add[i] = br.read_sb(nb) / 255.0
    br.align()
    return tuple(mult), tuple(add)


def pil_to_cairo_surface(img: Image.Image) -> cairo.ImageSurface:
    rgba = img.convert("RGBA")
    w, h = rgba.size
    raw = bytearray(rgba.tobytes())
    # Cairo ARGB32 on little-endian is BGRA premultiplied
    buf = bytearray(len(raw))
    for i in range(0, len(raw), 4):
        r, g, b, a = raw[i], raw[i + 1], raw[i + 2], raw[i + 3]
        if a == 255:
            buf[i], buf[i + 1], buf[i + 2], buf[i + 3] = b, g, r, 255
        elif a == 0:
            buf[i] = buf[i + 1] = buf[i + 2] = buf[i + 3] = 0
        else:
            buf[i] = (b * a) // 255
            buf[i + 1] = (g * a) // 255
            buf[i + 2] = (r * a) // 255
            buf[i + 3] = a
    return cairo.ImageSurface.create_for_data(buf, cairo.FORMAT_ARGB32, w, h, w * 4)


def strip_bad_jpeg_markers(data: bytes) -> bytes:
    """SWF v7- often has stray FF D9 FF D8 in DefineBitsJPEG2/3."""
    return data.replace(b"\xff\xd9\xff\xd8", b"")


def parse_fill_style(br: BitReader, ver: int) -> dict[str, Any]:
    br.align()
    ftype = br.data[br.pos]
    br.pos += 1
    if ftype == 0x00:  # solid
        r, g, b = br.data[br.pos], br.data[br.pos + 1], br.data[br.pos + 2]
        br.pos += 3
        a = 255
        if ver >= 3:
            a = br.data[br.pos]
            br.pos += 1
        return {"type": "solid", "color": (r / 255.0, g / 255.0, b / 255.0, a / 255.0)}
    elif ftype in (0x10, 0x12):  # linear / radial gradient
        mat = read_matrix(br)
        br.align()
        cnt = br.data[br.pos] & 0x0F
        br.pos += 1
        stops = []
        for _ in range(cnt):
            ratio = br.data[br.pos] / 255.0
            r, g, b = br.data[br.pos + 1], br.data[br.pos + 2], br.data[br.pos + 3]
            br.pos += 4
            a = 255
            if ver >= 3:
                a = br.data[br.pos]
                br.pos += 1
            stops.append((ratio, r / 255.0, g / 255.0, b / 255.0, a / 255.0))
        return {"type": "linear" if ftype == 0x10 else "radial", "matrix": mat, "stops": stops}
    elif ftype in (0x40, 0x41, 0x42, 0x43):  # bitmap
        cid = struct.unpack_from("<H", br.data, br.pos)[0]
        br.pos += 2
        mat = read_matrix(br)
        return {"type": "bitmap", "cid": cid, "matrix": mat, "repeat": ftype in (0x40, 0x42)}
    return {"type": "solid", "color": (0.0, 0.0, 0.0, 0.0)}


def parse_line_style(br: BitReader, ver: int) -> dict[str, Any]:
    br.align()
    width = struct.unpack_from("<H", br.data, br.pos)[0]
    br.pos += 2
    r, g, b = br.data[br.pos], br.data[br.pos + 1], br.data[br.pos + 2]
    br.pos += 3
    a = 255
    if ver >= 3:
        a = br.data[br.pos]
        br.pos += 1
    return {"width": width, "color": (r / 255.0, g / 255.0, b / 255.0, a / 255.0)}


def parse_fill_style_array(br: BitReader, ver: int) -> list[dict[str, Any]]:
    br.align()
    cnt = br.data[br.pos]
    br.pos += 1
    if cnt == 0xFF and ver >= 2:
        cnt = struct.unpack_from("<H", br.data, br.pos)[0]
        br.pos += 2
    return [parse_fill_style(br, ver) for _ in range(cnt)]


def parse_line_style_array(br: BitReader, ver: int) -> list[dict[str, Any]]:
    br.align()
    cnt = br.data[br.pos]
    br.pos += 1
    if cnt == 0xFF and ver >= 2:
        cnt = struct.unpack_from("<H", br.data, br.pos)[0]
        br.pos += 2
    return [parse_line_style(br, ver) for _ in range(cnt)]


def parse_shape(body: bytes, ver: int) -> dict[str, Any]:
    br = BitReader(body, 0)
    cid = struct.unpack_from("<H", body, 0)[0]
    br.pos = 2
    bounds = read_rect(br)
    fills = parse_fill_style_array(br, ver)
    lines = parse_line_style_array(br, ver)
    br.align()
    nfill_bits = br.read_ub(4)
    nline_bits = br.read_ub(4)

    # Group edges into layers split on NewStyles; store edge segments keyed by style
    groups: list[dict[str, Any]] = []
    cur_fills = fills
    cur_lines = lines
    fill_edges: dict[int, list[tuple]] = {}
    line_edges: dict[int, list[tuple]] = {}
    cx, cy = 0, 0
    fs0, fs1, ls = 0, 0, 0

    def flush():
        nonlocal fill_edges, line_edges
        if fill_edges or line_edges:
            groups.append({
                "fills": cur_fills,
                "lines": cur_lines,
                "fill_edges": fill_edges,
                "line_edges": line_edges,
            })
            fill_edges = {}
            line_edges = {}

    while br.pos < len(body):
        edge_flag = br.read_ub(1)
        if not edge_flag:
            flags = br.read_ub(5)
            if flags == 0:
                break
            if flags & 0x01:  # moveTo
                nb = br.read_ub(5)
                cx = br.read_sb(nb)
                cy = br.read_sb(nb)
            if flags & 0x02:
                fs0 = br.read_ub(nfill_bits)
            if flags & 0x04:
                fs1 = br.read_ub(nfill_bits)
            if flags & 0x08:
                ls = br.read_ub(nline_bits)
            if flags & 0x10:  # newStyles
                flush()
                br.align()
                cur_fills = parse_fill_style_array(br, ver)
                cur_lines = parse_line_style_array(br, ver)
                br.align()
                nfill_bits = br.read_ub(4)
                nline_bits = br.read_ub(4)
        else:
            straight = br.read_ub(1)
            nb = br.read_ub(4) + 2
            if straight:
                gen = br.read_ub(1)
                if gen:
                    dx = br.read_sb(nb)
                    dy = br.read_sb(nb)
                else:
                    vert = br.read_ub(1)
                    if vert:
                        dx, dy = 0, br.read_sb(nb)
                    else:
                        dx, dy = br.read_sb(nb), 0
                nx, ny = cx + dx, cy + dy
                seg = ("L", cx, cy, nx, ny)
                rev = ("L", nx, ny, cx, cy)
            else:
                cdx = br.read_sb(nb)
                cdy = br.read_sb(nb)
                adx = br.read_sb(nb)
                ady = br.read_sb(nb)
                qx, qy = cx + cdx, cy + cdy
                nx, ny = qx + adx, qy + ady
                seg = ("Q", cx, cy, qx, qy, nx, ny)
                rev = ("Q", nx, ny, qx, qy, cx, cy)
            if fs0 > 0:
                fill_edges.setdefault(fs0 - 1, []).append(seg)
            if fs1 > 0:
                # Reverse winding so fill1 matches fill0 orientation
                fill_edges.setdefault(fs1 - 1, []).append(rev)
            if ls > 0:
                line_edges.setdefault(ls - 1, []).append(seg)
            cx, cy = nx, ny
    flush()
    return {"type": "shape", "cid": cid, "bounds": bounds, "groups": groups}


class SwfMovie:
    def __init__(self, path: Path):
        self.path = path
        self.data = path.read_bytes()
        assert self.data[:3] == b"FWS", f"Not uncompressed SWF: {path}"
        self.version = self.data[3]
        br = BitReader(self.data, 8)
        self.bounds = read_rect(br)
        self.width = max(1, (self.bounds[1] - self.bounds[0]) // 20)
        self.height = max(1, (self.bounds[3] - self.bounds[2]) // 20)
        pos = br.pos
        self.fps = self.data[pos + 1]
        self.frame_count = struct.unpack_from("<H", self.data, pos + 2)[0]
        self.jpeg_tables: bytes | None = None
        self.chars: dict[int, Any] = {}
        self.bitmaps: dict[int, cairo.ImageSurface] = {}
        self.labels: dict[str, int] = {}
        self.frames: list[list[tuple[str, Any]]] = []
        self._parse_tags(pos + 4, is_root=True)

    def _parse_tags(self, start: int, is_root: bool, end: int | None = None) -> list[list[tuple[str, Any]]]:
        data = self.data
        limit = len(data) if end is None else end
        pos = start
        frames: list[list[tuple[str, Any]]] = []
        cur_frame: list[tuple[str, Any]] = []
        while pos + 2 <= limit:
            hdr = struct.unpack_from("<H", data, pos)[0]
            pos += 2
            tag = hdr >> 6
            tlen = hdr & 0x3F
            if tlen == 0x3F:
                if pos + 4 > limit:
                    break
                tlen = struct.unpack_from("<I", data, pos)[0]
                pos += 4
            body = data[pos : pos + tlen]
            pos += tlen
            if tag == 0:
                break
            elif tag == 1:
                frames.append(cur_frame)
                cur_frame = []
            elif tag == 8 and is_root:
                self.jpeg_tables = body
            elif tag == 43 and is_root:
                lbl = body.split(b"\x00", 1)[0].decode("latin1", "replace")
                self.labels[lbl] = len(frames) + 1
            elif tag == 2 and is_root:
                cid = struct.unpack_from("<H", body, 0)[0]
                self.chars[cid] = parse_shape(body, 1)
            elif tag == 22 and is_root:
                cid = struct.unpack_from("<H", body, 0)[0]
                self.chars[cid] = parse_shape(body, 2)
            elif tag == 32 and is_root:
                cid = struct.unpack_from("<H", body, 0)[0]
                self.chars[cid] = parse_shape(body, 3)
            elif tag == 21 and is_root:  # DefineBitsJPEG2
                cid = struct.unpack_from("<H", body, 0)[0]
                try:
                    img = Image.open(io.BytesIO(strip_bad_jpeg_markers(body[2:])))
                    self.bitmaps[cid] = pil_to_cairo_surface(img)
                except Exception:
                    pass
            elif tag == 35 and is_root:  # DefineBitsJPEG3
                cid, alpha_off = struct.unpack_from("<HI", body, 0)
                try:
                    img = Image.open(io.BytesIO(strip_bad_jpeg_markers(body[6 : 6 + alpha_off]))).convert("RGBA")
                    alpha = zlib.decompress(body[6 + alpha_off :])
                    if len(alpha) >= img.width * img.height:
                        img.putalpha(Image.frombytes("L", img.size, alpha[: img.width * img.height]))
                    self.bitmaps[cid] = pil_to_cairo_surface(img)
                except Exception:
                    pass
            elif tag in (20, 36) and is_root:  # DefineBitsLossless / 2
                cid = struct.unpack_from("<H", body, 0)[0]
                fmt = body[2]
                w, h = struct.unpack_from("<HH", body, 3)
                has_a = tag == 36
                try:
                    if fmt == 3:
                        ct_sz = body[7] + 1
                        raw = zlib.decompress(body[8:])
                        stride_c = 4 if has_a else 3
                        pal = raw[: ct_sz * stride_c]
                        idx_data = raw[ct_sz * stride_c :]
                        row_stride = (w + 3) & ~3
                        out = bytearray(w * h * 4)
                        for y in range(h):
                            for x in range(w):
                                pi = idx_data[y * row_stride + x]
                                po = pi * stride_c
                                oo = (y * w + x) * 4
                                if has_a:
                                    out[oo : oo + 4] = pal[po : po + 4]
                                else:
                                    out[oo], out[oo + 1], out[oo + 2], out[oo + 3] = pal[po], pal[po + 1], pal[po + 2], 255
                        img = Image.frombytes("RGBA", (w, h), bytes(out))
                        self.bitmaps[cid] = pil_to_cairo_surface(img)
                    elif fmt == 5:
                        raw = zlib.decompress(body[7:])
                        # ARGB
                        out = bytearray(w * h * 4)
                        for i in range(0, min(len(raw), w * h * 4), 4):
                            a, r, g, b = raw[i], raw[i + 1], raw[i + 2], raw[i + 3]
                            out[i], out[i + 1], out[i + 2], out[i + 3] = r, g, b, (a if has_a else 255)
                        img = Image.frombytes("RGBA", (w, h), bytes(out))
                        self.bitmaps[cid] = pil_to_cairo_surface(img)
                except Exception:
                    pass
            elif tag == 39 and is_root:  # DefineSprite
                cid, _fc = struct.unpack_from("<HH", body, 0)
                sub_frames = self._parse_tags(4, is_root=False, end=len(body)) if False else None
                # Parse sprite's own slice
                sp_frames: list[list[tuple[str, Any]]] = []
                sp_cur: list[tuple[str, Any]] = []
                sp_pos = 4
                while sp_pos + 2 <= len(body):
                    sh = struct.unpack_from("<H", body, sp_pos)[0]
                    sp_pos += 2
                    st, sl = sh >> 6, sh & 0x3F
                    if sl == 0x3F:
                        sl = struct.unpack_from("<I", body, sp_pos)[0]
                        sp_pos += 4
                    sb = body[sp_pos : sp_pos + sl]
                    sp_pos += sl
                    if st == 0:
                        break
                    elif st == 1:
                        sp_frames.append(sp_cur)
                        sp_cur = []
                    elif st == 26:
                        sp_cur.append(("place", self._parse_place2(sb)))
                    elif st == 28:
                        sp_cur.append(("remove", struct.unpack_from("<H", sb, 0)[0]))
                self.chars[cid] = {"type": "sprite", "cid": cid, "frames": sp_frames}
            elif tag in (7, 34) and is_root:  # DefineButton / DefineButton2
                cid = struct.unpack_from("<H", body, 0)[0]
                off = 2
                if tag == 34:
                    off += 3  # flags (1) + actionOffset (2)
                btn_records = []
                while off < len(body):
                    bflags = body[off]
                    off += 1
                    if bflags == 0:
                        break
                    bcid, bdepth = struct.unpack_from("<HH", body, off)
                    off += 4
                    bbr = BitReader(body, off)
                    bmat = read_matrix(bbr)
                    off = bbr.pos
                    if tag == 34:
                        bbr2 = BitReader(body, off)
                        read_cxform(bbr2, True)
                        off = bbr2.pos
                    # State bit 0 = UP state
                    if bflags & 0x01:
                        btn_records.append((bdepth, bcid, bmat))
                btn_records.sort(key=lambda r: r[0])
                self.chars[cid] = {"type": "button", "cid": cid, "records": btn_records}
            elif tag == 26:  # PlaceObject2
                cur_frame.append(("place", self._parse_place2(body)))
            elif tag == 28:  # RemoveObject2
                cur_frame.append(("remove", struct.unpack_from("<H", body, 0)[0]))
            elif tag == 9 and is_root:
                cur_frame.append(("bg", (body[0] / 255.0, body[1] / 255.0, body[2] / 255.0)))
        if is_root:
            self.frames = frames
        return frames

    def _parse_place2(self, body: bytes) -> dict[str, Any]:
        flags = body[0]
        depth = struct.unpack_from("<H", body, 1)[0]
        br = BitReader(body, 3)
        rec: dict[str, Any] = {"depth": depth, "flags": flags}
        if flags & 0x02:
            rec["cid"] = struct.unpack_from("<H", body, br.pos)[0]
            br.pos += 2
        if flags & 0x04:
            rec["matrix"] = read_matrix(br)
        if flags & 0x08:
            rec["cxform"] = read_cxform(br, True)
        if flags & 0x10:
            rec["ratio"] = struct.unpack_from("<H", body, br.pos)[0]
            br.pos += 2
        return rec

    def _build_display_list(self, frames: list[list[tuple[str, Any]]], target_frame: int) -> tuple[dict[int, dict[str, Any]], tuple[float, float, float] | None]:
        dl: dict[int, dict[str, Any]] = {}
        bg = None
        for fi in range(min(target_frame, len(frames))):
            for kind, val in frames[fi]:
                if kind == "bg":
                    bg = val
                elif kind == "remove":
                    dl.pop(val, None)
                elif kind == "place":
                    d = val["depth"]
                    flags = val["flags"]
                    if (flags & 0x01) and d in dl:  # move
                        if "cid" in val:
                            dl[d]["cid"] = val["cid"]
                        if "matrix" in val:
                            dl[d]["matrix"] = val["matrix"]
                        if "cxform" in val:
                            dl[d]["cxform"] = val["cxform"]
                    else:
                        dl[d] = dict(val)
        return dl, bg

    def _apply_fill(self, ctx: cairo.Context, fs: dict[str, Any]) -> bool:
        t = fs["type"]
        if t == "solid":
            r, g, b, a = fs["color"]
            if a <= 0.001:
                return False
            ctx.set_source_rgba(r, g, b, a)
            return True
        elif t in ("linear", "radial") and fs["stops"]:
            pat = cairo.LinearGradient(-16384, 0, 16384, 0) if t == "linear" else cairo.RadialGradient(0, 0, 0, 0, 0, 16384)
            for ratio, r, g, b, a in fs["stops"]:
                pat.add_color_stop_rgba(ratio, r, g, b, a)
            m = cairo.Matrix(*fs["matrix"])
            try:
                m.invert()
                pat.set_matrix(m)
            except cairo.Error:
                pass
            ctx.set_source(pat)
            return True
        elif t == "bitmap":
            surf = self.bitmaps.get(fs["cid"])
            if surf is None:
                return False
            pat = cairo.SurfacePattern(surf)
            pat.set_extend(cairo.EXTEND_REPEAT if fs.get("repeat") else cairo.EXTEND_PAD)
            m = cairo.Matrix(*fs["matrix"])
            try:
                m.invert()
                pat.set_matrix(m)
            except cairo.Error:
                pass
            ctx.set_source(pat)
            return True
        return False

    def _draw_edges(self, ctx: cairo.Context, edges: list[tuple], fill: bool) -> None:
        if not edges:
            return
        if not fill:
            ctx.new_path()
            last = None
            for e in edges:
                sx, sy = e[1], e[2]
                if last != (sx, sy):
                    ctx.move_to(sx, sy)
                if e[0] == "L":
                    ctx.line_to(e[3], e[4])
                    last = (e[3], e[4])
                else:
                    qx, qy, nx, ny = e[3], e[4], e[5], e[6]
                    c1x = sx + (2.0 / 3.0) * (qx - sx)
                    c1y = sy + (2.0 / 3.0) * (qy - sy)
                    c2x = nx + (2.0 / 3.0) * (qx - nx)
                    c2y = ny + (2.0 / 3.0) * (qy - ny)
                    ctx.curve_to(c1x, c1y, c2x, c2y, nx, ny)
                    last = (nx, ny)
            return

        # Chain edges by endpoint for proper closed fill subpaths
        by_start: dict[tuple[int, int], list[int]] = {}
        for i, e in enumerate(edges):
            by_start.setdefault((e[1], e[2]), []).append(i)
        used = [False] * len(edges)
        ctx.new_path()
        for start_i in range(len(edges)):
            if used[start_i]:
                continue
            e = edges[start_i]
            used[start_i] = True
            ctx.move_to(e[1], e[2])
            cur_end = self._emit_seg(ctx, e)
            while True:
                cands = by_start.get(cur_end)
                nxt = -1
                if cands:
                    for ci in cands:
                        if not used[ci]:
                            nxt = ci
                            break
                if nxt < 0:
                    break
                used[nxt] = True
                cur_end = self._emit_seg(ctx, edges[nxt])

    @staticmethod
    def _emit_seg(ctx: cairo.Context, e: tuple) -> tuple[int, int]:
        if e[0] == "L":
            ctx.line_to(e[3], e[4])
            return (e[3], e[4])
        sx, sy, qx, qy, nx, ny = e[1], e[2], e[3], e[4], e[5], e[6]
        ctx.curve_to(
            sx + (2.0 / 3.0) * (qx - sx),
            sy + (2.0 / 3.0) * (qy - sy),
            nx + (2.0 / 3.0) * (qx - nx),
            ny + (2.0 / 3.0) * (qy - ny),
            nx, ny,
        )
        return (nx, ny)

    def _draw_char(self, ctx: cairo.Context, cid: int, depth: int = 0) -> None:
        if depth > 6:
            return
        ch = self.chars.get(cid)
        if not ch:
            return
        if ch["type"] == "shape":
            for grp in ch["groups"]:
                for fidx, edges in grp["fill_edges"].items():
                    if fidx < len(grp["fills"]) and self._apply_fill(ctx, grp["fills"][fidx]):
                        self._draw_edges(ctx, edges, fill=True)
                        ctx.set_fill_rule(cairo.FILL_RULE_EVEN_ODD)
                        ctx.fill()
                for lidx, edges in grp["line_edges"].items():
                    if lidx < len(grp["lines"]):
                        ls = grp["lines"][lidx]
                        r, g, b, a = ls["color"]
                        if a > 0.001 and ls["width"] > 0:
                            ctx.set_source_rgba(r, g, b, a)
                            ctx.set_line_width(max(20.0, float(ls["width"])))
                            ctx.set_line_cap(cairo.LINE_CAP_ROUND)
                            ctx.set_line_join(cairo.LINE_JOIN_ROUND)
                            self._draw_edges(ctx, edges, fill=False)
                            ctx.stroke()
        elif ch["type"] == "button":
            for _bd, bcid, bmat in ch["records"]:
                ctx.save()
                ctx.transform(cairo.Matrix(*bmat))
                self._draw_char(ctx, bcid, depth + 1)
                ctx.restore()
        elif ch["type"] == "sprite" and ch["frames"]:
            dl, _ = self._build_display_list(ch["frames"], 1)
            for d in sorted(dl.keys()):
                item = dl[d]
                scid = item.get("cid")
                if scid is None:
                    continue
                ctx.save()
                if "matrix" in item:
                    ctx.transform(cairo.Matrix(*item["matrix"]))
                self._draw_char(ctx, scid, depth + 1)
                ctx.restore()

    def render_frame(self, frame_num: int, out_w: int = 0, out_h: int = 0, transparent: bool = False) -> Image.Image:
        w = out_w or self.width
        h = out_h or self.height
        surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
        ctx = cairo.Context(surf)
        dl, bg = self._build_display_list(self.frames, frame_num)
        if not transparent:
            if bg:
                ctx.set_source_rgb(*bg)
            else:
                ctx.set_source_rgb(0.08, 0.1, 0.12)
            ctx.paint()
        sx = w / max(1.0, (self.bounds[1] - self.bounds[0]))
        sy = h / max(1.0, (self.bounds[3] - self.bounds[2]))
        ctx.scale(sx, sy)
        ctx.translate(-self.bounds[0], -self.bounds[2])
        for d in sorted(dl.keys()):
            item = dl[d]
            cid = item.get("cid")
            if cid is None:
                continue
            ctx.save()
            if "matrix" in item:
                ctx.transform(cairo.Matrix(*item["matrix"]))
            self._draw_char(ctx, cid, 0)
            ctx.restore()
        # Convert Cairo ARGB32 (BGRA) -> RGBA unpremultiplied PIL Image
        buf = bytes(surf.get_data())
        img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).copy()
        return img


def main() -> int:
    if len(sys.argv) < 4:
        print("Usage: swf_raster.py <input.swf> <frame_num|label> <output.png|output.rgba>")
        return 1
    swf = SwfMovie(Path(sys.argv[1]))
    target = sys.argv[2]
    frame_num = swf.labels.get(target) if not target.isdigit() else int(target)
    if not frame_num:
        print(f"Label '{target}' not found. Available: {list(swf.labels.keys())[:20]}")
        return 1
    out = Path(sys.argv[3])
    img = swf.render_frame(frame_num, transparent=(out.suffix == ".rgba"))
    if out.suffix == ".rgba":
        out.write_bytes(img.tobytes())
    else:
        img.save(out)
    print(f"Rendered {sys.argv[1]} frame {frame_num} ({img.width}x{img.height}) -> {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
