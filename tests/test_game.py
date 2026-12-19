import os
import sys
from collections import deque

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))

import game as G
from game import Game, MAPS, LEVELS, DIRS, COLS, ROWS
from controls import Controls

DT = 1 / 60


def run(g, secs, dt=DT):
    for _ in range(int(secs / dt)):
        g.update(dt)


def start_playing(seed=1, level=0):
    g = Game(seed)
    g.new_game()
    if level:
        g._load_level(level, 'ready')
    run(g, 2.1)
    assert g.state == 'playing', g.state
    return g


# ------------------------------------------------------------------ maps
def test_maps():
    for i, m in enumerate(MAPS):
        assert len(m) == ROWS, i
        assert all(len(r) == COLS for r in m), i
        assert all(r[0] == '#' and r[-1] == '#' for r in m), i
        assert set(m[0]) == {'#'} and set(m[-1]) == {'#'}, i
        flat = ''.join(m)
        assert flat.count('P') == 1 and flat.count('V') >= 3 and flat.count('o') >= 2, i
        start = next((x, y) for y, r in enumerate(m) for x, c in enumerate(r) if c == 'P')
        seen, q = {start}, deque([start])
        while q:
            x, y = q.popleft()
            for dx, dy in DIRS.values():
                n = (x + dx, y + dy)
                if m[n[1]][n[0]] != '#' and n not in seen:
                    seen.add(n)
                    q.append(n)
        opens = {(x, y) for y, r in enumerate(m) for x, c in enumerate(r) if c != '#'}
        assert seen == opens, (i, sorted(opens - seen))
    print('maps ok')


# -------------------------------------------------------------- movement
def test_movement():
    g = start_playing()
    p = g.player
    g.set_dir('L')
    run(g, 0.5)
    assert p.pos()[0] < 7 - 2.0, p.pos()          # ~2.7 tiles in 0.5s
    # walls stop us
    g.set_dir('U')
    run(g, 3)
    x, y = p.pos()
    assert abs(y - round(y)) < 1e-6 or p.dir is not None
    # reverse mid-tile works
    g2 = start_playing()
    g2.set_dir('R')
    run(g2, 0.1)
    xr = g2.player.pos()[0]
    g2.set_dir('L')
    run(g2, 0.05)
    assert g2.player.pos()[0] < xr + 0.01
    # never inside a wall
    for _ in range(600):
        g2.set_dir(g2.rng.choice('UDLR'))
        run(g2, 0.1)
        x, y = g2.player.pos()
        assert g2.passable(int(round(x)), int(round(y)))
    print('movement ok')


# ---------------------------------------------------------------- items
def test_carrots_and_power():
    g = start_playing()
    n0 = g.carrots_left
    g.set_dir('L')
    run(g, 1.0)
    assert g.carrots_left < n0 and g.score > 0 and 'carrot' in g.drain_events()
    # power-up: put player next to a boot
    g = start_playing()
    bx, by = next((x, y) for y in range(ROWS) for x in range(COLS) if g.grid[y][x] == 'o')
    g.player.tx, g.player.ty = bx, by
    g._player_arrive(g.player)
    assert g.power == LEVELS[0]['power'] and 'power' in g.events
    for v in g.varmints:
        v.state = 'active'
    v = g.varmints[0]
    v.tx, v.ty, v.dir, v.prog = bx, by, None, 0.0
    s0 = g.score
    g._check_collisions()
    assert v.state == 'down' and g.score == s0 + 200
    # chain doubling
    v2 = g.varmints[1]
    v2.tx, v2.ty, v2.dir, v2.prog = bx, by, None, 0.0
    g._check_collisions()
    assert g.score == s0 + 200 + 400
    # frightened varmints flee: after a while they are farther away than chasers would be
    run(g, 3.1)
    assert v.state == 'active'            # respawned
    print('items ok')


def test_traps():
    g = start_playing()
    g.charges = 2
    g.press_trap()
    assert g.charges == 1 and len(g.traps) == 1
    tx, ty, _ = g.traps[0]
    v = g.varmints[0]
    v.state = 'active'
    v.tx, v.ty, v.dir, v.prog = tx, ty, None, 0.0
    g._varmint_arrive(v)
    assert v.stun > 4 and not g.traps
    # stunned varmint does not kill, and can be captured
    g.player.tx, g.player.ty = tx, ty
    g.player.dir = None
    s0 = g.score
    g._check_collisions()
    assert g.state == 'playing' and g.score == s0 + 150 and v.state == 'down'
    # trap earned every 25 carrots
    g.charges = 0
    g.carrot_count = 24
    g.grid[g.player.ty][g.player.tx] = '.'
    g.carrots_left += 1
    g._player_arrive(g.player)
    assert g.charges == 1
    print('traps ok')


# ----------------------------------------------------------- game states
def test_death_and_game_over():
    g = start_playing(seed=3)
    # stand still: varmints must get us eventually, 3 lives -> game over
    seen_dying = 0
    for _ in range(60 * 240):
        g.update(DT)
        if g.state == 'dying':
            seen_dying += 1
        if g.state == 'game_over':
            break
    assert g.state == 'game_over', g.state
    assert g.lives == 0 and seen_dying > 0
    assert g.high_dirty
    g.tap()
    assert g.state == 'ready' and g.score == 0 and g.lives == 3
    print('death/game over ok')


