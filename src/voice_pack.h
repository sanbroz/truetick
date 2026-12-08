/*
 * voice_pack.h
 *
 * Punjabi and Gurmukhi voices: a voice pack in the file system (/voice.pak), downloaded from the GitHub
 * release (voice-pa.pak, voice-gu.pak) or uploaded from the settings page. One pack at a time; built by
 * tools/voice/make_pack.py from tools/voice/pack-pa.txt or pack-gu.txt.
 *
 * File: "TTVP", u8 version (1), u8 language (LANG_PA / LANG_GU), u16 sample rate, u16 clip count,
 * u16 0, then per clip u32 offset and u32 length (bytes from the start of the file), then the clips:
 * mono 4-bit IMA ADPCM, low nibble first, as the built-in English clips. Clip numbers are the VP_* slots
 * below; a slot the language doesn't use has length 0.
 *
 * Time is said with the part of the day first, as people say it: "ਦੁਪਹਿਰ ਦੇ ਸਵਾ ਦੋ ਵੱਜੇ ਨੇ".
 *
 * Included from espclock4.cpp after chime.h.
 */

#pragma once

#define VOICE_PACK "/voice.pak"

enum {
  VP_NUM_1,                          // ਇੱਕ .. ਬਾਰਾਂ
  VP_SAVA = VP_NUM_1 + 12,           // ਸਵਾ (quarter past)
  VP_SADHE,                          // ਸਾੜ੍ਹੇ (half past)
  VP_PAUNE,                          // ਪੌਣੇ (quarter to)
  VP_PAUNA,                          // ਪੌਣਾ (quarter to one)
  VP_DEDH,                           // ਡੇਢ (half past one)
  VP_DHAI,                           // ਢਾਈ (half past two)
  VP_VAJA,                           // ਵੱਜਾ ਹੈ (one o'clock, ਡੇਢ, ਸਵਾ ਇੱਕ, ਪੌਣਾ ਇੱਕ)
  VP_VAJE,                           // ਵੱਜੇ ਨੇ
  VP_POD_DA,                         // part of the day, before ਵੱਜਾ: early morning (amrit vela), morning, noon, evening, night
  VP_POD_DE = VP_POD_DA + 5,         // ... before ਵੱਜੇ
  VP_DIN_DA = VP_POD_DE + 5,         // ਦਿਨ ਦਾ
  VP_RAAT_DA,                        // ਰਾਤ ਦਾ
  VP_ORD_1,                          // ਪਹਿਲਾ .. ਚੌਥਾ
  VP_PEHAR = VP_ORD_1 + 4,           // ਪਹਿਰ ਸ਼ੁਰੂ ਹੋ ਗਿਆ ਹੈ
  VP_LINE_SUNRISE,                   // ਸੂਰਜ ਚੜ੍ਹ ਪਿਆ ਹੈ (1st day pehar)
  VP_LINE_NOON,                      // ਦੁਪਹਿਰ ਹੋ ਗਈ ਹੈ (3rd day pehar)
  VP_LINE_SUNSET,                    // ਸੰਝ ਪੈ ਗਈ ਹੈ (1st night pehar)
  VP_LINE_MIDNIGHT,                  // ਅੱਧੀ ਰਾਤ ਹੋ ਗਈ ਹੈ (3rd night pehar)
  VP_LINE_LAST,                      // ਰਾਤ ਦਾ ਪਿਛਲਾ ਪਹਿਰ (4th night pehar)
  VP_AMRIT,                          // Gurmukhi: amrit vela
  VP_REHRAS,                         //   So Dar Rehras at sunset
  VP_SOHILA,                         //   Kirtan Sohila at bedtime
  VP_COUNT
};
enum { POD_AMRIT, POD_MORNING, POD_NOON, POD_EVENING, POD_NIGHT };

struct VpHeader { char magic[4]; uint8_t version, lang; uint16_t rate, count, pad; };

static int vp_lang = -2, vp_rate = 0;        // installed pack (-1 = none, -2 = not looked yet); set by vp_check()
static uint32_t vp_size = 0;

static bool vp_header_ok(const VpHeader& h) {
  return !memcmp(h.magic, "TTVP", 4) && h.version == 1 && (h.lang == LANG_PA || h.lang == LANG_GU) &&
         h.count >= VP_COUNT && h.count < 1000 && h.rate >= 4000 && h.rate <= 22050;
}

// Look at the installed pack: sets vp_lang / vp_rate. Done when first needed (most wakes never need it)
// and after a pack is written.
static void vp_check() {
  int lang = -1, rate = 0;
  uint32_t size = 0;
  File f = FILESYS.open(VOICE_PACK, "r");
  if (f) {
    VpHeader h;
    if (f.read((uint8_t*)&h, sizeof(h)) == sizeof(h) && vp_header_ok(h) && f.size() >= sizeof(h) + h.count * 8UL) {
      lang = h.lang; rate = h.rate; size = f.size();
    }
    f.close();
  }
  vp_rate = rate; vp_size = size; vp_lang = lang;
}

static bool vp_ready() {
  if (cparams.lang == LANG_EN) return false;
  if (vp_lang == -2) vp_check();
  return vp_lang >= 0 && vp_lang == cparams.lang;
}

