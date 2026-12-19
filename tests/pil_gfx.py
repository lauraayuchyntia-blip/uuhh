"""Headless gfx backend using Pillow, same API as the Kivy one in main.py."""
from PIL import Image, ImageDraw, ImageFont


class PilGfx:
    def __init__(self, scale=2):
        self.s = scale
        self.img = Image.new('RGBA', (360 * scale, 640 * scale), (0, 0, 0, 255))
        self.d = ImageDraw.Draw(self.img)
        self._fonts = {}

    def _font(self, size):
        px = max(6, int(size * self.s))
        if px not in self._fonts:
            self._fonts[px] = ImageFont.load_default(size=px)
        return self._fonts[px]

    def _paint(self, color, fn):
        if len(color) == 4 and color[3] < 255:
            layer = Image.new('RGBA', self.img.size, (0, 0, 0, 0))
            fn(ImageDraw.Draw(layer), color)
            self.img = Image.alpha_composite(self.img, layer)
            self.d = ImageDraw.Draw(self.img)
        else:
            fn(self.d, tuple(color[:3]) + (255,))

    def clear(self, color):
        self.rect(0, 0, 360, 640, color)

    def rect(self, x, y, w, h, color, radius=0):
        s = self.s
        box = [x * s, y * s, (x + w) * s - 1, (y + h) * s - 1]
        if radius:
            self._paint(color, lambda d, c: d.rounded_rectangle(box, radius * s, fill=c))
        else:
            self._paint(color, lambda d, c: d.rectangle(box, fill=c))

    def circle(self, cx, cy, r, color):
        s = self.s
        box = [(cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s]
        self._paint(color, lambda d, c: d.ellipse(box, fill=c))

    def tri(self, x1, y1, x2, y2, x3, y3, color):
        s = self.s
        pts = [(x1 * s, y1 * s), (x2 * s, y2 * s), (x3 * s, y3 * s)]
        self._paint(color, lambda d, c: d.polygon(pts, fill=c))

    def text(self, text, x, y, size, color, anchor='c'):
        a = {'l': 'lm', 'c': 'mm', 'r': 'rm'}[anchor]
        f = self._font(size)
        self._paint(color, lambda d, c: d.text((x * self.s, y * self.s), text, font=f, fill=c, anchor=a))

    def save(self, path):
        self.img.convert('RGB').save(path)
