# Recording the Punjabi and Gurmukhi voices

The clock builds each spoken time from short recordings joined together, for example
`POD_DE_NOON` + `SAVA` + `NUM_2` + `VAJE` = "ਦੁਪਹਿਰ ਦੇ · ਸਵਾ · ਦੋ · ਵੱਜੇ ਨੇ". Each voice is one file
on the clock (a voice pack), built from one folder of recordings.

## Audio specs

- **Format:** WAV, 16-bit PCM. Mono is best; stereo is mixed down. Any sample rate (44.1 or 48 kHz is fine).
- **One file per row below**, named exactly as in the first column (`NUM_1.wav`, `SAVA.wav`, ...), all in one folder.
- **Silence:** leave a little before and after each word. The builder trims it, adds a short tail and
  evens out the loudness, so you don't need to edit or normalise.
- **Level:** speak at a normal level, close to the mic, in a quiet room. Avoid clipping (peaks hitting the top)
  and keep background noise low: hum and hiss get louder when the builder normalises each clip.
- **Delivery:** say each word the way it sounds in the middle of the sentence, not as a slow list item.
  Keep the same voice, distance and speed for all of them so the joins sound natural. The best way is to
  read the whole sentence and cut out the word.
- **Length:** the clock's file storage holds about **150 KB** of voice, which is about **37 seconds** for the whole pack.
  Single words should be about 0.3-0.6 s, the pehar lines about 1-1.5 s, and the nitnem lines about 3-4 s.
- The builder converts everything to 8 kHz, 4-bit ADPCM (about 4 KB per second), the same quality as a phone call.

## Wording

Slots marked (none) stay silent: no recording needed. Shared words (the numbers, ਸਵਾ, ਸਾਢੇ, ...) can be the
same recording in both folders. Want different wording? Change it in `pack-pa.txt` / `pack-gu.txt`: the
text there is for reference, and only the recordings are used.

| File | ਪੰਜਾਬੀ (Traditional Punjabi) | ਗੁਰਮੁਖੀ (Sikh Gurmukhi) | Used for |
|---|---|---|---|
| `NUM_1.wav` | ਇੱਕ | ਇੱਕ | hour number |
| `NUM_2.wav` | ਦੋ | ਦੋ | hour number |
| `NUM_3.wav` | ਤਿੰਨ | ਤਿੰਨ | hour number |
| `NUM_4.wav` | ਚਾਰ | ਚਾਰ | hour number |
| `NUM_5.wav` | ਪੰਜ | ਪੰਜ | hour number |
| `NUM_6.wav` | ਛੇ | ਛੇ | hour number |
| `NUM_7.wav` | ਸੱਤ | ਸੱਤ | hour number |
| `NUM_8.wav` | ਅੱਠ | ਅੱਠ | hour number |
| `NUM_9.wav` | ਨੌਂ | ਨੌਂ | hour number |
| `NUM_10.wav` | ਦਸ | ਦਸ | hour number |
| `NUM_11.wav` | ਗਿਆਰਾਂ | ਗਿਆਰਾਂ | hour number |
| `NUM_12.wav` | ਬਾਰਾਂ | ਬਾਰਾਂ | hour number |
| `SAVA.wav` | ਸਵਾ | ਸਵਾ | quarter past |
| `SADHE.wav` | ਸਾਢੇ | ਸਾਢੇ | half past |
| `PAUNE.wav` | ਪੌਣੇ | ਪੌਣੇ | quarter to |
| `PAUNA.wav` | ਪੌਣਾ | ਪੌਣਾ | quarter to one |
| `DEDH.wav` | ਡੇਢ | ਡੇਢ | 1:30 |
| `DHAI.wav` | ਢਾਈ | ਢਾਈ | 2:30 |
| `VAJA.wav` | ਵੱਜਾ ਹੈ। | ਵੱਜਾ ਹੈ ਜੀ। | "o'clock", one (singular) |
| `VAJE.wav` | ਵੱਜੇ ਨੇ। | ਵੱਜੇ ਹਨ ਜੀ। | "o'clock", 2-12 |
| `POD_DA_AMRIT.wav` | ਤੜਕੇ ਦਾ | ਅੰਮ੍ਰਿਤ ਵੇਲੇ ਦਾ | part of day, before ਵੱਜਾ |
| `POD_DA_MORNING.wav` | ਸਵੇਰ ਦਾ | ਪ੍ਰਭਾਤ ਦਾ | part of day, before ਵੱਜਾ |
| `POD_DA_NOON.wav` | ਦੁਪਹਿਰ ਦਾ | ਦੁਪਹਿਰ ਦਾ | part of day, before ਵੱਜਾ |
| `POD_DA_EVENING.wav` | ਸ਼ਾਮ ਦਾ | ਸੰਧਿਆ ਦਾ | part of day, before ਵੱਜਾ |
| `POD_DA_NIGHT.wav` | ਰਾਤ ਦਾ | ਰੈਣ ਦਾ | part of day, before ਵੱਜਾ |
| `POD_DE_AMRIT.wav` | ਤੜਕੇ ਦੇ | ਅੰਮ੍ਰਿਤ ਵੇਲੇ ਦੇ | part of day, before ਵੱਜੇ |
| `POD_DE_MORNING.wav` | ਸਵੇਰ ਦੇ | ਪ੍ਰਭਾਤ ਦੇ | part of day, before ਵੱਜੇ |
| `POD_DE_NOON.wav` | ਦੁਪਹਿਰ ਦੇ | ਦੁਪਹਿਰ ਦੇ | part of day, before ਵੱਜੇ |
| `POD_DE_EVENING.wav` | ਸ਼ਾਮ ਦੇ | ਸੰਧਿਆ ਦੇ | part of day, before ਵੱਜੇ |
| `POD_DE_NIGHT.wav` | ਰਾਤ ਦੇ | ਰੈਣ ਦੇ | part of day, before ਵੱਜੇ |
| `DIN_DA.wav` | ਦਿਨ ਦਾ | ਦਿਨ ਦਾ | pehar: of the day |
| `RAAT_DA.wav` | ਰਾਤ ਦਾ | ਰੈਣ ਦਾ | pehar: of the night |
| `ORD_1.wav` | ਪਹਿਲਾ | ਪਹਿਲਾ | pehar number |
| `ORD_2.wav` | ਦੂਜਾ | ਦੂਜਾ | pehar number |
| `ORD_3.wav` | ਤੀਜਾ | ਤੀਜਾ | pehar number |
| `ORD_4.wav` | ਚੌਥਾ | ਚੌਥਾ | pehar number |
| `PEHAR.wav` | ਪਹਿਰ ਸ਼ੁਰੂ ਹੋ ਗਿਆ ਹੈ। | ਪਹਿਰ ਆਰੰਭ ਹੋਇਆ ਹੈ। | pehar: has begun |
| `LINE_SUNRISE.wav` | ਸੂਰਜ ਚੜ੍ਹ ਪਿਆ ਹੈ। | ਪ੍ਰਭਾਤ ਹੋਈ ਹੈ। | said before the pehar |
| `LINE_NOON.wav` | ਦੁਪਹਿਰ ਹੋ ਗਈ ਹੈ। | ਦੁਪਹਿਰ ਹੋਈ ਹੈ। | said before the pehar |
| `LINE_SUNSET.wav` | ਸੰਝ ਪੈ ਗਈ ਹੈ। | ਸੰਧਿਆ ਹੋਈ ਹੈ। | said before the pehar |
| `LINE_MIDNIGHT.wav` | ਅੱਧੀ ਰਾਤ ਹੋ ਗਈ ਹੈ। | ਅੱਧੀ ਰੈਣ ਹੋਈ ਹੈ। | said before the pehar |
| `LINE_LAST.wav` | ਰਾਤ ਦਾ ਪਿਛਲਾ ਪਹਿਰ ਹੈ। | (none) | said before the pehar |
| `AMRIT.wav` | (none) | ਅੰਮ੍ਰਿਤ ਵੇਲਾ ਹੈ। ਨਾਮ ਸਿਮਰਨ ਤੇ ਸਵੇਰ ਦੇ ਨਿਤਨੇਮ ਦਾ ਵੇਲਾ ਹੈ। | nitnem |
| `REHRAS.wav` | (none) | ਸੋ ਦਰੁ ਰਹਿਰਾਸ ਸਾਹਿਬ ਦੇ ਪਾਠ ਦਾ ਵੇਲਾ ਹੈ। | nitnem |
| `SOHILA.wav` | (none) | ਸੋਹਿਲਾ ਸਾਹਿਬ ਦੇ ਪਾਠ ਦਾ ਵੇਲਾ ਹੈ। | nitnem |

