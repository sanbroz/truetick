/*
 * chime.h
 *
 * Clock chimes, synthesised as bell tones. Three styles (ChimeParams.chime_style):
 *   - Melody: Westminster or Whittington quarter chimes, then the hours on the hour bell
 *   - Strike only (petite sonnerie): 1, 2, 3 light strokes at :15, :30, :45; the hours on the hour bell
 *   - Spoken: at the hour, the Westminster phrase or a four-bell signature, then "It's five o'clock";
 *     at the quarters a soft bell and "It's quarter past five" (or the quarter strokes, or nothing)
 * The hour bell is voiced for small speakers, every blow has a short hammer sound, and a soft limiter
 * keeps the peaks clean.
 *
 * Output (chosen on the settings page), pins in ulpdefs.h:
 *   - MAX98357A I2S amplifier: BCLK = GPIO26, LRC/WS = GPIO5, DIN = GPIO12
 *   - PAM8302 (or similar) analog amplifier fed from the ESP32 DAC on GPIO26
 * Either amp's shutdown pin goes to CHIME_AMP_EN (GPIO15), so the amp is on only while it plays. Idle, a
 * PAM8302 draws about 4 mA and a MAX98357A about 2.5 mA: far more than the sleeping clock.
 *
 * Included from espclock4.cpp. Playback blocks the main CPU (up to ~45 s at twelve o'clock).
 */

#pragma once

#include <driver/i2s.h>
#include <driver/dac.h>

#define CHIME_RATE          22050
#define CHIME_MAX_VOICES    8

enum { CHIME_OUT_OFF, CHIME_OUT_I2S, CHIME_OUT_DAC };
enum { LANG_EN, LANG_PA, LANG_GU };
enum { EV_NONE = 0, EV_DAY1 = 1, EV_NIGHT1 = 5, EV_SOHILA = 9, EV_QUIET_END = 10 };   // EV_DAY1..4 = 1..4, EV_NIGHT1..4 = 5..8; QUIET_END: silent wake (sun.h)
enum { CHIME_WESTMINSTER, CHIME_WHITTINGTON };

// ---- Tunes -------------------------------------------------------------------------------
// Westminster Quarters: bells 1..4 = B3, E4, F#4, G#4; hour bell E3 (as Big Ben)
static const float WM_BELLS[] = { 246.94f, 329.63f, 369.99f, 415.30f };
static const float WM_HOUR = 164.81f;
static const uint8_t WM_CHANGES[5][4] = {
  {4, 3, 2, 1}, {2, 4, 3, 1}, {2, 3, 4, 2}, {4, 2, 3, 1}, {1, 3, 4, 2},
};
// Changes played at :15, :30, :45, :00
static const uint8_t WM_QUARTERS[4][4] = { {0}, {1, 2}, {3, 4, 0}, {1, 2, 3, 4} };
static const uint8_t WM_COUNT[4] = { 1, 2, 3, 4 };

// Whittington (Herschede domestic version): bells 1..8 = D4 E4 F#4 G4 A4 B4 C#5 D5; hour bell D3
static const float WT_BELLS[] = { 293.66f, 329.63f, 369.99f, 392.00f, 440.00f, 493.88f, 554.37f, 587.33f };
static const float WT_HOUR = 146.83f;
static const uint8_t WT_CHANGES[5][8] = {
  {8, 7, 6, 5, 4, 3, 2, 1}, {8, 2, 7, 3, 6, 4, 5, 1}, {8, 6, 4, 2, 7, 5, 3, 1},
  {8, 7, 4, 3, 6, 5, 2, 1}, {2, 4, 6, 8, 5, 2, 3, 1},
};
static const uint8_t WT_QUARTERS[4][4] = { {0}, {1, 2}, {3, 4, 0}, {1, 2, 3, 4} };
static const uint8_t WT_COUNT[4] = { 1, 2, 3, 4 };

// Spoken style: the bell signature before the time (E4 B4 G#4 E5), and the bell that strikes the quarters
static const float SIGNATURE[] = { 329.63f, 493.88f, 415.30f, 659.26f };
#define QUARTER_BELL 415.30f   // G#4

