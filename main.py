"""Varmintz Remake - Kivy frontend (Android + desktop).

Run on a PC:   pip install kivy && python main.py
Build for Android: see README.md (buildozer android debug).
"""
import os

from kivy.app import App
from kivy.clock import Clock
from kivy.core.audio import SoundLoader
from kivy.core.text import Label as CoreLabel
from kivy.core.window import Window
from kivy.graphics import Color, Ellipse, Rectangle, RoundedRectangle, Triangle
from kivy.uix.widget import Widget
from kivy.utils import platform

from controls import Controls, H, W
from game import Game
from render import draw

HERE = os.path.dirname(os.path.abspath(__file__))
SOUND_NAMES = ['carrot', 'power', 'stomp', 'die', 'trap', 'drop',
               'clear', 'start', 'extra', 'over', 'win']

KEY_DIRS = {273: 'U', 274: 'D', 275: 'R', 276: 'L',
            119: 'U', 115: 'D', 100: 'R', 97: 'L'}


def _col(c):
    r, g, b = c[0] / 255.0, c[1] / 255.0, c[2] / 255.0
    a = c[3] / 255.0 if len(c) > 3 else 1.0
    return r, g, b, a


class KivyGfx:
    """Maps the renderer's 360x640 logical canvas onto the widget (letterboxed)."""

    def __init__(self, widget, cache):
        self.cache = cache
        self.s = min(widget.width / float(W), widget.height / float(H))
        self.ox = widget.x + (widget.width - W * self.s) / 2.0
        self.oy = widget.y + (widget.height - H * self.s) / 2.0
        self.wx, self.wy, self.ww, self.wh = widget.x, widget.y, widget.width, widget.height

    def _pt(self, x, y):
        return self.ox + x * self.s, self.oy + (H - y) * self.s

    def clear(self, color):
        Color(*_col(color))
        Rectangle(pos=(self.wx, self.wy), size=(self.ww, self.wh))

    def rect(self, x, y, w, h, color, radius=0):
        Color(*_col(color))
        px, py = self._pt(x, y + h)
        size = (w * self.s, h * self.s)
        if radius:
            RoundedRectangle(pos=(px, py), size=size, radius=[radius * self.s])
        else:
            Rectangle(pos=(px, py), size=size)

    def circle(self, cx, cy, r, color):
        Color(*_col(color))
        px, py = self._pt(cx - r, cy + r)
        Ellipse(pos=(px, py), size=(2 * r * self.s, 2 * r * self.s))

    def tri(self, x1, y1, x2, y2, x3, y3, color):
        Color(*_col(color))
        a, b = self._pt(x1, y1)
        c, d = self._pt(x2, y2)
        e, f = self._pt(x3, y3)
        Triangle(points=[a, b, c, d, e, f])

    def text(self, text, x, y, size, color, anchor='c'):
        px = max(6, int(size * self.s))
        key = (text, px)
        tex = self.cache.get(key)
        if tex is None:
            lab = CoreLabel(text=text, font_size=px)
            lab.refresh()
            tex = lab.texture
            if len(self.cache) > 400:
                self.cache.clear()
            self.cache[key] = tex
        tw, th = tex.size
        sx, sy = self._pt(x, y)
        if anchor == 'l':
            left = sx
        elif anchor == 'r':
            left = sx - tw
        else:
            left = sx - tw / 2.0
        Color(*_col(color))
        Rectangle(texture=tex, pos=(left, sy - th / 2.0), size=(tw, th))


class Sounds:
    def __init__(self):
        self.snd = {}
        for n in SOUND_NAMES:
            try:
                s = SoundLoader.load(os.path.join(HERE, 'sounds', n + '.wav'))
            except Exception:
                s = None
            if s:
                self.snd[n] = s

    def play(self, name):
        s = self.snd.get(name)
        if s:
            try:
                s.stop()
                s.play()
            except Exception:
                pass


class GameWidget(Widget):
    def __init__(self, high_path=None, **kw):
        super(GameWidget, self).__init__(**kw)
        self.high_path = high_path
        self.game = Game()
        self.game.high = self._load_high()
        self.ctl = Controls(self.game)
        self.sounds = Sounds()
        self.text_cache = {}
        self.bind(size=lambda *a: self.redraw(), pos=lambda *a: self.redraw())
        Window.bind(on_keyboard=self.on_keyboard)
        Clock.schedule_interval(self.tick, 1.0 / 60.0)

    # --- persistence
    def _load_high(self):
        try:
            with open(self.high_path) as f:
                return int(f.read().strip())
        except Exception:
            return 0

    def save_high(self):
        if not self.high_path:
            return
        try:
            with open(self.high_path, 'w') as f:
                f.write(str(self.game.high))
        except Exception:
            pass

    # --- main loop
    def tick(self, dt):
        g = self.game
        g.update(min(dt, 1.0 / 20.0))
        for ev in g.drain_events():
            self.sounds.play(ev)
        if g.high_dirty:
            g.high_dirty = False
            self.save_high()
        self.redraw()

    def redraw(self):
        self.canvas.clear()
        if self.width < 2 or self.height < 2:
            return
        with self.canvas:
            draw(self.game, self.ctl, KivyGfx(self, self.text_cache))

    # --- touch
    def _logical(self, touch):
        s = min(self.width / float(W), self.height / float(H))
        ox = self.x + (self.width - W * s) / 2.0
        oy = self.y + (self.height - H * s) / 2.0
        return (touch.x - ox) / s, H - (touch.y - oy) / s

    def on_touch_down(self, touch):
        x, y = self._logical(touch)
        self.ctl.touch_down(touch.uid, x, y)
        return True

    def on_touch_move(self, touch):
        x, y = self._logical(touch)
        self.ctl.touch_move(touch.uid, x, y)
        return True

    def on_touch_up(self, touch):
        self.ctl.touch_up(touch.uid)
        return True

    # --- keyboard (desktop) and Android back button
    def on_keyboard(self, window, key, scancode=None, codepoint=None, modifier=None):
        g = self.game
        if key in KEY_DIRS:
            g.set_dir(KEY_DIRS[key])
            return True
        if key == 32:
            g.press_trap()
            return True
        if key == 112:
            g.toggle_pause()
            return True
        if key == 13:
            g.tap()
            return True
        if key == 27:                       # Esc / Android back
            if g.state in ('playing', 'ready'):
                g.toggle_pause()
                return True
            return False
        return False


class VarmintzApp(App):
    title = 'Varmintz Remake'

    def build(self):
        if platform not in ('android', 'ios'):
            Window.size = (360, 640)
        Window.clearcolor = (0, 0, 0, 1)
        path = os.path.join(self.user_data_dir, 'high.txt')
        self.widget = GameWidget(high_path=path)
        return self.widget

    def on_pause(self):
        if self.widget.game.state in ('playing', 'ready'):
            self.widget.game.toggle_pause()
        self.widget.save_high()
        return True

    def on_resume(self):
        pass

    def on_stop(self):
        self.widget.save_high()


if __name__ == '__main__':
    VarmintzApp().run()
