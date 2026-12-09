/*
 * voice.h
 *
 * Spoken help through the chime speaker: short prerecorded English clips (src/voice_clips.h, built by
 * tools/voice/make_voice.ps1) for moments when the user is at the clock - first setup, the config button,
 * battery change, SET mode. Nothing is spoken on background wakes (syncs, chimes), so it costs no battery
 * while the clock runs by itself.
 *
 * Clips are VOICE_RATE (8000 Hz) 4-bit IMA ADPCM, played at the chime rate (22050 Hz) with linear interpolation.
 * Spoken only when a speaker is chosen (Chimes), Spoken help is on, and it isn't quiet hours.
 * First setup is the exception: with no settings yet it tries the I2S amp on boards with no DAC output (T-Beam),
 * which is harmless when none is fitted. Elsewhere a PAM8302 may sit on GPIO26, and the I2S bit clock would buzz in it.
 * Speech stops at once when a button is pressed or the SET switch moves, so it never holds up the user.
 *
 * Included from espclock4.cpp after chime.h.
 */

#pragma once

// ADPCM tables VOICE_IDX and VOICE_STEPS: chime.h (shared with spoken chimes)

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
  uint32_t ph = 0;                                           // 16.16 position between prev and pred
  const uint32_t rstep = ((uint32_t)VOICE_RATE << 16) / CHIME_RATE;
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
    for (; ph < 65536; ph += rstep) {                        // VOICE_RATE -> 22050 Hz, linear
      float s = (prev + (int32_t)(((int64_t)(pred - prev) * ph) >> 16)) * vol;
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
    ph -= 65536;
    prev = pred;
  }
  if (n) {
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
  }
  if (own) chime_audio_end();
}

// Two clips back to back in one audio session (no amplifier click between them); a button press skips the second
void voice_say2(int a, int b) {
  int mode = voice_output();
  if (mode == CHIME_OUT_OFF) return;
  bool own = chime_out_mode == CHIME_OUT_OFF;
  if (own && !chime_audio_begin(mode)) return;
  voice_say(a, false);
  if (!voice_interrupted(retro_session && retro_set_switch())) voice_say(b, false);
  if (own) chime_audio_end();
}