// ---- Bell synthesis ------------------------------------------------------------------------
// A bell is a set of decaying partials (ratio to the nominal note, amplitude, seconds to 1/e).
// Melody bells: a tuned church bell.
static const float MEL_RATIO[] = { 0.5f, 1.0f, 1.2f, 1.5f, 2.0f, 2.5f, 3.0f };
static const float MEL_AMP[]   = { 0.35f, 0.55f, 0.30f, 0.15f, 0.40f, 0.12f, 0.08f };
static const float MEL_DECAY[] = { 4.0f, 2.5f, 1.6f, 1.2f, 1.4f, 0.6f, 0.4f };
// Hour bell: the deep pitch is carried by the upper partials (nominal, minor third, fifth, octave), which a
// small speaker can play, with little of the hum below it that it can't. The last three are slightly
// detuned copies of the prime, nominal and 3rd partial: the slow beat of a large bell.
static const float HOUR_RATIO[] = { 0.5f, 1.0f, 1.19f, 1.5f, 2.0f, 2.51f, 3.0f, 4.0f, 5.03f, 6.0f, 1.00243f, 2.00546f, 3.00789f };
static const float HOUR_AMP[]   = { 0.06f, 0.30f, 0.42f, 0.22f, 0.62f, 0.30f, 0.26f, 0.20f, 0.10f, 0.06f, 0.18f, 0.372f, 0.156f };
static const float HOUR_DECAY[] = { 6.0f, 4.0f, 3.0f, 2.4f, 3.2f, 1.6f, 1.4f, 0.9f, 0.5f, 0.35f, 4.0f, 3.2f, 1.4f };
struct Timbre { uint8_t n; const float* ratio; const float* amp; const float* decay; };
static const Timbre TB_MELODY = { sizeof(MEL_RATIO) / sizeof(float), MEL_RATIO, MEL_AMP, MEL_DECAY };
static const Timbre TB_HOUR = { sizeof(HOUR_RATIO) / sizeof(float), HOUR_RATIO, HOUR_AMP, HOUR_DECAY };
#define MAX_PARTIALS 13

// Loudness: the master leaves room for several melody bells ringing at once, so a lone strike would
// play far quieter than the melody (about 10 dB through a small speaker). Strikes get their own gain.
#define STRIKE_GAIN   1.9f      // hour strikes: a little louder than the melody, as on a real clock
#define QSTRIKE_GAIN  1.5f      // quarter strokes
#define HAMMER_MELODY 0.25f     // level of the hammer's contact sound on each blow
#define HAMMER_HOUR   0.55f
#define HAMMER_QUARTER 0.35f

#define SINE_BITS 10
static int16_t sine_lut[1 << SINE_BITS];

// Hammer contact: a few ms of band-passed noise and a fast inharmonic ring, computed once (sine_lut scale)
#define HAMMER_N 1323           // 60 ms
static float hammer_tab[HAMMER_N];
static void hammer_init() {
  struct Bq { float b0, b1, b2, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    float run(float x) { float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; return y; } };
  auto rbj = [](float f, bool high) {                          // 2nd-order Butterworth high or low pass
    float w = 2 * PI * f / CHIME_RATE, c = cosf(w), al = sinf(w) / (2 * 0.7071f), a0 = 1 + al;
    Bq q;
    if (high) { q.b0 = (1 + c) / 2 / a0; q.b1 = -(1 + c) / a0; } else { q.b0 = (1 - c) / 2 / a0; q.b1 = (1 - c) / a0; }
    q.b2 = q.b0; q.a1 = -2 * c / a0; q.a2 = (1 - al) / a0;
    return q;
  };
  Bq hp = rbj(1500, true), lp = rbj(6500, false);
  uint32_t seed = 12345;
  for (int i = 0; i < HAMMER_N; i++) {
    float t = (float)i / CHIME_RATE;
    seed = seed * 1664525u + 1013904223u;
    float noise = ((int32_t)seed / 2147483648.0f) * 1.732f * expf(-t / 0.006f);
    float click = lp.run(hp.run(noise)) * 0.9f;
    float ring = 0.25f * expf(-t / 0.03f) * sinf(2 * PI * 2310 * t) + 0.18f * expf(-t / 0.022f) * sinf(2 * PI * 3170 * t)
               + 0.12f * expf(-t / 0.015f) * sinf(2 * PI * 4420 * t);
    hammer_tab[i] = (click + ring) * 32767.0f;
  }
}

