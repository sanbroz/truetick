"""Build a Punjabi or Gurmukhi voice pack (voice-pa.pak / voice-gu.pak) for src/voice_pack.h.

  python make_pack.py pack-pa.txt --wav DIR [--out ../../release/voice-pa.pak] [--rate HZ] [--pause MS]

Builds from recordings: DIR/<SLOT>.wav for every slot with text (WAV, 16-bit, mono or stereo, any rate; see
RECORDING.md). Each is trimmed, normalised, resampled to 8000 Hz and packed as 4-bit IMA ADPCM (about 4 KB
per second).
--rate HZ packs at another sample rate (4000-22050; default 8000): 6000 fits a slow speaker in the clock's
room at a little less clarity (about 3 KB per second). --pause MS shortens pauses inside a clip to MS.
"""
import argparse, os, struct, sys, wave
from make_voice import adpcm

SLOTS = ([f'NUM_{i}' for i in range(1, 13)] + ['SAVA', 'SADHE', 'PAUNE', 'PAUNA', 'DEDH', 'DHAI', 'VAJA', 'VAJE'] +
         [f'POD_{a}_{p}' for a in ('DA', 'DE') for p in ('AMRIT', 'MORNING', 'NOON', 'EVENING', 'NIGHT')] +
         ['DIN_DA', 'RAAT_DA'] + [f'ORD_{i}' for i in range(1, 5)] + ['PEHAR'] +
         ['LINE_SUNRISE', 'LINE_NOON', 'LINE_SUNSET', 'LINE_MIDNIGHT', 'LINE_LAST', 'AMRIT', 'REHRAS', 'SOHILA'])
assert len(SLOTS) == 45, len(SLOTS)   # VP_COUNT in src/voice_pack.h
LANGS = {'pa': 1, 'gu': 2}
RATE = 8000
PAUSE_MS = 0

def read_lines(path):
    d = {}
    for line in open(path, encoding='utf-8'):
        line = line.rstrip('\n')
        if line.strip() and not line.startswith('#'):
            k, v = line.split('|', 1)
            d[k.strip()] = v.strip()
    return d


def load(path):
    with wave.open(path) as w:
        if w.getsampwidth() != 2: sys.exit(f'{path}: save it as 16-bit PCM WAV')
        ch, rate = w.getnchannels(), w.getframerate()
        raw = w.readframes(w.getnframes())
    s = list(struct.unpack('<%dh' % (len(raw) // 2), raw))
    if ch > 1: s = [sum(s[i:i + ch]) / ch for i in range(0, len(s) - ch + 1, ch)]   # stereo -> mono
    # resample to RATE (linear; the models' output has little above 4 kHz worth keeping anyway), after a
    # simple low-pass so nothing folds back
    if rate != RATE:
        k = max(1, round(rate / RATE / 1.2))
        if k > 1:
            acc, out = 0, []
            for i, v in enumerate(s):
                acc += v
                if i >= k: acc -= s[i - k]
                out.append(acc / k)
            s = out
        n = int(len(s) * RATE / rate)
        r = []
        for i in range(n):
            t = i * rate / RATE
            j = int(t); f = t - j
            a = s[j]; b = s[j + 1] if j + 1 < len(s) else a
            r.append(a + (b - a) * f)
        s = r
    thr = 0.04 * max(1, max(abs(v) for v in s))
    a = next((i for i, v in enumerate(s) if abs(v) > thr), 0)
    b = len(s) - next((i for i, v in enumerate(reversed(s)) if abs(v) > thr), 0)
    s = s[max(0, a - int(0.02 * RATE)):min(len(s), b + int(0.06 * RATE))]   # trim silence, short tail
    if PAUSE_MS:   # shorten pauses inside the clip: quiet 10 ms frames beyond PAUSE_MS in a row are cut
        fr, keep = RATE // 100, PAUSE_MS // 10
        frames = [s[i:i + fr] for i in range(0, len(s), fr)]
        quiet = [max(abs(v) for v in f) < thr * 2 for f in frames]
        out, run = [], []
        for f, q in zip(frames, quiet):
            if q: run.append(f); continue
            if len(run) > keep: run = run[:keep // 2] + run[-(keep - keep // 2):]
            for x in run: out.extend(x)
            run = []; out.extend(f)
        for x in run: out.extend(x)
        s = out
    peak = max(1, max(abs(v) for v in s))
    g = 29000 / peak
    return [int(v * g) for v in s]


def main():
    global RATE, PAUSE_MS
    ap = argparse.ArgumentParser()
    ap.add_argument('lines')
    ap.add_argument('--out')
    ap.add_argument('--wav', required=True)
    ap.add_argument('--rate', type=int, default=8000)
    ap.add_argument('--pause', type=int, default=0)
    a = ap.parse_args()
    if not 4000 <= a.rate <= 22050: sys.exit('--rate: 4000-22050')
    RATE, PAUSE_MS = a.rate, a.pause
    here = os.path.dirname(os.path.abspath(__file__))
    lines = read_lines(a.lines)
    lang = lines.pop('LANG')
    missing = [k for k in SLOTS if k not in lines]
    if missing: sys.exit(f'missing slots: {missing}')
    out = a.out or os.path.join(here, '..', '..', 'release', f'voice-{lang}.pak')
    need = [k for k in SLOTS if lines[k] and not os.path.exists(os.path.join(a.wav, k + '.wav'))]
    if need: sys.exit('no recording for: ' + ', '.join(need))
    clips = [bytes(adpcm(load(os.path.join(a.wav, k + '.wav')))) if lines[k] else b'' for k in SLOTS]
    hdr = struct.pack('<4sBBHHH', b'TTVP', 1, LANGS[lang], RATE, len(SLOTS), 0)
    off = len(hdr) + 8 * len(SLOTS)
    table, data = b'', b''
    for c in clips:
        table += struct.pack('<II', off + len(data) if c else 0, len(c))
        data += c
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    open(out, 'wb').write(hdr + table + data)
    secs = len(data) * 2 / RATE
    print(f'{len(SLOTS)} slots, {len(hdr + table + data)} bytes, {secs:.1f} s of speech -> {out}')
    if len(hdr + table + data) > 150000:
        print('warning: over 150 KB; the clock may not have room for it. Speak a little faster or trim pauses.')


if __name__ == '__main__':
    main()