// Load clips into RAM for chime_speak(). Slots with no audio are left out. Free with vp_free().
static int vp_load(const int* ids, int n, SpeechClip* out) {
  File f = FILESYS.open(VOICE_PACK, "r");
  if (!f) return 0;
  int k = 0;
  for (int i = 0; i < n; i++) {
    if (ids[i] < 0 || ids[i] >= VP_COUNT) continue;
    uint32_t ent[2];
    if (!f.seek(sizeof(VpHeader) + ids[i] * 8) || f.read((uint8_t*)ent, 8) != 8) continue;
    if (ent[1] == 0 || ent[1] > 64000 || ent[0] + ent[1] > f.size()) continue;
    uint8_t* buf = (uint8_t*)malloc(ent[1]);
    if (!buf) { debug("vp_load(): no memory for clip %d (%u bytes)", ids[i], (unsigned)ent[1]); continue; }
    if (!f.seek(ent[0]) || f.read(buf, ent[1]) != ent[1]) { free(buf); continue; }
    out[k++] = { buf, ent[1] };
  }
  f.close();
  return k;
}
static void vp_free(SpeechClip* c, int n) { for (int i = 0; i < n; i++) free((void*)c[i].data); }

// Part of the day for the local hour (0-23); -1 when the hour isn't known (not synced since power-on)
static int vp_part_of_day(int hour24) {
  if (hour24 < 0) return -1;
  int amrit = sun_in_amrit_vela();
  if (amrit == 1) return POD_AMRIT;
  if (amrit == -1 && hour24 >= 3 && hour24 < 5) return POD_AMRIT;
  if (amrit == 0 && hour24 < 5) return POD_NIGHT;
  if (hour24 >= 5 && hour24 < 12) return POD_MORNING;
  if (hour24 >= 12 && hour24 < 16) return POD_NOON;
  if (hour24 >= 16 && hour24 < 19) return POD_EVENING;
  return POD_NIGHT;
}

// The spoken time: quarter 1..4 (4 = the hour), hour 1..12 just begun, hour24 its 0-23 form.
// Writes up to 4 slots, returns the count.
static int vp_time_phrase(int quarter, int hour, int hour24, int* ids) {
  int pod = vp_part_of_day(hour24);
  int n = 0;
  bool one;                                      // singular: "ਦਾ ... ਵੱਜਾ ਹੈ"
  int words[2], nw = 0;
  if (quarter == 4) { one = hour == 1; words[nw++] = VP_NUM_1 + hour - 1; }
  else if (quarter == 1) { one = hour == 1; words[nw++] = VP_SAVA; words[nw++] = VP_NUM_1 + hour - 1; }
  else if (quarter == 2) {
    if (hour == 1) { one = true; words[nw++] = VP_DEDH; }
    else if (hour == 2) { one = false; words[nw++] = VP_DHAI; }
    else { one = false; words[nw++] = VP_SADHE; words[nw++] = VP_NUM_1 + hour - 1; }
  } else {
    int next = hour % 12 + 1;
    one = next == 1;
    words[nw++] = one ? VP_PAUNA : VP_PAUNE;
    words[nw++] = VP_NUM_1 + next - 1;
  }
  if (pod >= 0) ids[n++] = (one ? VP_POD_DA : VP_POD_DE) + pod;
  for (int i = 0; i < nw; i++) ids[n++] = words[i];
  ids[n++] = one ? VP_VAJA : VP_VAJE;
  return n;
}

// What is said at the start of a pehar or at a nitnem time (EV_* kinds, sun.h). Up to 6 slots.
static int vp_event_phrase(int kind, int* ids) {
  int n = 0;
  if (kind == EV_SOHILA) { ids[n++] = VP_SOHILA; return n; }
  bool day = kind < EV_NIGHT1;
  int k = day ? kind - EV_DAY1 : kind - EV_NIGHT1;   // 0..3
  if (cparams.pehars) {
    static const int8_t day_line[4] = { VP_LINE_SUNRISE, -1, VP_LINE_NOON, -1 };
    static const int8_t night_line[4] = { VP_LINE_SUNSET, -1, VP_LINE_MIDNIGHT, VP_LINE_LAST };
    int line = day ? day_line[k] : night_line[k];
    if (line >= 0) ids[n++] = line;
    ids[n++] = day ? VP_DIN_DA : VP_RAAT_DA;
    ids[n++] = VP_ORD_1 + k;
    ids[n++] = VP_PEHAR;
  }
  if (cparams.lang == LANG_GU && !day && k == 3 && cparams.amrit) ids[n++] = VP_AMRIT;
  if (cparams.lang == LANG_GU && !day && k == 0 && cparams.rehras) ids[n++] = VP_REHRAS;
  return n;
}

// Say a list of slots from the pack over the bells; false if nothing could be loaded (no pack)
static bool vp_say(const int* ids, int n, float vol) {
  if (!vp_ready() || n <= 0) return false;
  SpeechClip c[SPEECH_MAX];
  int k = vp_load(ids, min(n, SPEECH_MAX), c);
  if (k == 0) return false;
  chime_speak_clips(c, k, vp_rate, vol);
  vp_free(c, k);
  return true;
}

static bool vp_say_time(int quarter, int hour, int hour24, float vol) {
  int ids[4];
  int n = vp_time_phrase(quarter, hour, hour24, ids);
  return vp_say(ids, n, vol);
}

static bool vp_say_event(int kind, float vol) {
  int ids[6];
  int n = vp_event_phrase(kind, ids);
  return vp_say(ids, n, vol);
}
