// ck32 FILE [OFFSET LEN]  -> checksum (rotl1 + xor di parole LE da 32 bit, coda a zero) come i comandi dell'UEFI. Stampa 8 cifre esadecimali.
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
int main(int c, char **v) {
  FILE *f = fopen(v[1], "rb"); if (!f) return 2;
  unsigned long long off = c > 2 ? strtoull(v[2], 0, 0) : 0, len = c > 3 ? strtoull(v[3], 0, 0) : ~0ull;
  fseeko(f, off, SEEK_SET);
  static unsigned char b[1 << 22]; uint32_t s = 0; unsigned long long left = len;
  while (left) { size_t want = left < sizeof b ? left : sizeof b; size_t n = fread(b, 1, want, f); if (!n) break; left -= n;
    size_t i = 0; for (; i + 4 <= n; i += 4) { uint32_t w = b[i] | b[i+1] << 8 | b[i+2] << 16 | (uint32_t)b[i+3] << 24; s = (s << 1 | s >> 31) ^ w; }
    if (i < n) { uint32_t w = 0; for (size_t j = 0; i + j < n; j++) w |= (uint32_t)b[i+j] << 8*j; s = (s << 1 | s >> 31) ^ w; } }
  printf("%08x\n", s); return 0; }
