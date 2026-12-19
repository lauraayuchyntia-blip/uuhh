"""Touch controls in logical coordinates (360 x 640, origin top-left)."""
import math

W, H = 360, 640
PAUSE_RECT = (296, 6, 56, 44)        # x, y, w, h
TRAP_BTN = (290, 552, 46)            # cx, cy, radius
STICK_DEAD = 14                      # px before a drag counts as a direction
STICK_MAX = 48                       # origin follows the finger beyond this


class Controls:
    def __init__(self, game):
        self.game = game
        self.sticks = {}             # uid -> [origin_x, origin_y, x, y]
        self.trap_touch = set()

    def _in_pause(self, x, y):
        rx, ry, rw, rh = PAUSE_RECT
        return rx <= x <= rx + rw and ry <= y <= ry + rh

    def _in_trap(self, x, y):
        cx, cy, r = TRAP_BTN
        return (x - cx) ** 2 + (y - cy) ** 2 <= (r + 8) ** 2

    def touch_down(self, uid, x, y):
        g = self.game
        if self._in_pause(x, y):
            g.toggle_pause()
            return
        if g.state in ('title', 'game_over', 'won'):
            g.tap()
            return
        if g.state == 'paused':
            g.toggle_pause()
            return
        if self._in_trap(x, y):
            g.press_trap()
            self.trap_touch.add(uid)
            return
        self.sticks[uid] = [x, y, x, y]

    def touch_move(self, uid, x, y):
        s = self.sticks.get(uid)
        if not s:
            return
        s[2], s[3] = x, y
        dx, dy = x - s[0], y - s[1]
        dist = math.hypot(dx, dy)
        if dist < STICK_DEAD:
            return
        if abs(dx) > abs(dy):
            self.game.set_dir('R' if dx > 0 else 'L')
        else:
            self.game.set_dir('D' if dy > 0 else 'U')
        if dist > STICK_MAX:                 # drag the origin along with the finger
            k = STICK_MAX / dist
            s[0] = x - dx * k
            s[1] = y - dy * k

    def touch_up(self, uid):
        self.sticks.pop(uid, None)
        self.trap_touch.discard(uid)
