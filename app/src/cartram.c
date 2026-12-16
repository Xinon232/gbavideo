/* halimj, 2026. GPL-3.0-or-later. Spare flashcart RAM (cartram.h). */
#include "cartram.h"
#include "cart_io.h"
#ifdef __arm__
#define MEM ((volatile uint16_t *)0x08800000u)
#define ROM ((volatile uint16_t *)0x08000000u)
#else
static uint16_t mem_host[CRAM_SIZE / 2], rom_host[CRAM_SIZE / 2];
#define MEM ((volatile uint16_t *)mem_host)
#define ROM ((volatile uint16_t *)rom_host)
#endif
unsigned cram_ok;

/* Writes reach the cart RAM: the SuperCard's SDRAM is writable already
 * (cart_sd_init); the EverDrive's ROM write enable (configuration bit 2) is
 * on only while they happen; the Omega's PSRAM takes them as it is. */
static void writes(int on) {
#ifdef __arm__
  if (cart_kind == CART_EDGBA) *(volatile uint16_t *)0x09FC0000u = (uint16_t)(on ? 7 : 3);
#else
  (void)on;
#endif
}

void cram_check(void) {
  volatile uint16_t *m = MEM, *rom = ROM;
  const unsigned last = CRAM_SIZE / 2 - 1;
  cram_ok = 0;
#ifdef __arm__
  if (cart_kind != CART_SUPERCARD && cart_kind != CART_EZFO && cart_kind != CART_EDGBA) return;
#endif
  uint16_t a = m[0], b = m[last], r0 = rom[0], r1 = rom[last];
  writes(1); m[0] = (uint16_t)(a ^ 0xa55au); m[last] = (uint16_t)(b ^ 0x5aa5u); writes(0);
  (void)rom[1];
  unsigned ok = m[0] == (uint16_t)(a ^ 0xa55au) && m[last] == (uint16_t)(b ^ 0x5aa5u) && rom[0] == r0 && rom[last] == r1;
  writes(1); m[0] = a; m[last] = b; if (rom[0] != r0) rom[0] = r0; if (rom[last] != r1) rom[last] = r1; writes(0);
  cram_ok = ok;
}

void cram_put(uint32_t at, const void *src, unsigned n) {
  volatile uint16_t *m = MEM;
  const uint8_t *s = src;
  unsigned i = at & (CRAM_SIZE - 1);
  if (!n) return;
  writes(1);
  if (i & 1) { uint16_t v = m[i >> 1]; m[i >> 1] = (uint16_t)((v & 0xffu) | (unsigned)*s << 8); s++; i++; n--; }
  if (!((uintptr_t)s & 1)) {
    const uint16_t *h = (const uint16_t *)(const void *)s;
    for (; n >= 2; n -= 2, i += 2) m[i >> 1] = *h++;
    s = (const uint8_t *)h;
  } else {
    for (; n >= 2; n -= 2, i += 2, s += 2) m[i >> 1] = (uint16_t)(s[0] | (unsigned)s[1] << 8);
  }
  if (n) { uint16_t v = m[i >> 1]; m[i >> 1] = (uint16_t)((v & 0xff00u) | *s); }
  writes(0);
}

void cram_get(void *dst, uint32_t at, unsigned n) {
  uint8_t *d = dst;
  while (n) {
    unsigned i = at & (CRAM_SIZE - 1), k = CRAM_SIZE - i;
    if (k > n) k = n;
    const volatile uint8_t *s = (const volatile uint8_t *)MEM + i;
    if (!(((uintptr_t)d | i | k) & 3)) {
      const volatile uint32_t *w = (const volatile uint32_t *)(const volatile void *)s;
      uint32_t *o = (uint32_t *)(void *)d;
      for (unsigned j = 0; j < k / 4; j++) o[j] = w[j];
    } else {
      for (unsigned j = 0; j < k; j++) d[j] = s[j];
    }
    d += k; at += k; n -= k;
  }
}
