/*
 * voice.h
 *
 * Spoken help through the chime speaker: short prerecorded English clips (src/voice_clips.h, built by
 * tools/voice/make_voice.ps1) for moments when the user is at the clock - first setup, the config button,
 * battery change, SET mode. Nothing is spoken on background wakes (syncs, chimes), so it costs no battery
 * while the clock runs by itself.
 *
 * Clips are 11025 Hz 4-bit IMA ADPCM, played at the chime rate (22050 Hz) with linear interpolation.
 * Spoken only when a speaker is chosen (Chimes), Spoken help is on, and it isn't quiet hours.
 * First setup is the exception: with no settings yet it tries the I2S amp on boards with no DAC output (T-Beam),
 * which is harmless when none is fitted. Elsewhere a PAM8302 may sit on GPIO26, and the I2S bit clock would buzz in it.
 * Speech stops at once when a button is pressed or the SET switch moves, so it never holds up the user.
 *
 * Included from espclock4.cpp after chime.h.
 */

#pragma once

static const int8_t VOICE_IDX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t VOICE_STEPS[89] = {
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
  107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
  876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
  5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
  27086, 29794, 32767 };

// Would a clip be spoken now? (mode: the output to use, CHIME_OUT_OFF = no)
static int voice_output(bool first_setup = false) {
  if (first_setup) return cparams.chime_out ? cparams.chime_out : bd.dac ? CHIME_OUT_OFF : CHIME_OUT_I2S;
  if (!cparams.voice || cparams.chime_out == CHIME_OUT_OFF) return CHIME_OUT_OFF;
  time_t now = time(NULL);
  if (now > 1600000000L) {
    struct tm lt;
    localtime_r(&now, &lt);
    if (in_quiet_hours(lt.tm_hour)) return CHIME_OUT_OFF;
  }
  return cparams.chime_out;
}

static bool retro_set_switch();
static int retro_buttons();
static bool retro_dbg_pending();
static bool retro_session = false;           // CPU-side SET handling running (retro.h; defined here for the interrupt check)

// The user did something: stop talking
static bool voice_interrupted(bool set0) {
  if (bd.cfgbtn >= 0 && digitalRead(bd.cfgbtn) == LOW) return true;
  return retro_session && (retro_buttons() || retro_dbg_pending() || retro_set_switch() != set0);
}

// Speak a clip (blocks while it plays, until a button is pressed). Reuses an audio session that is already open (SET mode beeps).
void voice_say(int id, bool first_setup) {
  if (id < 0 || id >= VOICE_COUNT) return;
  int mode = voice_output(first_setup);
  if (mode == CHIME_OUT_OFF) return;
  bool own = chime_out_mode == CHIME_OUT_OFF;
  if (own && !chime_audio_begin(mode)) return;
  debug("voice: clip %d", id);
  const VoiceClip& c = VOICE_CLIPS[id];
  float vol = max(cparams.chime_vol, 30) / 100.0f * 0.8f;
  static int16_t buf[256 * 2];
  int pred = 0, idx = 0, prev = 0, n = 0;
  bool set0 = retro_session && retro_set_switch();
  bool held = bd.cfgbtn >= 0 && digitalRead(bd.cfgbtn) == LOW;   // still held from the press that woke us: wait for release
  for (uint32_t i = 0; i < c.bytes * 2; i++) {
    uint8_t code = (c.data[i >> 1] >> ((i & 1) * 4)) & 0x0f;
    int step = VOICE_STEPS[idx];
    int d = step >> 3;
    if (code & 4) d += step;
    if (code & 2) d += step >> 1;
    if (code & 1) d += step >> 2;
    pred = constrain(code & 8 ? pred - d : pred + d, -32768, 32767);
    idx = constrain(idx + VOICE_IDX[code & 7], 0, 88);
    int s2[2] = { (prev + pred) / 2, pred };                 // 11025 -> 22050 Hz
    prev = pred;
    for (int k = 0; k < 2; k++) {
      float s = s2[k] * vol;
      int32_t out = chime_out_mode == CHIME_OUT_DAC ? constrain((int32_t)(32768.0f + s), 0, 65535) & 0xFF00 : (int32_t)s;
      buf[2 * n] = buf[2 * n + 1] = (int16_t)out;
      if (++n == 256) {
        size_t written;
        i2s_write(I2S_NUM_0, buf, sizeof(buf), &written, portMAX_DELAY);
        n = 0;
        if (held) held = digitalRead(bd.cfgbtn) == LOW;
        else if (voice_interrupted(set0)) { debug("voice: interrupted"); i = c.bytes * 2; break; }
      }
    }
  }
  if (n) {
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
  }
  if (own) chime_audio_end();
}