struct BellVoice {
  bool active;
  uint8_t n;
  int16_t hpos;                 // position in hammer_tab, -1 = done
  float hgain;
  uint32_t phase[MAX_PARTIALS], step[MAX_PARTIALS];
  float amp[MAX_PARTIALS], mul[MAX_PARTIALS];   // mul: decay over one 32-sample block
};
static BellVoice voices[CHIME_MAX_VOICES];
static int next_voice = 0;

static void bell_strike(float freq, float gain, const Timbre& tb = TB_MELODY, float hammer = HAMMER_MELODY) {
  BellVoice& v = voices[next_voice];
  next_voice = (next_voice + 1) % CHIME_MAX_VOICES;
  v.n = 0;
  for (int p = 0; p < tb.n; p++) {
    float f = freq * tb.ratio[p];
    if (f > CHIME_RATE / 2 - 500) continue;
    v.phase[v.n] = 0;
    v.step[v.n] = (uint32_t)(f / CHIME_RATE * 4294967296.0);
    v.amp[v.n] = tb.amp[p] * gain;
    v.mul[v.n] = expf(-32.0f / (tb.decay[p] * CHIME_RATE));
    v.n++;
  }
  v.hpos = hammer > 0 ? 0 : -1;
  v.hgain = hammer * gain;
  v.active = true;
}

// ---- Speech mixed with the bells (spoken chimes) ---------------------------------------------
// Clips are VOICE_RATE 4-bit IMA ADPCM (voice_clips.h, 8000 Hz), played at 22050 Hz with linear interpolation.
static const int8_t VOICE_IDX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t VOICE_STEPS[89] = {
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
  107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
  876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
  5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
  27086, 29794, 32767 };

// Clips may come from the built-in English set (VOICE_RATE, 8000 Hz) or a voice pack (voice_pack.h, usually 8000 Hz):
// any rate is resampled to the chime rate with linear interpolation. A short pause separates the clips.
struct SpeechClip { const uint8_t* data; uint32_t bytes; };
#define SPEECH_MAX 8
#define SPEECH_GAP_S 0.06f
static struct {
  SpeechClip clips[SPEECH_MAX];  // clips queued back to back, e.g. "It's quarter past" + "five"
  int count, cur, gap;
  uint32_t nib, rate, ph;
  int pred, idx, prev;
  bool on;
} speech;
static float speech_gain = 0;
static float duck = 1.0f, duck_to = 1.0f;                     // bell level while the voice speaks
#define DUCK_LEVEL 0.355f                                     // -9 dB
#define DUCK_STEP (1.0f / (0.25f * CHIME_RATE))               // 0.25 s ramps

// Next source sample of the queued clips; false when they have all played
static bool speech_decode() {
  speech.prev = speech.pred;
  if (speech.gap > 0) { speech.gap--; return true; }
  const SpeechClip* c = &speech.clips[speech.cur];
  if (speech.nib >= c->bytes * 2) {
    if (++speech.cur >= speech.count) return false;
    speech.nib = 0; speech.pred = speech.prev = 0; speech.idx = 0;
    speech.gap = (int)(speech.rate * SPEECH_GAP_S);
    return true;
  }
  uint8_t code = (c->data[speech.nib >> 1] >> ((speech.nib & 1) * 4)) & 0x0f;
  speech.nib++;
  int step = VOICE_STEPS[speech.idx];
  int d = step >> 3;
  if (code & 4) d += step;
  if (code & 2) d += step >> 1;
  if (code & 1) d += step >> 2;
  speech.pred = constrain(code & 8 ? speech.pred - d : speech.pred + d, -32768, 32767);
  speech.idx = constrain(speech.idx + VOICE_IDX[code & 7], 0, 88);
  return true;
}

