#include "adc.h"
#include "codec.h"
#include "engine.h"
#include "filter.h"
#include "gpio.h"
#include "i2c.h"
#include "i2s.h"
#include "platform.h"
#include "ssd1306.h"
#include "systick.h"
#include "ui.h"
#include <stdint.h>

#define BPM 120
#define STEPS 8
#define DEBOUNCE 0
#define POT_READS 8
#define RESONANCE_MAX 0.9f     /* headroom below self-oscillation        */
#define POT_SLEW 0.02f         /* ~1 ms poll -> full swing in ~45 ms      */
#define POT_DEADBAND 0.005f    /* ignores pot jitter below this delta  */
#define ADC_FULL_SCALE 4095.0f /* 12-bit ADC */
#define UI_REFRESH_MS 50U      /* throttle pot-only redraws            */
#define SAMPLES_PER_STEP (SAMPLE_RATE * 60 / (BPM * 4))
#define FRAMES_PER_HALF 256
#define TOTAL_FRAMES (FRAMES_PER_HALF * 2)
#define HALF_HALFWORDS (FRAMES_PER_HALF * 2)
#define DEMCR (*(volatile uint32_t *)0xE000EDFC)
#define DWT_CTRL (*(volatile uint32_t *)0xE0001000)
#define DWT_CYCCNT (*(volatile uint32_t *)0xE0001004)
#define CUTOFF_MIN_HZ 200.0f
#define CUTOFF_MAX_HZ 7000.0f
#define VOLUME_MAX_PCT 80.0f
#define VOLUME_MIN_PCT 5

typedef struct {
  float last;
  uint8_t seeded;
} Pot;

static sample_t stereo_buf[TOTAL_FRAMES * 2];
static sample_t mono_buf[FRAMES_PER_HALF];
volatile uint32_t i2s_isr_last_cycles = 0;
volatile uint32_t i2s_isr_max_cycles = 0;
static Engine e;
static const MusicNote melody[STEPS] = {NOTE_C4, NOTE_D4, NOTE_E4, NOTE_F4,
                                        NOTE_G4, NOTE_A4, NOTE_B4, NOTE_C5};
static const MusicNote keys[PADS_MAX] = {NOTE_C4, NOTE_D4, NOTE_E4, NOTE_F4,
                                         NOTE_G4, NOTE_A4, NOTE_B4, NOTE_C5};

static int highest_pad(uint8_t mask) {
  int i;
  for (i = PADS_MAX - 1; i >= 0; i--) {
    if (mask & (1U << i)) {
      return i;
    }
  }
  return -1;
}

/* One debouncer per input source: the state must survive between polls, so
 * it lives in a struct rather than in locals (locals reset every call: the
 * mask never settles and every poll looks like a fresh press). Returns the
 * bits that just went down; read d->stable for what is held now. */
typedef struct {
  uint8_t raw_prev;
  uint8_t stable;
  uint8_t count;
} Debounce;

static uint8_t debounce(Debounce *d, uint8_t raw) {
  if (raw != d->raw_prev) {
    d->raw_prev = raw;
    d->count = 0;
  } else if (d->count < DEBOUNCE) {
    d->count++;
  }

  if (d->count >= DEBOUNCE && raw != d->stable) {
    uint8_t pressed = (uint8_t)(raw & ~d->stable);
    d->stable = raw;
    return pressed;
  }
  return 0;
}

static uint8_t poll_buttons(void) {
  static Debounce d;

  uint8_t edge = debounce(&d, buttons_read());
  uint8_t changed = 0;

  if (edge & (1U << 0)) {
    engine_set_wave(&e, (WaveType)((engine_get_wave(&e) + 1) % WAVE_COUNT));
    changed = 1;
  }

  if (edge & (1U << 1)) {
    FilterType type = engine_get_filter(&e);
    type = (type == FILTER_LOW_PASS)    ? FILTER_HIGH_PASS
           : (type == FILTER_HIGH_PASS) ? FILTER_NONE
                                        : FILTER_LOW_PASS;
    engine_set_filter_type(&e, type);
    changed = 1;
  }

  if (edge & (1U << 2) && engine_get_mode(&e) != EDITING) {
    engine_set_mode(&e, (Mode)((engine_get_mode(&e) == PLAY ? LOOP : PLAY)));
    changed = 1;
  }

  if (edge & (1U << 3) && engine_get_mode(&e) != PLAY) {
    engine_set_mode(&e, (Mode)((engine_get_mode(&e) == LOOP ? EDITING : LOOP)));
    changed = 1;
  }

  return changed;
}

