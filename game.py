"""Varmintz Remake - core game logic.

Pure Python (no graphics / no Kivy), so it can be tested headless.
Tile coordinates: x = column, y = row, (0, 0) is top-left.
"""
import math
import random

COLS, ROWS = 15, 17
DIRS = {'U': (0, -1), 'D': (0, 1), 'L': (-1, 0), 'R': (1, 0)}
OPP = {'U': 'D', 'D': 'U', 'L': 'R', 'R': 'L'}

# Legend: # rock | . carrot | o stomp boots | P player start | V varmint spawn | space = empty path
MAP_A = [
    "###############",
    "#o.....#.....o#",
    "#.###.#.#.###.#",
    "#.............#",
    "#.##.#####.##.#",
    "#.............#",
    "#.##.#...#.##.#",
    "#.....VVV.....#",
    "#.##.#...#.##.#",
    "#.............#",
    "#.###.#.#.###.#",
    "#.....#.#.....#",
    "###.##...##.###",
    "#.............#",
    "#.##.#####.##.#",
    "#o.....P.....o#",
    "###############",
]
MAP_B = [
    "###############",
    "#o.....#.....o#",
    "#.##.#.#.#.##.#",
    "#.............#",
    "#.#.##...##.#.#",
    "#.#...#.#...#.#",
    "#.#.#.....#.#.#",
    "#...#.VVV.#...#",
    "#.#.#.....#.#.#",
    "#.#...#.#...#.#",
    "#.#.##...##.#.#",
    "#.............#",
    "#.##.#.#.#.##.#",
    "#.....#.#.....#",
    "#.###.....###.#",
    "#o.....P.....o#",
    "###############",
]
MAP_C = [
    "###############",
    "#o...#...#...o#",
    "#.##.#.#.#.##.#",
    "#.#.........#.#",
    "#.#.###.###.#.#",
    "#...#.....#...#",
    "###.#.###.#.###",
    "#.....VVV.....#",
    "###.#.###.#.###",
    "#...#.....#...#",
    "#.#.###.###.#.#",
    "#.#.........#.#",
    "#.##.#.#.#.##.#",
    "#o...#...#...o#",
    "#.##.#####.##.#",
    "#......P......#",
    "###############",
]
MAPS = [MAP_A, MAP_B, MAP_C]

LEVELS = [
    dict(map=0, varmints=3, vspeed=3.5, power=8.0),
    dict(map=1, varmints=3, vspeed=3.8, power=7.5),
    dict(map=2, varmints=4, vspeed=4.0, power=7.0),
    dict(map=0, varmints=4, vspeed=4.3, power=6.5),
    dict(map=1, varmints=5, vspeed=4.5, power=6.0),
    dict(map=2, varmints=5, vspeed=4.8, power=5.5),
]
PLAYER_SPEED = 5.4
KINDS = [1, 2, 0, 3, 1]          # chaser, ambusher, wanderer, shy, chaser
HOMES = {0: (1, 1), 1: (13, 1), 2: (13, 15), 3: (1, 15)}
START_LIVES = 3
MAX_LIVES = 5
MAX_CHARGES = 3
HIT_R2 = 0.62 ** 2


class Mover:
    """Entity that travels from tile centre to tile centre."""

    def __init__(self, tx, ty):
        self.tx, self.ty = tx, ty
        self.dir = None
        self.prog = 0.0  # 0..1 progress toward next tile along dir

    def pos(self):
        if self.dir is None:
            return float(self.tx), float(self.ty)
        dx, dy = DIRS[self.dir]
        return self.tx + dx * self.prog, self.ty + dy * self.prog

    def tile(self):
        x, y = self.pos()
        return int(round(x)), int(round(y))

    def reverse(self):
        if self.dir is None:
            return
        if self.prog > 1e-9:
            dx, dy = DIRS[self.dir]
            self.tx += dx
            self.ty += dy
            self.dir = OPP[self.dir]
            self.prog = 1.0 - self.prog
        else:
            self.dir = OPP[self.dir]


class Player(Mover):
    def __init__(self, tx, ty):
        super().__init__(tx, ty)
        self.want = None
        self.face = 'L'


class Varmint(Mover):
    def __init__(self, tx, ty, kind, speed, wait):
        super().__init__(tx, ty)
        self.kind = kind
        self.spawn = (tx, ty)
        self.home = HOMES[kind]
        self.speed = speed
        self.state = 'wait'      # wait | active | down
        self.timer = wait
        self.stun = 0.0


