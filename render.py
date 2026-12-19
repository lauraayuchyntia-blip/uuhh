"""Renderer. Draws a Game onto any 'gfx' object that offers:

  clear(color)
  rect(x, y, w, h, color, radius=0)
  circle(cx, cy, r, color)
  tri(x1, y1, x2, y2, x3, y3, color)
  text(s, x, y, size, color, anchor='c')   # anchor: 'l' | 'c' | 'r', y = vertical centre

Colours are (r, g, b) or (r, g, b, a) with 0-255 values. Logical size 360 x 640.
"""
import math

from game import COLS, ROWS, DIRS, LEVELS
from controls import PAUSE_RECT, TRAP_BTN

TS = 24
BX, BY = 0, 56

C_BG = (24, 38, 24)
C_SOIL = (112, 82, 54)
C_SOIL2 = (104, 75, 49)
C_ROCK = (118, 120, 128)
C_ROCK_HI = (160, 162, 170)
C_WHITE = (255, 255, 255)
C_PANEL = (20, 28, 20)
VARMINT_COLORS = [(156, 112, 80), (196, 84, 72), (126, 92, 176), (72, 156, 134)]


def _c(tx, ty):
    return BX + tx * TS + TS / 2, BY + ty * TS + TS / 2


def draw(game, ctl, g):
    g.clear((0, 0, 0))
    g.rect(0, 0, 360, 640, C_BG)
    _board(game, g)
    _hud(game, g)
    _controls(game, ctl, g)
    _overlay(game, g)


# ------------------------------------------------------------------ board
def _board(game, g):
    t = game.t
    for y in range(ROWS):
        for x in range(COLS):
            ch = game.grid[y][x]
            px, py = BX + x * TS, BY + y * TS
            if ch == '#':
                g.rect(px, py, TS, TS, C_SOIL2)
                g.rect(px + 1, py + 1, TS - 2, TS - 2, C_ROCK, radius=5)
                g.rect(px + 4, py + 4, 8, 3, C_ROCK_HI, radius=1)
            else:
                g.rect(px, py, TS, TS, C_SOIL if (x + y) % 2 == 0 else C_SOIL2)
                cx, cy = px + TS / 2, py + TS / 2
                if ch == '.':
                    g.tri(cx - 3.5, cy - 3, cx + 3.5, cy - 3, cx, cy + 6, (240, 140, 40))
                    g.rect(cx - 1.5, cy - 7, 3, 4, (90, 190, 70))
                elif ch == 'o':
                    k = 1.5 * math.sin(t * 6)
                    g.circle(cx, cy, 9 + k, (255, 226, 120, 120))
                    g.rect(cx - 4, cy - 7, 6, 10, (130, 80, 40), radius=1)
                    g.rect(cx - 4, cy + 1, 11, 5, (150, 96, 50), radius=2)

    for tx, ty, ttl in game.traps:
        if ttl < 3 and int(t * 6) % 2:
            continue
        cx, cy = _c(tx, ty)
        g.rect(cx - 8, cy - 8, 16, 16, (170, 40, 40), radius=2)
        g.rect(cx - 6, cy - 1, 12, 2.5, (240, 200, 60))
        g.rect(cx - 1.2, cy - 6, 2.5, 12, (240, 200, 60))

    for v in game.varmints:
        if v.state == 'down':
            continue
        _varmint(game, g, v)
    _player(game, g)

    for x, y, text, ttl in game.popups:
        cx, cy = _c(x, y)
        g.text(text, cx, cy - 10 - (1.0 - min(ttl, 1.0)) * 14, 13, (255, 255, 200), 'c')


def _eyes(g, cx, cy, d, spread, r_white, r_pupil, y_off=-1):
    fx, fy = DIRS[d] if d else (0, 0)
    for s in (-1, 1):
        g.circle(cx + s * spread, cy + y_off, r_white, C_WHITE)
        g.circle(cx + s * spread + fx * 1.4, cy + y_off + fy * 1.4, r_pupil, (20, 20, 30))


def _varmint(game, g, v):
    x, y = v.pos()
    cx, cy = _c(x, y)
    frightened = game.power > 0 and v.stun <= 0 and v.state == 'active'
    if v.state == 'wait':
        body = tuple(int(c * 0.55) for c in VARMINT_COLORS[v.kind])
    elif v.stun > 0:
        body = (230, 220, 120)
    elif frightened:
        flash = game.power < 2.0 and int(game.t * 8) % 2 == 0
        body = (245, 245, 245) if flash else (64, 96, 225)
    else:
        body = VARMINT_COLORS[v.kind]
    g.circle(cx - 6.5, cy - 8, 3.8, body)
    g.circle(cx + 6.5, cy - 8, 3.8, body)
    g.circle(cx, cy, 9.8, body)
    if frightened:
        g.circle(cx - 3.5, cy - 2, 1.6, C_WHITE)
        g.circle(cx + 3.5, cy - 2, 1.6, C_WHITE)
        g.rect(cx - 5, cy + 4, 10, 2, C_WHITE)
    elif v.stun > 0:
        g.text('z z', cx, cy - 15, 11, (255, 255, 255), 'c')
        g.rect(cx - 4, cy - 1, 8, 2, (60, 50, 30))
    else:
        _eyes(g, cx, cy, v.dir, 3.8, 3.0, 1.5)
        g.rect(cx - 2, cy + 3.5, 4, 4, C_WHITE, radius=1)