static uint8_t poll_pads(void) {
  static Debounce d;
  static int active = -1;

  uint8_t edge = debounce(&d, pad_read());
  int next = highest_pad(edge != 0 ? edge : d.stable);

  if (next == active) {
    return 0; /* nothing changed: no note call, no redraw */
  }

  active = next;
  if (active >= 0) {
    engine_note_on(&e, keys[active]);
  } else {
    engine_note_off(&e);
  }
  return 1; /* note state changed: the screen is now stale */
}

/* Blink `count` times, then pause, forever. Used to report the codec
 * probe result with no terminal or debugger attached. */
static void blink_forever(int count, uint32_t on_ms, uint32_t off_ms,
                          uint32_t pause_ms) {
  int i;

  while (1) {
    for (i = 0; i < count; i++) {
      led_on();
      systick_msec_delay(on_ms);
      led_off();
      systick_msec_delay(off_ms);
    }
    systick_msec_delay(pause_ms);
  }
}

static float read_pot(uint8_t channel, Pot *pot) {
  uint32_t sum = 0;
  float target;
  int i;

  for (i = 0; i < POT_READS; i++) {
    sum += adc_read(channel);
  }
  target = ((float)sum / (float)POT_READS) * (1.0f / ADC_FULL_SCALE);

  if (!pot->seeded || !(pot->last >= 0.0f)) {
    pot->last = target; /* first read: seed, do not slew from a bogus value */
    pot->seeded = 1;
  } else if (target > pot->last + POT_DEADBAND) {
    pot->last += POT_SLEW;
    if (pot->last > target) {
      pot->last = target;
    }
  } else if (target < pot->last - POT_DEADBAND) {
    pot->last -= POT_SLEW;
    if (pot->last < target) {
      pot->last = target;
    }
  }

  if (pot->last > 1.0f) {
    pot->last = 1.0f;
  }
  return pot->last;
}

static uint8_t poll_pots(void) {
  static Pot res, cut, vol, tempo;
  static float applied_res = -1.0f;
  static float applied_cut = -1.0f;
  static int applied_vol = -1;
  static float applied_tempo = -1.0f;
  float r = read_pot(CHANNEL_RES, &res);
  float c = read_pot(CHANNEL_CUT, &cut);
  float v = read_pot(CHANNEL_VOL, &vol);
  float t = read_pot(CHANNEL_TEMPO, &tempo);
  int pct;
  uint32_t bpm;
  uint8_t changed = 0;

  if (r != applied_res) {
    engine_set_resonance(&e, r * RESONANCE_MAX);
    applied_res = r;
    changed = 1;
  }
  if (t != applied_tempo) {
    bpm = 40U + (uint32_t)(t * 200.0f + 0.5f);
    if (bpm > 240U) {
      bpm = 240U;
    }
    engine_set_bpm(&e, bpm);
    applied_tempo = t;
    changed = 1;
  }
  if (c != applied_cut) {
    engine_set_cutoff(&e,
                      CUTOFF_MIN_HZ + (CUTOFF_MAX_HZ - CUTOFF_MIN_HZ) * c * c);
    applied_cut = c;
    changed = 1;
  }
  pct = (int)(v * VOLUME_MAX_PCT + 0.5f);
  if (pct < VOLUME_MIN_PCT) {
    pct = VOLUME_MIN_PCT;
  }
  if (pct != applied_vol && codec_set_volume((uint8_t)pct) == I2C_OK) {
    applied_vol = pct;
    changed = 1;
  }
  return changed;
}

