"""Synthesises the tiny retro sound effects into sounds/*.wav (no assets needed)."""
import math
import os
import struct
import wave

RATE = 22050
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sounds')


def tone(freq, dur, vol=0.35, shape='square', slide=0.0):
    n = int(RATE * dur)
    out, phase = [], 0.0
    for i in range(n):
        f = freq + slide * i / n
        phase += f / RATE
        if shape == 'square':
            v = 1.0 if (phase % 1.0) < 0.5 else -1.0
        elif shape == 'noise':
            v = ((i * 1103515245 + 12345) >> 8 & 0xFFFF) / 32768.0 - 1.0
        else:
            v = math.sin(2 * math.pi * phase)
        env = min(1.0, i / 120) * (1.0 - i / n)
        out.append(v * vol * env)
    return out


def save(name, samples):
    os.makedirs(OUT, exist_ok=True)
    with wave.open(os.path.join(OUT, name + '.wav'), 'wb') as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b''.join(struct.pack('<h', int(max(-1, min(1, s)) * 32000)) for s in samples))


def seq(*parts):
    r = []
    for p in parts:
        r += p
    return r


save('carrot', tone(880, 0.045, 0.25))
save('power', seq(*[tone(f, 0.07) for f in (392, 523, 659, 784, 1047)]))
save('stomp', seq(tone(600, 0.06, slide=-300), tone(300, 0.08, slide=500)))
save('die', tone(700, 0.9, 0.4, slide=-620))
save('trap', seq(tone(180, 0.09, 0.5, 'noise'), tone(140, 0.08, 0.4)))
save('drop', tone(300, 0.07, 0.3, slide=-120))
save('clear', seq(*[tone(f, 0.12) for f in (523, 659, 784, 1047)]))
save('start', seq(*[tone(f, 0.1) for f in (392, 392, 523)]))
save('extra', seq(*[tone(f, 0.08) for f in (659, 784, 1047, 1319)]))
save('over', seq(*[tone(f, 0.2, 0.35) for f in (392, 330, 262)], tone(196, 0.5, 0.35, slide=-60)))
save('win', seq(*[tone(f, 0.13) for f in (523, 659, 784, 1047, 784, 1047, 1319)]))
print('sounds written to', OUT)
