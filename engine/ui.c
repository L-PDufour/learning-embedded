#include "ui.h"
#include "engine.h"
#include "ssd1306.h"
#include <stdint.h>

/* Pitch-class names. MusicNote is chromatic from NOTE_C0, so the octave is
 * index arithmetic; only the 12 pitch classes need naming. */

// static const char *const pitch_class[12] = {"C",  "C#", "D",  "D#", "E", "F",
//                                             "F#", "G",  "G#", "A",  "A#",
//                                             "B"};

// static void note_name(MusicNote note, char *out) {
//   const char *s;
//   int k;
//   int i = 0;
//
//   if (note == NOTE_REST) {
//     out[0] = '-';
//     out[1] = '\0';
//     return;
//   }
//   k = (int)note - (int)NOTE_C0;
//   s = pitch_class[k % 12];
//   while (s[i] != '\0') {
//     out[i] = s[i];
//     i++;
//   }
//   out[i] = (char)('0' + (k / 12));
//   out[i + 1] = '\0';
// }

// static void pattern_token(char *out, MusicNote note) {
//   char name[4];
//
//   if (note == NOTE_REST) {
//     out[0] = '.';
//     out[1] = '.';
//     return;
//   }
//   note_name(note, name);
//   out[0] = name[0];
//   out[1] = name[1];
// }

// static void pattern_row(char *out, const Engine *engine) {
//   uint32_t pos = 0;
//   uint32_t step;
//   uint32_t current;
//   uint32_t count;
//   char token[2];
//
//   current = engine_get_current_step(engine);
//   count = engine_get_num_steps(engine);
//
//   out[pos++] = 'S';
//   out[pos++] = (char)('0' + (current + 1));
//   out[pos++] = ' ';
//
//   for (step = 0; step < count; step++) {
//     pattern_token(token, engine_get_step(engine, step));
//     if (step == current) {
//       out[pos++] = '[';
//       out[pos++] = token[0];
//       out[pos++] = token[1];
//       out[pos++] = ']';
//     } else {
//       out[pos++] = token[0];
//       out[pos++] = token[1];
//     }
//   }
//   out[pos] = '\0';
// }

static const char *ui_wave_name(WaveType wave) {
  switch (wave) {
  case WAVE_SQUARE:
    return "SQR";
  case WAVE_SAW:
    return "SAW";
  case WAVE_TRIANGLE:
    return "TRI";
  case WAVE_SINE:
    return "SINE";
  default:
    TB_UNREACHABLE();
    return "?";
  }
}

static const char *ui_filter_name(FilterType filter) {
  switch (filter) {
  case FILTER_NONE:
    return "NONE";
  case FILTER_BAND_PASS:
    return "BP";
  case FILTER_LOW_PASS:
    return "LP";
  case FILTER_HIGH_PASS:
    return "HP";
  default:
    TB_UNREACHABLE();
    return "?";
  }
}

static const char *ui_mode_name(Mode mode) {
  switch (mode) {
  case LOOP:
    return "LOOP";
  case EDITING:
    return "EDIT";
  case PLAY:
    return "PLAY";
  default:
    TB_UNREACHABLE();
    return "?";
  }
}

void ui_render(Engine *engine, const UiStatus *status) {
  TB_ASSERT(engine != 0);
  TB_ASSERT(status != 0);

  ssd1306_clear(); /* else characters ghost between frames */

  ssd1306_draw_string(0, 0, ui_mode_name(engine_get_mode(engine)));
  ssd1306_draw_string(0, 1, "WAVE");
  ssd1306_draw_string(30, 1, ui_wave_name(engine_get_wave(engine)));
  ssd1306_draw_string(60, 1, "FILT");
  ssd1306_draw_string(90, 1, ui_filter_name(engine_get_filter(engine)));
}