static float speech_next() {
  if (!speech.on) return 0;
  speech.ph += speech.rate;
  while (speech.ph >= CHIME_RATE) {
    speech.ph -= CHIME_RATE;
    if (!speech_decode()) { speech.on = false; return 0; }
  }
  return speech.prev + (speech.pred - speech.prev) * (float)speech.ph / CHIME_RATE;
}

static int chime_out_mode = CHIME_OUT_OFF;

static void chime_dac_ramp(bool up);

// The I2S DAC driver switches on both DAC outputs, GPIO25 and GPIO26, and turns their pads into analog
// pins. GPIO25 is a clock coil pin driven by the ULP: switch its DAC off again and give the coil pins
// back to the ULP as RTC outputs, or the hands stop moving after a chime.
static void chime_restore_tick_pins() {
  dac_output_disable(DAC_CHANNEL_1);   // GPIO25
  init_gpio_pin(bd.tick1, RTC_GPIO_MODE_OUTPUT_ONLY, LOW);
  init_gpio_pin(bd.tick2, RTC_GPIO_MODE_OUTPUT_ONLY, LOW);
}

// Amp enable pin (an RTC GPIO). Off = held at its off level (amp_off_level(): high on the minimum board,
// where Q4 switches the amp's power; low elsewhere, on the amp's SD pin): in deep sleep the RTC pads are
// powered only while the ULP runs, and a floating pin lets the module's own pull-up switch the amp on.
void chime_amp(bool on) {
  if (bd.amp_en < 0) return;
  int off = amp_off_level();
  rtc_gpio_hold_dis((gpio_num_t)bd.amp_en);
  rtc_gpio_set_level((gpio_num_t)bd.amp_en, on ? !off : off);
  if (!on) rtc_gpio_hold_en((gpio_num_t)bd.amp_en);
}


// Hand the I2S pins to the digital matrix (init_gpio isolates GPIO12), and back to idle afterwards
static void chime_i2s_pins_claim() {
  for (int p : { bd.i2s_bclk, bd.i2s_lrc, bd.i2s_din }) {
    if (rtc_gpio_is_valid_gpio((gpio_num_t)p)) { rtc_gpio_hold_dis((gpio_num_t)p); rtc_gpio_deinit((gpio_num_t)p); }
  }
}
static void chime_i2s_pins_release() {
  for (int p : { bd.i2s_bclk, bd.i2s_lrc, bd.i2s_din }) {
    if (p == 12) rtc_gpio_isolate(GPIO_NUM_12);
    else pinMode(p, INPUT);
  }
}

static bool chime_audio_begin(int mode, bool ramp = true) {
  if (sine_lut[1 << (SINE_BITS - 2)] == 0) {
    for (int i = 0; i < (1 << SINE_BITS); i++) sine_lut[i] = (int16_t)(32767 * sinf(2 * PI * i / (1 << SINE_BITS)));
  }
  memset(voices, 0, sizeof(voices));
  i2s_config_t cfg = {};
  cfg.sample_rate = CHIME_RATE;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.intr_alloc_flags = 0;
  cfg.dma_buf_count = 8;                                     // 8 x 512 frames = 186 ms: rides out flash writes and WiFi bursts
  cfg.dma_buf_len = 512;
  cfg.use_apll = false;
  cfg.tx_desc_auto_clear = true;
  if (mode == CHIME_OUT_I2S) {
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX);
    cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    if (i2s_driver_install(I2S_NUM_0, &cfg, 0, NULL) != ESP_OK) return false;
    chime_i2s_pins_claim();
    i2s_pin_config_t pins = {};
    pins.bck_io_num = bd.i2s_bclk;
    pins.ws_io_num = bd.i2s_lrc;
    pins.data_out_num = bd.i2s_din;
    pins.data_in_num = I2S_PIN_NO_CHANGE;
    i2s_set_pin(I2S_NUM_0, &pins);
  } else if (mode == CHIME_OUT_DAC) {
    cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
    cfg.communication_format = I2S_COMM_FORMAT_STAND_MSB;
    if (i2s_driver_install(I2S_NUM_0, &cfg, 0, NULL) != ESP_OK) return false;
    i2s_set_pin(I2S_NUM_0, NULL);
    i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);   // GPIO26 only (GPIO25 is a clock tick pin)
    chime_restore_tick_pins();
  } else {
    return false;
  }
  chime_out_mode = mode;
  if (mode == CHIME_OUT_DAC && ramp) chime_dac_ramp(true);   // the bias settles while the amp is still off
  else i2s_zero_dma_buffer(I2S_NUM_0);                       // I2S: clocks running, silence
  chime_amp(true);
  delay(mode == CHIME_OUT_DAC ? 60 : 20);                    // amp start-up (it has its own pop suppression)
  return true;
}

