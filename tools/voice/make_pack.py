"""Build a Punjabi or Gurmukhi voice pack (voice-pa.pak / voice-gu.pak) for src/voice_pack.h.

  python make_pack.py pack-pa.txt [--out ../../release/voice-pa.pak] [--wav DIR] [--rate HZ]

Each slot's text is spoken by AI4Bharat Indic Parler-TTS (runs on this PC; the first run downloads the
model from Hugging Face), cached as a WAV in wav-<lang>/ so a rebuild only speaks changed lines, then
trimmed, normalised, resampled to 8000 Hz and packed as 4-bit IMA ADPCM (about 4 KB per second).
--wav DIR builds from your own recordings instead (DIR/<SLOT>.wav: WAV, 16-bit, mono or stereo, any
rate; see RECORDING.md). Every slot with text needs a file; add --tts to have the model speak missing ones.
--rate HZ packs at another sample rate (4000-22050; default 8000): 6000 fits a slow speaker in the clock's
room at a little less clarity (about 3 KB per second). --pause MS shortens pauses inside a clip to MS.
"""
import argparse, hashlib, os, struct, sys, wave
from make_voice import adpcm

SLOTS = ([f'NUM_{i}' for i in range(1, 13)] + ['SAVA', 'SADHE', 'PAUNE', 'PAUNA', 'DEDH', 'DHAI', 'VAJA', 'VAJE'] +
         [f'POD_{a}_{p}' for a in ('DA', 'DE') for p in ('AMRIT', 'MORNING', 'NOON', 'EVENING', 'NIGHT')] +
         ['DIN_DA', 'RAAT_DA'] + [f'ORD_{i}' for i in range(1, 5)] + ['PEHAR'] +
         ['LINE_SUNRISE', 'LINE_NOON', 'LINE_SUNSET', 'LINE_MIDNIGHT', 'LINE_LAST', 'AMRIT', 'REHRAS', 'SOHILA'])
assert len(SLOTS) == 45, len(SLOTS)   # VP_COUNT in src/voice_pack.h
LANGS = {'pa': 1, 'gu': 2}
RATE = 8000
PAUSE_MS = 0
SPEAKER = ("Divjot speaks in a calm, clear and warm voice at a moderate pace. The recording is very clear, "
           "with no background noise.")


def read_lines(path):
    d = {}
    for line in open(path, encoding='utf-8'):
        line = line.rstrip('\n')
        if line.strip() and not line.startswith('#'):
            k, v = line.split('|', 1)
            d[k.strip()] = v.strip()
    return d


class Tts:
    def __init__(self):
        import torch
        from parler_tts import ParlerTTSForConditionalGeneration
        from transformers import AutoTokenizer
        self.torch = torch
        name = 'ai4bharat/indic-parler-tts'
        self.dev = 'cuda' if torch.cuda.is_available() else 'cpu'
        self.model = ParlerTTSForConditionalGeneration.from_pretrained(name).to(self.dev)
        self.tok = AutoTokenizer.from_pretrained(name)
        self.desc_tok = AutoTokenizer.from_pretrained(self.model.config.text_encoder._name_or_path)
        self.rate = self.model.config.sampling_rate

    def say(self, text, path):
        self.torch.manual_seed(1)
        d = self.desc_tok(SPEAKER, return_tensors='pt').to(self.dev)
        p = self.tok(text, return_tensors='pt').to(self.dev)
        with self.torch.no_grad():
            a = self.model.generate(input_ids=d.input_ids, attention_mask=d.attention_mask,
                                    prompt_input_ids=p.input_ids, prompt_attention_mask=p.attention_mask)
        x = a.cpu().numpy().squeeze()
        pcm = (x.clip(-1, 1) * 32767).astype('<i2').tobytes()
        with wave.open(path, 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(self.rate); w.writeframes(pcm)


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
    ap.add_argument('--wav')
    ap.add_argument('--tts', action='store_true')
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
    cache = os.path.join(here, f'wav-{lang}')
    os.makedirs(cache, exist_ok=True)
    out = a.out or os.path.join(here, '..', '..', 'release', f'voice-{lang}.pak')
    if a.wav and not a.tts:
        need = [k for k in SLOTS if lines[k] and not os.path.exists(os.path.join(a.wav, k + '.wav'))]
        if need: sys.exit('no recording for: ' + ', '.join(need))
    tts = None
    clips = []
    for k in SLOTS:
        text = lines[k]
        if not text:
            clips.append(b''); continue
        own = a.wav and os.path.join(a.wav, k + '.wav')
        if own and os.path.exists(own):
            path = own
        else:
            path = os.path.join(cache, f'{k}-{hashlib.sha1((SPEAKER + text).encode()).hexdigest()[:8]}.wav')
            if not os.path.exists(path):
                if tts is None:
                    print('loading Indic Parler-TTS...'); tts = Tts()
                print(f'  {k}: {text}')
                tts.say(text, path)
        clips.append(bytes(adpcm(load(path))))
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