Parts of the day: AMRIT = early morning (the last pehar of the night, or 3-5 am without a location), MORNING
5-12, NOON 12-4 pm, EVENING 4-7 pm, NIGHT after 7 pm.

### How the clock joins them

| Time | Clips |
|---|---|
| 2:00 pm | `POD_DE_NOON` `NUM_2` `VAJE` |
| 1:00 pm | `POD_DA_NOON` `NUM_1` `VAJA` |
| 2:15 pm | `POD_DE_NOON` `SAVA` `NUM_2` `VAJE` |
| 1:30 pm | `POD_DA_NOON` `DEDH` `VAJA` |
| 2:30 pm | `POD_DE_NOON` `DHAI` `VAJE` |
| 5:30 pm | `POD_DE_EVENING` `SADHE` `NUM_5` `VAJE` |
| 5:45 pm | `POD_DE_EVENING` `PAUNE` `NUM_6` `VAJE` |
| 12:45 pm | `POD_DA_NOON` `PAUNA` `NUM_1` `VAJA` |
| sunrise | bell x1, `LINE_SUNRISE` `DIN_DA` `ORD_1` `PEHAR` |
| 4th night pehar | bell x4, `LINE_LAST` `RAAT_DA` `ORD_4` `PEHAR` (+ `AMRIT` in Gurmukhi) |
| sunset (Gurmukhi) | bell x1, `LINE_SUNSET` `RAAT_DA` `ORD_1` `PEHAR` `REHRAS` |
| bedtime (Gurmukhi) | soft bell, `SOHILA` |

## Building the pack

From `tools\voice`:

```
python make_pack.py pack-pa.txt --wav D:\recordings\pa
python make_pack.py pack-gu.txt --wav D:\recordings\gu
```

This writes `release\voice-pa.pak` and `release\voice-gu.pak` and lists any missing files.
If a pack comes out over 150 KB (a slow speaker), add `--rate 6000 --pause 200`: 6 kHz instead of 8 kHz
(a little less clear, about 3 KB per second) and pauses inside a clip cut to 200 ms. The current packs:
Punjabi from Seema's recordings at 8 kHz (108 KB), Gurmukhi from Daljit's with `--rate 6000 --pause 200` (147 KB).
To try one on the clock: settings page, Chimes, Voice, "Or upload a voice file". Attach both files to each
GitHub release so "Get the voice" can download them.