// DAC output: the signal sits on a mid-scale bias. Ramp that bias up before the amp is switched on and
// down after it is switched off (raised cosine, 120 ms): the amp's input capacitor charges and
// discharges in silence, and the DAC rests at 0 V between chimes.
static void chime_dac_ramp(bool up) {
  static int16_t buf[256 * 2];
  const int total = CHIME_RATE * 120 / 1000;
  for (int done = 0; done < total; ) {
    int n = min(total - done, 256);
    for (int i = 0; i < n; i++) {
      float x = (float)(done + i) / total;              // 0..1
      float k = 0.5f - 0.5f * cosf(x * PI);             // 0..1, smooth at both ends
      if (!up) k = 1.0f - k;
      int32_t v = (int32_t)(k * 32768.0f) & 0xFF00;     // unsigned, upper 8 bits
      buf[2 * i] = buf[2 * i + 1] = (int16_t)v;
    }
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
    done += n;
  }
}

static void chime_audio_end(bool ramp = true) {
  delay(200);                                                // let the queued audio (up to 186 ms) play out
  i2s_zero_dma_buffer(I2S_NUM_0);
  delay(30);
  chime_amp(false);
  delay(5);
  if (chime_out_mode == CHIME_OUT_DAC && ramp) chime_dac_ramp(false);
  delay(20);
  if (chime_out_mode == CHIME_OUT_DAC) i2s_set_dac_mode(I2S_DAC_CHANNEL_DISABLE);
  i2s_driver_uninstall(I2S_NUM_0);
  if (chime_out_mode == CHIME_OUT_DAC) { dac_output_disable(DAC_CHANNEL_2); chime_restore_tick_pins(); }
  else chime_i2s_pins_release();
  chime_out_mode = CHIME_OUT_OFF;
}

// ---- Beeps (button feedback) ----------------------------------------------------------------
// A beep session keeps the audio driver and the amp on (only while the clock is in SET). Each beep
// has a short envelope so it doesn't click; the DAC bias stays put for the whole session.
static bool chime_beep_begin(int mode) {
  if (mode == CHIME_OUT_OFF) return false;
  return chime_audio_begin(mode);
}
static void chime_beep(float freq, int ms, float vol) {
  if (chime_out_mode == CHIME_OUT_OFF) return;
  static int16_t buf[256 * 2];
  const int edge = CHIME_RATE * 12 / 1000;
  const int total = CHIME_RATE * ms / 1000 + 2 * edge;
  uint32_t ph = 0, st = (uint32_t)(freq / CHIME_RATE * 4294967296.0);
  for (int done = 0; done < total; ) {
    int n = min(total - done, 256);
    for (int i = 0; i < n; i++) {
      int k = done + i;
      float env = k < edge ? 0.5f - 0.5f * cosf(PI * k / edge) : (k > total - edge ? 0.5f - 0.5f * cosf(PI * (total - k) / edge) : 1.0f);
      float s = sine_lut[ph >> (32 - SINE_BITS)] * 0.45f * vol * env;
      ph += st;
      int32_t out;
      if (chime_out_mode == CHIME_OUT_DAC) out = constrain((int32_t)(32768.0f + s), 0, 65535) & 0xFF00;
      else out = (int32_t)s;
      buf[2 * i] = buf[2 * i + 1] = (int16_t)out;
    }
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
    done += n;
  }
}
static void chime_beep_end() {
  if (chime_out_mode != CHIME_OUT_OFF) chime_audio_end();
}