class Game:
    def __init__(self, seed=None):
        self.rng = random.Random(seed)
        self.high = 0
        self.high_dirty = False
        self.invincible = False   # testing only
        self.events = []
        self.popups = []          # [x_tile, y_tile, text, ttl]
        self.t = 0.0
        self.state = 'title'
        self.timer = 0.0
        self._resume = 'playing'
        self.score = 0
        self.lives = START_LIVES
        self.level = 0
        self.next_life = 5000
        self.grid = []
        self.player = None
        self.varmints = []
        self.traps = []           # [tx, ty, ttl]
        self.carrots_left = 0
        self.carrot_count = 0
        self.power = 0.0
        self.chain = 200
        self.charges = 2
        self.scatter = True
        self.phase_t = 0.0
        self._load_level(0, 'title')

    # ---------------------------------------------------------------- setup
    def new_game(self):
        self.score = 0
        self.lives = START_LIVES
        self.next_life = 5000
        self._load_level(0, 'ready')
        self.events.append('start')

    def _load_level(self, idx, state):
        self.level = idx
        spec = LEVELS[idx]
        rows = MAPS[spec['map']]
        self.grid = []
        spawns = []
        start = (7, 15)
        self.carrots_left = 0
        for y, row in enumerate(rows):
            line = []
            for x, ch in enumerate(row):
                if ch == 'P':
                    start = (x, y)
                    ch = ' '
                elif ch == 'V':
                    spawns.append((x, y))
                    ch = ' '
                elif ch in '.o':
                    self.carrots_left += 1
                line.append(ch)
            self.grid.append(line)
        self._start = start
        self._spawns = spawns
        self.traps = []
        self.popups = []
        self.charges = 2
        self.carrot_count = 0
        self._reset_positions()
        self.state = state
        self.timer = 2.0 if state == 'ready' else 0.0

    def _reset_positions(self):
        spec = LEVELS[self.level]
        self.player = Player(*self._start)
        self.varmints = []
        for i in range(spec['varmints']):
            sx, sy = self._spawns[i % len(self._spawns)]
            v = Varmint(sx, sy, KINDS[i % len(KINDS)], spec['vspeed'], 1.5 + 2.2 * i)
            self.varmints.append(v)
        self.power = 0.0
        self.scatter = True
        self.phase_t = 0.0

    # ---------------------------------------------------------------- input
    def set_dir(self, d):
        if d in DIRS and self.player:
            self.player.want = d
            self.player.face = d

    def press_trap(self):
        if self.state != 'playing' or self.charges <= 0:
            return
        tx, ty = self.player.tile()
        if any(t[0] == tx and t[1] == ty for t in self.traps):
            return
        self.traps.append([tx, ty, 15.0])
        self.charges -= 1
        self.events.append('drop')

    def tap(self):
        if self.state in ('title', 'game_over', 'won'):
            self.new_game()

    def toggle_pause(self):
        if self.state in ('playing', 'ready'):
            self._resume = self.state
            self.state = 'paused'
        elif self.state == 'paused':
            self.state = self._resume

    # --------------------------------------------------------------- helpers
    def passable(self, x, y):
        return 0 <= x < COLS and 0 <= y < ROWS and self.grid[y][x] != '#'

    def add_score(self, n):
        self.score += n
        if self.score > self.high:
            self.high = self.score
            self.high_dirty = True
        while self.score >= self.next_life:
            self.next_life += 5000
            if self.lives < MAX_LIVES:
                self.lives += 1
            self.events.append('extra')
            self.popups.append([7, 8, '1UP!', 1.4])

    def _popup(self, x, y, text):
        self.popups.append([x, y, text, 1.0])

    # ---------------------------------------------------------------- update
    def update(self, dt):
        self.t += dt
        for p in self.popups:
            p[3] -= dt
        self.popups = [p for p in self.popups if p[3] > 0]
        st = self.state
        if st == 'playing':
            self._update_playing(dt)
        elif st in ('ready', 'dying', 'level_clear'):
            self.timer -= dt
            if self.timer <= 0:
                self._finish_timed_state(st)

    def _finish_timed_state(self, st):
        if st == 'ready':
            self.state = 'playing'
        elif st == 'dying':
            if self.lives <= 0:
                self.state = 'game_over'
                self.high_dirty = True
                self.events.append('over')
            else:
                self._reset_positions()
                self.state = 'ready'
                self.timer = 1.5
        elif st == 'level_clear':
            if self.level + 1 >= len(LEVELS):
                self.state = 'won'
                self.high_dirty = True
                self.events.append('win')
            else:
                self._load_level(self.level + 1, 'ready')

    def _update_playing(self, dt):
        # scatter / chase cycle
        self.phase_t += dt
        if self.scatter and self.phase_t > 5.0:
            self.scatter, self.phase_t = False, 0.0
        elif not self.scatter and self.phase_t > 15.0:
            self.scatter, self.phase_t = True, 0.0
        if self.power > 0:
            self.power = max(0.0, self.power - dt)
        for tr in self.traps:
            tr[2] -= dt
        self.traps = [t for t in self.traps if t[2] > 0]

        self._update_player(dt)
        self._update_varmints(dt)
        self._check_collisions()
        if self.state == 'playing' and self.carrots_left <= 0:
            self.state = 'level_clear'
            self.timer = 2.2
            self.add_score(500)
            self.events.append('clear')

    # -- movement
    def _advance(self, m, dist, choose, arrive):
        while dist > 1e-9:
            if m.prog <= 1e-9:
                m.prog = 0.0
                m.dir = choose(m)
                if m.dir is None:
                    return
            mv = min(dist, 1.0 - m.prog)
            m.prog += mv
            dist -= mv
            if m.prog >= 1.0 - 1e-9:
                dx, dy = DIRS[m.dir]
                m.tx += dx
                m.ty += dy
                m.prog = 0.0
                arrive(m)
                if getattr(m, 'stun', 0) > 0:
                    return

    def _update_player(self, dt):
        p = self.player
        if p.dir is not None and p.want == OPP[p.dir] and p.prog > 1e-9:
            p.reverse()
        self._advance(p, PLAYER_SPEED * dt, self._choose_player, self._player_arrive)

    def _choose_player(self, p):
        w = p.want
        if w and self.passable(p.tx + DIRS[w][0], p.ty + DIRS[w][1]):
            return w
        d = p.dir
        if d and self.passable(p.tx + DIRS[d][0], p.ty + DIRS[d][1]):
            return d
        return None

    def _player_arrive(self, p):
        ch = self.grid[p.ty][p.tx]
        if ch == '.':
            self.grid[p.ty][p.tx] = ' '
            self.carrots_left -= 1
            self.carrot_count += 1
            self.add_score(10)
            self.events.append('carrot')
            if self.carrot_count % 25 == 0 and self.charges < MAX_CHARGES:
                self.charges += 1
                self._popup(p.tx, p.ty, '+TRAP')
        elif ch == 'o':
            self.grid[p.ty][p.tx] = ' '
            self.carrots_left -= 1
            self.add_score(50)
            self.power = LEVELS[self.level]['power']
            self.chain = 200
            for v in self.varmints:
                if v.state == 'active' and v.stun <= 0:
                    v.reverse()
            self.events.append('power')

    def _update_varmints(self, dt):
        frightened = self.power > 0
        for v in self.varmints:
            if v.state == 'wait':
                v.timer -= dt
                if v.timer <= 0:
                    v.state = 'active'
                continue
            if v.state == 'down':
                v.timer -= dt
                if v.timer <= 0:
                    v.state = 'active'
                    v.tx, v.ty = v.spawn
                    v.dir, v.prog, v.stun = None, 0.0, 0.0
                continue
            if v.stun > 0:
                v.stun -= dt
                continue
            speed = v.speed * (0.6 if frightened else 1.0)
            self._advance(v, speed * dt, self._choose_varmint, self._varmint_arrive)

    def _varmint_arrive(self, v):
        for tr in self.traps:
            if tr[0] == v.tx and tr[1] == v.ty:
                self.traps.remove(tr)
                v.stun = 5.0
                v.dir, v.prog = None, 0.0
                self.events.append('trap')
                self._popup(v.tx, v.ty, 'STUCK!')
                break

    def _choose_varmint(self, v):
        opts = [d for d in 'UDLR' if self.passable(v.tx + DIRS[d][0], v.ty + DIRS[d][1])]
        if v.dir and len(opts) > 1 and OPP[v.dir] in opts:
            opts.remove(OPP[v.dir])
        if not opts:
            return None
        if len(opts) == 1:
            return opts[0]
        px, py = self.player.tile()
        if self.power > 0:                       # run away
            if self.rng.random() < 0.2:
                return self.rng.choice(opts)
            return max(opts, key=lambda d: self._dist2(v, d, px, py))
        if v.kind == 0 and self.rng.random() < 0.4:
            return self.rng.choice(opts)
        if self.scatter:
            target = v.home
        elif v.kind == 2:
            dx, dy = DIRS[self.player.face]
            target = (px + 3 * dx, py + 3 * dy)
        elif v.kind == 3 and (v.tx - px) ** 2 + (v.ty - py) ** 2 < 36:
            target = v.home
        else:
            target = (px, py)
        return min(opts, key=lambda d: self._dist2(v, d, target[0], target[1]))

    @staticmethod
    def _dist2(v, d, tx, ty):
        nx, ny = v.tx + DIRS[d][0], v.ty + DIRS[d][1]
        return (nx - tx) ** 2 + (ny - ty) ** 2

    def _check_collisions(self):
        px, py = self.player.pos()
        for v in self.varmints:
            if v.state != 'active':
                continue
            vx, vy = v.pos()
            if (vx - px) ** 2 + (vy - py) ** 2 >= HIT_R2:
                continue
            if v.stun > 0:
                self._catch(v, 150, 'stomp')
            elif self.power > 0:
                self._catch(v, self.chain, 'stomp')
                self.chain = min(self.chain * 2, 1600)
            elif not self.invincible:
                self.lives -= 1
                self.state = 'dying'
                self.timer = 1.6
                self.events.append('die')
                return

    def _catch(self, v, pts, event):
        v.state = 'down'
        v.timer = 3.0
        v.stun = 0.0
        self.add_score(pts)
        self.events.append(event)
        x, y = v.pos()
        self._popup(x, y, str(pts))

    def drain_events(self):
        ev, self.events = self.events, []
        return ev
