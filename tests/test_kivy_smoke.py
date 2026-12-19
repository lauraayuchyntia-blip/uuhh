"""Runs main.py against hand-written Kivy stubs to catch typos / wrong call shapes.

This does NOT prove it renders on a real device - Kivy is not installed in the
sandbox. It only checks that the Kivy-facing code runs end to end.
"""
import contextlib
import os
import sys
import types

ROOT = os.path.join(os.path.dirname(__file__), '..')
sys.path.insert(0, ROOT)

CALLS = []


def mod(name, **attrs):
    m = types.ModuleType(name)
    m.__dict__.update(attrs)
    sys.modules[name] = m
    return m


class Instr:
    def __init__(self, *a, **k):
        CALLS.append((type(self).__name__, a, k))


class Color(Instr):
    def __init__(self, r, g, b, a=1.0):
        assert all(0.0 <= v <= 1.0 for v in (r, g, b, a)), (r, g, b, a)
        super().__init__(r, g, b, a)


class Rectangle(Instr):
    def __init__(self, pos=(0, 0), size=(0, 0), texture=None, **k):
        assert len(pos) == 2 and len(size) == 2
        super().__init__(pos=pos, size=size, texture=texture)


class RoundedRectangle(Rectangle):
    def __init__(self, pos=(0, 0), size=(0, 0), radius=None, **k):
        assert isinstance(radius, list)
        super().__init__(pos=pos, size=size)


class Ellipse(Rectangle):
    pass


class Triangle(Instr):
    def __init__(self, points=()):
        assert len(points) == 6
        super().__init__(points=points)


class Canvas:
    def __init__(self):
        self.cleared = 0

    def clear(self):
        self.cleared += 1

    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


class Widget:
    def __init__(self, **kw):
        self.x = self.y = 0
        self.width, self.height = 720, 1280
        self.canvas = Canvas()

    @property
    def size(self):
        return self.width, self.height

    def bind(self, **kw):
        pass


class Window:
    size = (0, 0)
    clearcolor = None
    binds = {}

    @classmethod
    def bind(cls, **kw):
        cls.binds.update(kw)


class Clock:
    sched = []

    @classmethod
    def schedule_interval(cls, fn, dt):
        cls.sched.append((fn, dt))


class Tex:
    size = (60, 20)


class CoreLabel:
    def __init__(self, text='', font_size=12, **k):
        assert isinstance(text, str)
        self.texture = Tex()

    def refresh(self):
        pass


class SoundLoader:
    loaded = []

    @staticmethod
    def load(path):
        assert os.path.exists(path), path
        SoundLoader.loaded.append(path)
        return None


class App:
    user_data_dir = '/tmp'

    def run(self):
        self.build()


mod('kivy')
mod('kivy.app', App=App)
mod('kivy.clock', Clock=Clock)
mod('kivy.core')
mod('kivy.core.audio', SoundLoader=SoundLoader)
mod('kivy.core.text', Label=CoreLabel)
mod('kivy.core.window', Window=Window)
mod('kivy.graphics', Color=Color, Ellipse=Ellipse, Rectangle=Rectangle,
    RoundedRectangle=RoundedRectangle, Triangle=Triangle)
mod('kivy.uix')
mod('kivy.uix.widget', Widget=Widget)
mod('kivy.utils', platform='android')

import main  # noqa: E402


class T:
    def __init__(self, uid, x, y):
        self.uid, self.x, self.y = uid, x, y


def test_smoke():
    app = main.VarmintzApp()
    app.user_data_dir = '/tmp/vz_test'
    os.makedirs(app.user_data_dir, exist_ok=True)
    w = app.build()
    assert main.Clock.sched and main.Window.binds.get('on_keyboard')
    assert len(SoundLoader.loaded) == len(main.SOUND_NAMES)
    tick = main.Clock.sched[0][0]
    # title -> tap -> play
    w.on_touch_down(T(1, 360, 640)); w.on_touch_up(T(1, 360, 640))
    for _ in range(200):
        tick(1 / 60)
    assert w.game.state == 'playing', w.game.state
    # drag left in widget pixels (widget is 2x logical)
    w.on_touch_down(T(2, 400, 600)); w.on_touch_move(T(2, 340, 600))
    assert w.game.player.want == 'L'
    w.on_touch_up(T(2, 340, 600))
    for _ in range(120):
        tick(1 / 60)
    assert w.game.score > 0
    # keyboard + back button
    assert w.on_keyboard(None, 275) and w.game.player.want == 'R'
    assert w.on_keyboard(None, 27) and w.game.state == 'paused'
    assert w.on_keyboard(None, 27) is False
    app.on_resume()
    # high-score persistence
    w.game.high = 4321
    w.save_high()
    assert open(w.high_path).read() == '4321'
    assert main.GameWidget(high_path=w.high_path).game.high == 4321
    # letterbox: wide widget
    w.width, w.height = 1000, 800
    tick(1 / 60)
    kinds = {c[0] for c in CALLS}
    assert {'Color', 'Rectangle', 'RoundedRectangle', 'Ellipse', 'Triangle'} <= kinds, kinds
    # a touch right at the logical pause button works through coordinate mapping
    s = min(1000 / 360.0, 800 / 640.0)
    ox, oy = (1000 - 360 * s) / 2, (800 - 640 * s) / 2
    w.game.state = 'playing'
    w.on_touch_down(T(9, ox + 320 * s, oy + (640 - 28) * s))
    assert w.game.state == 'paused'
    print('kivy smoke ok; draw calls:', len(CALLS))


if __name__ == '__main__':
    test_smoke()