// Soft limiter: transparent below 70 % of full scale, rounds the peaks above instead of clipping them
static inline float chime_limit(float x) {
  float a = fabsf(x);
  if (a <= 0.7f) return x;
  float u = (a - 0.7f) / 0.3f;
  float th = u < 3.0f ? u * (27.0f + u * u) / (27.0f + 9.0f * u * u) : 1.0f;   // tanh
  return copysignf(0.7f + 0.3f * th, x);
}

// Render and output `seconds` of the current voices (and any speech)
static uint32_t chime_busy_us = 0, chime_samples = 0;   // synthesis time vs audio produced (load check)
static void chime_render(float seconds, float volume) {
  static int16_t buf[256 * 2];
  static float acc[256];
  int total = (int)(seconds * CHIME_RATE);
  chime_samples += total;
  float master = 0.22f * volume / 32767.0f;  // headroom for several overlapping bells; output in -1..1
  while (total > 0) {
    int n = min(total, 256);
    uint32_t t0 = micros();
    memset(acc, 0, sizeof(acc));
    for (int k = 0; k < CHIME_MAX_VOICES; k++) {
      BellVoice& v = voices[k];
      if (!v.active) continue;
      int live = 0;
      for (int p = 0; p < v.n; p++) {
        float a = v.amp[p];
        if (a < 0.002f) continue;                 // below -68 dBFS: inaudible, stop computing it
        live++;
        uint32_t ph = v.phase[p], st = v.step[p];
        for (int b = 0; b < n; b += 32) {         // the amplitude steps once per 32 samples (1.5 ms)
          int e = min(b + 32, n);
          for (int i = b; i < e; i++) { acc[i] += a * sine_lut[ph >> (32 - SINE_BITS)]; ph += st; }
          a *= v.mul[p];
        }
        v.phase[p] = ph;
        v.amp[p] = a;
      }
      if (v.hpos >= 0) {
        for (int i = 0; i < n && v.hpos < HAMMER_N; i++) acc[i] += v.hgain * hammer_tab[v.hpos++];
        if (v.hpos >= HAMMER_N) v.hpos = -1;
      }
      if (!live && v.hpos < 0) v.active = false;
    }
    for (int i = 0; i < n; i++) {
      if (duck != duck_to) { duck += duck > duck_to ? -DUCK_STEP : DUCK_STEP; if (fabsf(duck - duck_to) <= DUCK_STEP) duck = duck_to; }
      float x = acc[i] * master * duck + speech_next() * speech_gain;
      int32_t out = (int32_t)(chime_limit(x) * 32767.0f);
      if (chime_out_mode == CHIME_OUT_DAC) out = (out + 32768) & 0xFF00;   // DAC: unsigned, upper 8 bits
      buf[2 * i] = buf[2 * i + 1] = (int16_t)out;
    }
    chime_busy_us += micros() - t0;
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
    total -= n;
  }
}

// Speak clips over the ringing bells: the bells dip 9 dB for the voice and come back after it
static void chime_speak_clips(const SpeechClip* clips, int count, int rate, float volume) {
  if (count <= 0 || rate < 1000) return;
  count = min(count, SPEECH_MAX);
  duck_to = DUCK_LEVEL;
  chime_render(0.25f, volume);                  // the bells dip first
  memset(&speech, 0, sizeof(speech));
  memcpy(speech.clips, clips, count * sizeof(SpeechClip));
  speech.count = count;
  speech.rate = rate;
  speech.on = true;
  speech_gain = 0.7f * volume / 32767.0f;
  for (int t = 0; speech.on && t < 30 * 50; t++) chime_render(0.02f, volume);   // 30 s at most (a bad pack)
  speech.on = false;
  duck_to = 1.0f;
}

// Built-in English clips (voice_clips.h)
static void chime_speak(const int* ids, int count, float volume) {
  SpeechClip c[SPEECH_MAX];
  count = min(count, SPEECH_MAX);
  for (int i = 0; i < count; i++) {
    if (ids[i] < 0 || ids[i] >= VOICE_COUNT) return;
    c[i] = { VOICE_CLIPS[ids[i]].data, VOICE_CLIPS[ids[i]].bytes };
  }
  chime_speak_clips(c, count, VOICE_RATE, volume);
}