def _player(game, g):
    p = game.player
    x, y = p.pos()
    cx, cy = _c(x, y)
    if game.state == 'dying':
        k = max(0.0, game.timer / 1.6)
        r = 9.5 * k
        if r > 0.5:
            g.circle(cx, cy, r, (250, 205, 70))
        return
    g.circle(cx, cy, 9.6, (250, 205, 70))
    _eyes(g, cx, cy, p.face, 3.6, 2.8, 1.4, y_off=0)
    g.rect(cx - 10.5, cy - 9, 21, 4, (120, 74, 34), radius=1)     # brim
    g.rect(cx - 6.5, cy - 15, 13, 7, (150, 94, 44), radius=2)     # crown


# -------------------------------------------------------------------- hud
def _hud(game, g):
    g.rect(0, 0, 360, BY, C_PANEL)
    g.text('SCORE', 10, 14, 11, (170, 200, 170), 'l')
    g.text(str(game.score), 10, 37, 22, C_WHITE, 'l')
    g.text('LEVEL %d/%d' % (game.level + 1, len(LEVELS)), 158, 14, 12, (170, 200, 170), 'c')
    g.text('HI %d' % game.high, 158, 37, 15, (255, 226, 120), 'c')
    for i in range(game.lives):
        cx = 232 + i * 13
        g.circle(cx, 38, 5.2, (250, 205, 70))
        g.rect(cx - 6, 32, 12, 2.5, (150, 94, 44))
    g.text('LIVES', 232, 14, 11, (170, 200, 170), 'l')
    x, y, w, h = PAUSE_RECT
    g.rect(x, y, w, h, (50, 70, 50), radius=8)
    g.rect(x + 20, y + 12, 6, 20, C_WHITE, radius=1)
    g.rect(x + 31, y + 12, 6, 20, C_WHITE, radius=1)
    if game.power > 0:
        g.rect(0, BY - 4, 360 * game.power / LEVELS[game.level]['power'], 4, (255, 226, 120))


# --------------------------------------------------------------- controls
def _controls(game, ctl, g):
    top = BY + ROWS * TS
    g.rect(0, top, 360, 640 - top, C_PANEL)
    if not ctl.sticks:
        cx, cy, r = 90, 552, 52
        g.circle(cx, cy, r, (255, 255, 255, 28))
        for (ax, ay, bx, by, cx2, cy2) in (
                (cx - 6, cy - r + 8, cx + 6, cy - r + 8, cx, cy - r + 18),
                (cx - 6, cy + r - 8, cx + 6, cy + r - 8, cx, cy + r - 18),
                (cx - r + 8, cy - 6, cx - r + 8, cy + 6, cx - r + 18, cy),
                (cx + r - 8, cy - 6, cx + r - 8, cy + 6, cx + r - 18, cy)):
            g.tri(ax, ay, bx, by, cx2, cy2, (255, 255, 255, 110))
        g.text('drag / swipe', cx, cy, 12, (255, 255, 255, 140), 'c')
    for ox, oy, x, y in ctl.sticks.values():
        g.circle(ox, oy, 48, (255, 255, 255, 40))
        g.circle(x, y, 22, (255, 255, 255, 120))
    cx, cy, r = TRAP_BTN
    on = game.charges > 0
    g.circle(cx, cy, r, (200, 60, 50, 230) if on else (90, 60, 60, 200))
    g.circle(cx, cy, r - 6, (240, 200, 60, 70))
    g.text('TRAP', cx, cy - 8, 18, C_WHITE, 'c')
    g.text('x%d' % game.charges, cx, cy + 14, 16, (255, 240, 180), 'c')


# ---------------------------------------------------------------- overlay
def _banner(g, lines, sub=None, t=0.0):
    g.rect(0, 190, 360, 150 if sub else 110, (0, 0, 0, 170))
    y = 232
    for text, size, col in lines:
        g.text(text, 180, y, size, col, 'c')
        y += size + 14
    if sub:
        g.text(sub, 180, y + 4, 15, (255, 255, 255, 220 if int(t * 2) % 2 == 0 else 120), 'c')


def _overlay(game, g):
    t = game.t
    s = game.state
    if s == 'title':
        _banner(g, [('VARMINTZ', 44, (255, 226, 120)),
                    ('garden remake', 17, (200, 230, 200))],
                'TAP TO START', t)
        g.text('Collect every carrot. Dodge the varmints.', 180, 358, 12, (255, 255, 255, 200), 'c')
        g.text('Boots = stomp them.  TRAP = freeze one.', 180, 376, 12, (255, 255, 255, 200), 'c')
    elif s == 'ready':
        _banner(g, [('LEVEL %d' % (game.level + 1), 30, (255, 226, 120)),
                    ('Get ready!', 18, C_WHITE)])
    elif s == 'level_clear':
        _banner(g, [('GARDEN CLEARED!', 28, (140, 240, 140)), ('+500', 20, C_WHITE)])
    elif s == 'paused':
        _banner(g, [('PAUSED', 36, C_WHITE)], 'TAP TO RESUME', t)
    elif s == 'game_over':
        _banner(g, [('GAME OVER', 36, (255, 110, 100)),
                    ('score %d' % game.score, 18, C_WHITE)], 'TAP TO PLAY AGAIN', t)
    elif s == 'won':
        _banner(g, [('YOU WIN!', 38, (255, 226, 120)),
                    ('all gardens saved - score %d' % game.score, 15, C_WHITE)], 'TAP TO PLAY AGAIN', t)