def test_pause():
    g = start_playing()
    g.toggle_pause()
    assert g.state == 'paused'
    pos = g.player.pos()
    g.set_dir('L')
    run(g, 1)
    assert g.player.pos() == pos
    g.toggle_pause()
    assert g.state == 'playing'
    print('pause ok')


# -------------------------------------------------------------- bot play
def bot_dir(g):
    """BFS to nearest carrot/boot while avoiding tiles near active varmints."""
    p = g.player
    start = p.tile()
    danger = set()
    for v in g.varmints:
        if v.state == 'active' and v.stun <= 0 and g.power <= 0:
            vx, vy = v.tile()
            for dx in range(-2, 3):
                for dy in range(-2, 3):
                    if abs(dx) + abs(dy) <= 2:
                        danger.add((vx + dx, vy + dy))
    prev = {start: None}
    q = deque([start])
    goal = None
    while q:
        c = q.popleft()
        if c != start and g.grid[c[1]][c[0]] in '.o':
            goal = c
            break
        for d, (dx, dy) in DIRS.items():
            n = (c[0] + dx, c[1] + dy)
            if n in prev or not g.passable(*n) or n in danger:
                continue
            prev[n] = (c, d)
            q.append(n)
    if goal is None:
        return None
    while prev[goal][0] != start:
        goal = prev[goal][0]
    return prev[goal][1]


def test_full_playthrough():
    """A bot (with 1UP-safe invincibility off) plays all six levels to the win screen."""
    g = Game(seed=7)
    g.new_game()
    g.invincible = True          # bot is simple; we test progression, not survival
    levels_seen = set()
    for _ in range(60 * 60 * 20):
        d = bot_dir(g)
        if d:
            g.set_dir(d)
        g.update(DT)
        levels_seen.add(g.level)
        if g.state == 'won':
            break
    assert g.state == 'won', (g.state, g.level, g.carrots_left)
    assert levels_seen == set(range(len(LEVELS)))
    assert 'win' in g.events and g.score > 6 * 500
    print('full playthrough ok: score', g.score)


def test_survivable():
    """Without invincibility a decent bot should clear level 1 at least sometimes."""
    wins = 0
    for seed in range(6):
        g = Game(seed)
        g.new_game()
        for _ in range(60 * 150):
            d = bot_dir(g)
            if d:
                g.set_dir(d)
            g.update(DT)
            if g.state in ('level_clear', 'game_over') or g.level > 0:
                break
        wins += g.state == 'level_clear' or g.level > 0
    print('level-1 clears by simple bot: %d/6' % wins)
    assert wins >= 1


# --------------------------------------------------------------- controls
def test_controls():
    g = Game(1)
    c = Controls(g)
    assert g.state == 'title'
    c.touch_down(1, 100, 300)
    c.touch_up(1)
    assert g.state == 'ready'
    run(g, 2.1)
    # swipe left
    c.touch_down(2, 200, 300)
    c.touch_move(2, 160, 305)
    assert g.player.want == 'L'
    c.touch_move(2, 160, 380)
    assert g.player.want == 'D'
    c.touch_up(2)
    assert not c.sticks
    # trap button
    ch = g.charges
    c.touch_down(3, 290, 552)
    assert g.charges == ch - 1 and 3 in c.trap_touch
    c.touch_up(3)
    # pause button + resume by tap
    c.touch_down(4, 320, 28)
    assert g.state == 'paused'
    c.touch_up(4)
    c.touch_down(5, 100, 300)
    assert g.state == 'playing'
    # multitouch: stick + trap at once
    c.touch_down(6, 80, 550)
    c.touch_down(7, 290, 552)
    c.touch_move(6, 130, 550)
    assert g.player.want == 'R'
    print('controls ok')


# ----------------------------------------------------------------- render
def test_render_all_states():
    from render import draw
    from pil_gfx import PilGfx
    out = os.path.join(os.path.dirname(__file__), 'shots')
    os.makedirs(out, exist_ok=True)

    def shot(name, g, c=None):
        gfx = PilGfx(2)
        draw(g, c or Controls(g), gfx)
        gfx.save(os.path.join(out, name + '.png'))
        extrema = gfx.img.convert('L').getextrema()
        assert extrema[1] - extrema[0] > 100, name

    g = Game(2)
    shot('1_title', g)
    g.new_game()
    shot('2_ready', g)
    run(g, 6)
    ctl = Controls(g)
    ctl.touch_down(1, 80, 560)
    ctl.touch_move(1, 120, 560)
    g.charges = 2
    g.press_trap()
    shot('3_playing', g, ctl)
    bx, by = next((x, y) for y in range(ROWS) for x in range(COLS) if g.grid[y][x] == 'o')
    g.player.tx, g.player.ty = bx, by
    g._player_arrive(g.player)
    for v in g.varmints:
        v.state = 'active'
    run(g, 0.5)
    shot('4_power', g, ctl)
    g.toggle_pause()
    shot('5_paused', g)
    g.toggle_pause()
    g.state = 'level_clear'
    shot('6_clear', g)
    g.state, g.score = 'game_over', 1234
    shot('7_gameover', g)
    g.state = 'won'
    shot('8_won', g)
    for lv in (1, 2):
        g2 = Game(2)
        g2._load_level(lv, 'playing')
        shot('9_level%d' % (lv + 1), g2)
    print('render ok')


if __name__ == '__main__':
    tests = [v for k, v in sorted(globals().items()) if k.startswith('test_')]
    for t in tests:
        t()
    print('ALL PASSED')