// ---- What plays when -----------------------------------------------------------------------
enum { CHIME_STYLE_MELODY, CHIME_STYLE_STRIKE, CHIME_STYLE_SPOKEN };   // ChimeParams.chime_style
enum { SPOKEN_WESTMINSTER, SPOKEN_SIGNATURE };                       // music before the spoken hour
enum { SPOKEN_Q_SPEAK, SPOKEN_Q_STRIKE, SPOKEN_Q_SILENT };           // spoken style, at :15 :30 :45

struct ChimeReq {
  int style, tune;
  int quarter;                  // 1 = :15, 2 = :30, 3 = :45, 4 = the hour; 0 = none (only an announcement)
  int hour;                     // 1..12: the hour just begun (at :45, the hour that is coming is hour % 12 + 1)
  bool count;                   // melody style: strike the hours after the chime
  int music, quarters;          // spoken style
  int volume_pct;
  bool qmarks;                  // melody style: longer pauses between the phrases, then 1-3 quarter strokes
  int hour24;                   // 0-23, for the part of the day in Punjabi
  bool punjabi;                 // speak the time from the voice pack (Punjabi or Gurmukhi)
  int event;                    // sun-time announcement (EV_*, sun.h); 0 = none
  bool event_voice;             // ... spoken from the voice pack (else only the bells)
  bool event_strokes;           // a pehar begins: strike its number (1-4) first
  int lang;
};

static bool vp_say_time(int quarter, int hour, int hour24, float vol);   // voice_pack.h
static bool vp_say_event(int kind, float vol);

// Does this request make any sound? (spoken style can leave the quarters silent)
static bool chime_quarter_audible(const ChimeReq& r) {
  return r.quarter >= 1 && !(r.style == CHIME_STYLE_SPOKEN && r.quarter < 4 && r.quarters == SPOKEN_Q_SILENT);
}

static void play_changes(int tune, int quarter, float vol, bool qmarks = false) {
  const float* bells = tune == CHIME_WHITTINGTON ? WT_BELLS : WM_BELLS;
  int notes = tune == CHIME_WHITTINGTON ? 8 : 4;
  float gap = tune == CHIME_WHITTINGTON ? 0.42f : 0.62f;   // seconds between notes
  int changes = tune == CHIME_WHITTINGTON ? WT_COUNT[quarter - 1] : WM_COUNT[quarter - 1];
  for (int c = 0; c < changes; c++) {
    int idx = tune == CHIME_WHITTINGTON ? WT_QUARTERS[quarter - 1][c] : WM_QUARTERS[quarter - 1][c];
    for (int n = 0; n < notes; n++) {
      int bell = (tune == CHIME_WHITTINGTON ? WT_CHANGES[idx][n] : WM_CHANGES[idx][n]) - 1;
      bell_strike(bells[bell], 1.0f);
      chime_render(n == notes - 1 ? (qmarks && c < changes - 1 ? 1.2f : gap * 1.6f) : gap, vol);   // pause after each change
    }
  }
}

static void play_hours(int tune, int hours, float vol) {
  float hour = tune == CHIME_WHITTINGTON ? WT_HOUR : WM_HOUR;
  for (int i = 0; i < hours; i++) {
    bell_strike(hour, STRIKE_GAIN, TB_HOUR, HAMMER_HOUR);
    chime_render(2.0f, vol);
  }
}

// Quarter strike (petite sonnerie): 1, 2 or 3 light strokes on the higher bell
static void play_quarter_strokes(int quarter, float vol) {
  for (int i = 0; i < quarter; i++) {
    bell_strike(QUARTER_BELL, QSTRIKE_GAIN, TB_MELODY, HAMMER_QUARTER);
    chime_render(1.0f, vol);
  }
}

