/*
 * chime.h
 *
 * Westminster and Whittington quarter chimes with hour strikes, synthesised as bell tones.
 *
 * Output (chosen on the settings page), pins in ulpdefs.h:
 *   - MAX98357A I2S amplifier: BCLK = GPIO26, LRC/WS = GPIO5, DIN = GPIO12
 *   - PAM8302 (or similar) analog amplifier fed from the ESP32 DAC on GPIO26
 * Either amp's shutdown pin goes to CHIME_AMP_EN (GPIO15), so the amp is on only while it plays. Idle, a
 * PAM8302 draws about 4 mA and a MAX98357A about 2.5 mA: far more than the sleeping clock.
 *
 * Included from espclock4.cpp. Playback blocks the main CPU (up to ~40s at the hour).
 */

#pragma once

#include <driver/i2s.h>
#include <driver/dac.h>

#define CHIME_RATE          22050
#define CHIME_MAX_VOICES    8

enum { CHIME_OUT_OFF, CHIME_OUT_I2S, CHIME_OUT_DAC };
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

// ---- Bell synthesis ------------------------------------------------------------------------
// Partials of a tuned church bell relative to the nominal note, with amplitudes and decay times
static const float BELL_RATIO[] = { 0.5f, 1.0f, 1.2f, 1.5f, 2.0f, 2.5f, 3.0f };
static const float BELL_AMP[]   = { 0.35f, 0.55f, 0.30f, 0.15f, 0.40f, 0.12f, 0.08f };
static const float BELL_DECAY[] = { 4.0f, 2.5f, 1.6f, 1.2f, 1.4f, 0.6f, 0.4f };   // seconds to 1/e
#define BELL_PARTIALS (sizeof(BELL_RATIO) / sizeof(BELL_RATIO[0]))

#define SINE_BITS 10
static int16_t sine_lut[1 << SINE_BITS];

struct BellVoice {
  bool active;
  uint32_t phase[BELL_PARTIALS], step[BELL_PARTIALS];
  float amp[BELL_PARTIALS], mul[BELL_PARTIALS];
};
static BellVoice voices[CHIME_MAX_VOICES];
static int next_voice = 0;

static void bell_strike(float freq, float gain) {
  BellVoice& v = voices[next_voice];
  next_voice = (next_voice + 1) % CHIME_MAX_VOICES;
  for (size_t p = 0; p < BELL_PARTIALS; p++) {
    v.phase[p] = 0;
    v.step[p] = (uint32_t)(freq * BELL_RATIO[p] / CHIME_RATE * 4294967296.0);
    v.amp[p] = BELL_AMP[p] * gain;
    v.mul[p] = expf(-1.0f / (BELL_DECAY[p] * CHIME_RATE));
  }
  v.active = true;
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

// Render and output `seconds` of the current voices
static uint32_t chime_busy_us = 0, chime_samples = 0;   // synthesis time vs audio produced (load check)
static void chime_render(float seconds, float volume) {
  static int16_t buf[256 * 2];
  int total = (int)(seconds * CHIME_RATE);
  chime_samples += total;
  float master = 0.22f * volume;  // headroom for several overlapping bells
  while (total > 0) {
    int n = min(total, 256);
    uint32_t t0 = micros();
    for (int i = 0; i < n; i++) {
      float s = 0;
      for (int k = 0; k < CHIME_MAX_VOICES; k++) {
        BellVoice& v = voices[k];
        if (!v.active) continue;
        float vs = 0;
        for (size_t p = 0; p < BELL_PARTIALS; p++) {
          vs += v.amp[p] * sine_lut[v.phase[p] >> (32 - SINE_BITS)];
          v.phase[p] += v.step[p];
          v.amp[p] *= v.mul[p];
        }
        if (v.amp[0] < 0.0005f && v.amp[1] < 0.0005f) v.active = false;
        s += vs;
      }
      int32_t out = (int32_t)(s * master);
      out = constrain(out, -32767, 32767);
      if (chime_out_mode == CHIME_OUT_DAC) out = (out + 32768) & 0xFF00;   // DAC: unsigned, upper 8 bits
      buf[2 * i] = buf[2 * i + 1] = (int16_t)out;
    }
    chime_busy_us += micros() - t0;
    size_t written;
    i2s_write(I2S_NUM_0, buf, n * 2 * sizeof(int16_t), &written, portMAX_DELAY);
    total -= n;
  }
}

// Play a quarter chime. quarter: 1 = :15, 2 = :30, 3 = :45, 4 = hour (then `strikes` hour bells, 0 = none)
bool chime_play(int mode, int tune, int quarter, int strikes, int volume_pct) {
  if (quarter < 1 || quarter > 4) return false;
  if (!chime_audio_begin(mode)) { debug("chime_play(): audio output %d failed to start", mode); return false; }
  // Synthesis runs at the normal 80 MHz: an hour with strikes takes under 40% of the CPU (measured on a T-Beam).
  // Raising the clock would cost power, and changing it with WiFi connected drops the connection.
  chime_busy_us = chime_samples = 0;
  float vol = constrain(volume_pct, 0, 100) / 100.0f;
  const float* bells = tune == CHIME_WHITTINGTON ? WT_BELLS : WM_BELLS;
  int notes = tune == CHIME_WHITTINGTON ? 8 : 4;
  float gap = tune == CHIME_WHITTINGTON ? 0.42f : 0.62f;   // seconds between notes
  int changes = tune == CHIME_WHITTINGTON ? WT_COUNT[quarter - 1] : WM_COUNT[quarter - 1];
  debug("chime_play(): tune=%d quarter=%d strikes=%d volume=%d%% out=%d", tune, quarter, strikes, volume_pct, mode);
  for (int c = 0; c < changes; c++) {
    int idx = tune == CHIME_WHITTINGTON ? WT_QUARTERS[quarter - 1][c] : WM_QUARTERS[quarter - 1][c];
    for (int n = 0; n < notes; n++) {
      int bell = (tune == CHIME_WHITTINGTON ? WT_CHANGES[idx][n] : WM_CHANGES[idx][n]) - 1;
      bell_strike(bells[bell], 1.0f);
      chime_render(n == notes - 1 ? gap * 1.6f : gap, vol);   // slight pause after each change
    }
  }
  if (quarter == 4 && strikes > 0) {
    chime_render(1.2f, vol);
    float hour = tune == CHIME_WHITTINGTON ? WT_HOUR : WM_HOUR;
    for (int i = 0; i < strikes; i++) {
      bell_strike(hour, 1.3f);
      chime_render(1.8f, vol);
    }
  }
  chime_render(3.0f, vol);  // let the last bell ring out
  chime_audio_end();
  debug("chime_play(): synthesis load %u%% at %d MHz", (unsigned)(chime_samples ? (uint64_t)chime_busy_us * CHIME_RATE / 10000 / chime_samples : 0),
        getCpuFrequencyMhz());
  return true;
}
