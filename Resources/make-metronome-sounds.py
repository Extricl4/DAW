import numpy as np, wave, struct
sr = 48000
rng = np.random.default_rng(7)

def tone(freqs, length, peak, attack=0.0004):
    n = int(length * sr); t = np.arange(n) / sr
    y = np.zeros(n)
    for f, amp, tau in freqs:
        y += amp * np.sin(2 * np.pi * f * t) * np.exp(-t / tau)
    # the strike: a very short, bright noise tick at the very start
    noise = rng.standard_normal(n)
    noise = np.diff(noise, prepend=0.0)                     # high-passed
    y += 0.35 * noise * np.exp(-t / 0.00035)
    env = np.clip(t / attack, 0, 1)                         # no DC step at the start
    y *= env
    fade = np.ones(n); m = int(0.004 * sr); fade[-m:] = np.linspace(1, 0, m)
    y *= fade
    return y / np.max(np.abs(y)) * peak

# beat: a woodblock-like click (two inharmonic modes, short)
click  = tone([(1500, 1.0, 0.010), (3950, 0.45, 0.004), (7100, 0.15, 0.0015)], 0.060, 0.50)
# accent: a clear, higher note (a fifth up), brighter and longer, louder
accent = tone([(2250, 1.0, 0.022), (4500, 0.30, 0.008), (5930, 0.30, 0.004), (10200, 0.10, 0.0015)], 0.110, 0.89)

def save(name, y):
    with wave.open(name, 'wb') as w:
        w.setnchannels(1); w.setsampwidth(3); w.setframerate(sr)
        d = np.clip(np.round(y * 8388607), -8388608, 8388607).astype(np.int32)
        w.writeframes(b''.join(struct.pack('<i', int(v))[:3] for v in d))
save('metronome-click.wav', click)
save('metronome-accent.wav', accent)

# a preview: two bars of 4/4 at 120 BPM, accent on beat 1
bars, bpm = 2, 120
n = int(sr * 60 / bpm * 4 * bars) + int(0.2 * sr)
out = np.zeros(n)
for b in range(4 * bars):
    s = int(b * 60 / bpm * sr); x = accent if b % 4 == 0 else click
    out[s:s + len(x)] += x
with wave.open('metronome-preview.wav', 'wb') as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr)
    w.writeframes((np.clip(out, -1, 1) * 32767).astype('<i2').tobytes())
print(len(click), len(accent), np.max(np.abs(click)), np.max(np.abs(accent)))