bool chime_play(int mode, const ChimeReq& r) {
  if (r.quarter < 0 || r.quarter > 4 || r.hour < 1 || r.hour > 12) return false;
  bool quarter = chime_quarter_audible(r);
  if (!quarter && !r.event) return true;
  static bool hammer_ready = false;
  if (!hammer_ready) { hammer_init(); hammer_ready = true; }
  if (!chime_audio_begin(mode)) { debug("chime_play(): audio output %d failed to start", mode); return false; }
  // Synthesis runs at the normal 80 MHz. Raising the clock would cost power, and changing it with WiFi
  // connected drops the connection.
  chime_busy_us = chime_samples = 0;
  duck = duck_to = 1.0f;
  float vol = constrain(r.volume_pct, 0, 100) / 100.0f;
  debug("chime_play(): style=%d tune=%d quarter=%d hour=%d count=%d music=%d quarters=%d qmarks=%d punjabi=%d event=%d volume=%d%% out=%d",
        r.style, r.tune, r.quarter, r.hour, r.count, r.music, r.quarters, r.qmarks, r.punjabi, r.event, r.volume_pct, mode);
  int next = r.hour % 12 + 1;
  if (!quarter) {
  } else if (r.style == CHIME_STYLE_MELODY) {
    play_changes(r.tune, r.quarter, vol, r.qmarks);
    if (r.quarter == 4 && r.count) {
      chime_render(1.2f, vol);
      play_hours(r.tune, r.hour, vol);
    } else if (r.quarter < 4 && r.qmarks) {
      chime_render(1.0f, vol);
      play_quarter_strokes(r.quarter, vol);
    }
  } else if (r.style == CHIME_STYLE_STRIKE || r.quarters == SPOKEN_Q_STRIKE && r.quarter < 4) {
    if (r.quarter < 4) play_quarter_strokes(r.quarter, vol);
    else play_hours(CHIME_WESTMINSTER, r.hour, vol);
  } else if (r.quarter == 4) {                                   // spoken: music, then "It's five o'clock"
    if (r.music == SPOKEN_SIGNATURE) {
      for (float f : SIGNATURE) { bell_strike(f, 1.0f); chime_render(0.55f, vol); }
      chime_render(0.75f, vol);
    } else {
      play_changes(CHIME_WESTMINSTER, 4, vol);
      chime_render(0.35f, vol);
    }
    if (!(r.punjabi && vp_say_time(4, r.hour, r.hour24, vol))) {
      int ids[1] = { VOICE_TIME_1 + r.hour - 1 };
      chime_speak(ids, 1, vol);
    }
  } else {                                                       // spoken quarter: one soft bell, then the time
    bell_strike(QUARTER_BELL, 0.8f, TB_MELODY, 0.2f);
    chime_render(0.75f, vol);
    if (!(r.punjabi && vp_say_time(r.quarter, r.hour, r.hour24, vol))) {
      int ids[2] = { r.quarter == 1 ? VOICE_QPAST : r.quarter == 2 ? VOICE_HPAST : VOICE_QTO,
                     VOICE_NUM_1 + (r.quarter == 3 ? next : r.hour) - 1 };
      chime_speak(ids, 2, vol);
    }
  }
  if (r.event) {
    if (quarter) chime_render(2.0f, vol);
    if (r.lang == LANG_EN) {                                     // "The sun has risen" / "The sun has set"
      for (float f : SIGNATURE) { bell_strike(f, 1.0f); chime_render(0.55f, vol); }
      chime_render(0.75f, vol);
      int ids[1] = { r.event == EV_DAY1 ? VOICE_SUNRISE : VOICE_SUNSET };
      chime_speak(ids, 1, vol);
    } else if (r.event != EV_SOHILA && r.event_strokes) {        // the pehar's number on the hour bell
      play_hours(CHIME_WESTMINSTER, (r.event - 1) % 4 + 1, vol);
      if (r.event_voice) vp_say_event(r.event, vol);
    } else {                                                     // a nitnem time: one soft bell, then the voice
      bell_strike(QUARTER_BELL, 0.8f, TB_MELODY, 0.2f);
      chime_render(0.75f, vol);
      if (r.event_voice) vp_say_event(r.event, vol);
    }
  }
  chime_render(3.0f, vol);  // let the last bell ring out
  chime_audio_end();
  debug("chime_play(): synthesis load %u%% at %d MHz", (unsigned)(chime_samples ? (uint64_t)chime_busy_us * CHIME_RATE / 10000 / chime_samples : 0),
        getCpuFrequencyMhz());
  return true;
}
