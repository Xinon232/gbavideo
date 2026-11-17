/* Halim Jarrar, 2026. GPL-3.0-or-later. Keys, read once per frame (input.h). */
#include "input.h"
#include "audio.h"
#include "hw.h"

unsigned input_held;
static unsigned previous;
static uint32_t last_vbl, down_since[10];
static unsigned guard;
static uint32_t quiet_since;     /* guard: keys all up since this VBlank */
#include "stats.h"

void input_guard(void) { guard = 1; quiet_since = vblank_count; STATS->guard = 1; }

static unsigned take_seen(void) {
  uint16_t ime = R16(REG_IME);
  R16(REG_IME) = 0;
  unsigned s = keys_seen;
  keys_seen = 0;
  R16(REG_IME) = ime;
  return s;
}

void input_reset(void) {
  take_seen();
  previous = input_held = keys_held();
  last_vbl = vblank_count;
  for (unsigned i = 0; i < 10; i++) down_since[i] = vblank_count;
}

unsigned input_frame(void) {
  uint32_t v = vblank_count;
  if (v - last_vbl > STATS->input_gap_max && v - last_vbl < 600) STATS->input_gap_max = v - last_vbl;
  unsigned seen = take_seen();
  unsigned held = keys_held();
  if (guard && !previous && v - quiet_since >= INPUT_QUIET) { guard = 0; STATS->guard = 0; }
#ifdef GBV_KEY_LATCH
  /* test build: Phase 1's latch (every rising edge the interrupt saw since
   * the last frame is a press, also of a key held across a busy stretch) */
  (void)seen;
  unsigned pressed = keys_take_edges();
#else
  unsigned brief = (v - last_vbl <= INPUT_GAP) ? seen & ~held & ~previous : 0;
  unsigned pressed = (held & ~previous) | brief;
#endif
  for (unsigned i = 0; i < 10; i++)
    if ((held >> i & 1) && !(previous >> i & 1)) down_since[i] = v;
  if (guard && (held || previous)) quiet_since = v;   /* still down, or just let go */
  previous = input_held = held;
  last_vbl = v;
  return guard ? 0 : pressed;
}

uint32_t input_held_for(unsigned key) {
  for (unsigned i = 0; i < 10; i++)
    if (key == 1u << i) return (input_held & key) ? vblank_count - down_since[i] : 0;
  return 0;
}