void platform_fill_half(int half) {
  int i;
  int base = half * HALF_HALFWORDS;
  uint32_t t0 = DWT_CYCCNT;
  uint32_t dt;

  engine_fill_buffer(&e, mono_buf, FRAMES_PER_HALF);
  for (i = 0; i < FRAMES_PER_HALF; i++) {
    stereo_buf[base + 2 * i] = mono_buf[i];
    stereo_buf[base + 2 * i + 1] = mono_buf[i];
  }

  dt = DWT_CYCCNT - t0;
  i2s_isr_last_cycles = dt;
  if (dt > i2s_isr_max_cycles) {
    i2s_isr_max_cycles = dt;
  }
}

void platform_init(void) {
  uint8_t id = 0;
  uint8_t vol = 0;
  I2cStatus status;
  I2cStatus clock_status;
  UiStatus ui;
  uint32_t last_ui;
  uint32_t now;
  uint8_t ui_dirty = 0;

  systick_init();
  DEMCR |= (1U << 24); /* TRCENA: enable the debug cycle counter */
  DWT_CYCCNT = 0;
  DWT_CTRL |= 1U; /* CYCCNTENA */
  led_init();
  board_init(); /* release codec reset; PD4 left high */
  clock_status = i2s_clock_init();
  i2s3_init();
  e = engine_init();
  engine_set_wave(&e, WAVE_SINE);
  engine_set_bpm(&e, BPM);
  engine_set_steps(&e, STEPS, melody);
  pad_init();
  adc_init();
  engine_set_mode(&e, PLAY);
  platform_fill_half(0);
  platform_fill_half(1);
  i2s_dma_config(stereo_buf, TOTAL_FRAMES * 2);
  i2c1_init();

  ssd1306_init();
  ssd1306_clear();
  ui.volume = codec_get_volume();
  ui_render(&e, &ui);
  ssd1306_update();
  last_ui = systick_millis();

  /* Configure the codec, power it on, then prove the write path. */
  status = codec_init();
  if (status == I2C_OK) {
    status = codec_play();
  }
  i2s_isr_max_cycles = 0; /* measure only the live ISR, not the cold pre-fill */
  i2s_dma_start();
  if (status == I2C_OK) {
    status = i2c1_byte_read(CS43L22_ADDR, CS43L22_ID_REG, &id);
  }
  if (status == I2C_OK) {
    status = i2c1_byte_read(CS43L22_ADDR, CS43L22_REG_MASTER_A_VOL, &vol);
  }

  if (clock_status != I2C_OK) {
    blink_forever(1, 250, 250, 1000); /* clock timeout: HSE/PLLI2S not ready */
  } else if (status == I2C_ERR_NACK) {
    blink_forever(5, 80, 80, 1200); /* no device answered */
  } else if (status != I2C_OK) {
    blink_forever(10, 60, 60, 1200); /* timeout / bus stuck */
  } else if ((id & CS43L22_ID_MASK) != CS43L22_ID ||
             vol != codec_volume_reg()) {
    blink_forever(2, 250, 250, 1000); /* bus OK, but values wrong */
  } else {
    while (1) {
      now = systick_millis();

      if (poll_pads()) {
        ui_dirty = 1;
      }
      if (poll_buttons()) {
        ui_dirty = 1;
      }
      /* Pot values are not on screen for now: sampling them must not force a
       * redraw, or a jittery input pins the display at its 20 Hz ceiling. */
      (void)poll_pots();

      /* Redraw at a fixed rate, never inside the pad scan. One changed page is
       * ~11.5 ms of blocking I2C at 100 kHz, which stalled the scan loop and
       * stretched the debounce; 50 ms of display lag costs nothing by ear. */
      if (ui_dirty && (now - last_ui) >= UI_REFRESH_MS) {
        ui.volume = codec_get_volume();
        ui_render(&e, &ui);
        ssd1306_update();
        ui_dirty = 0;
        last_ui = now;
      }
      systick_msec_delay(1);
    }
  }
}
