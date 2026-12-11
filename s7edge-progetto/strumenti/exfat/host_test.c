// Prova su PC del nucleo exFAT (stesso ExFatCore.h del firmware). Uso: host_test IMMAGINE [OFFSET_BYTE]
// Stampa: "F percorso dimensione checksum" per ogni file (checksum = rotazione a sinistra di 1 bit + XOR di parole LE da 32 bit,
// come i piani di scrittura microSD), "D percorso" per le directory, e controlla lettura a pezzi dispari, seek all'indietro e ricerca senza maiuscole.
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
typedef uint8_t UINT8; typedef uint16_t UINT16; typedef uint32_t UINT32; typedef uint64_t UINT64;
typedef uint16_t CHAR16; typedef size_t UINTN; typedef ptrdiff_t INTN; typedef void VOID; typedef int BOOLEAN;
#define CONST const
#define CopyMem(d,s,n) memcpy(d,s,n)
#define SetMem(b,n,v)  memset(b,v,n)
#include "../../sorgenti/exfat/ExFatCore.h"

static FILE *Img; static UINT64 Base;
static INTN RD(VOID *C, UINT64 Off, UINTN Len, VOID *Buf) { (void)C; if (fseeko(Img, Base + Off, SEEK_SET)) return -1; return fread(Buf, 1, Len, Img) == Len ? 0 : -1; }
static VOID *AL(UINTN n) { return malloc(n); }
static VOID FR(VOID *p) { free(p); }
static EXF_VOL V;

static UINT32 Ck(UINT32 s, const UINT8 *d, size_t n) { // n multiplo di 4 tranne l'ultimo pezzo (zero-pad)
  for (size_t i = 0; i < n; i += 4) { UINT32 w = 0; for (size_t j = 0; j < 4 && i + j < n; j++) w |= (UINT32)d[i + j] << (8 * j); s = ((s << 1) | (s >> 31)) ^ w; } return s; }

static void U8(char *o, const CHAR16 *n) { while (*n) { UINT16 c = *n++; if (c < 0x80) *o++ = c; else if (c < 0x800) { *o++ = 0xC0 | (c >> 6); *o++ = 0x80 | (c & 63); } else { *o++ = 0xE0 | (c >> 12); *o++ = 0x80 | ((c >> 6) & 63); *o++ = 0x80 | (c & 63); } } *o = 0; }

static int Errs, Chained;
static void Walk(EXF_NODE *D, const char *path) {
  UINT64 pos = 0; static EXF_NODE E;
  for (;;) {
    INTN r = ExfDirNext(&V, D, &pos, &E);
    if (r == 1) break;
    if (r) { printf("ERRORE dir %s: %d\n", path, (int)r); Errs++; return; }
    char nm[1024], full[4096]; U8(nm, E.Name); snprintf(full, sizeof full, "%s/%s", path, nm);
    if (E.IsDir) { printf("D %s\n", full); EXF_NODE sub = E; Walk(&sub, full); }
    else {
      EXF_NODE f = E; UINT64 off = 0; UINT32 ck = 0; size_t chunk = 99991; UINT8 *b = malloc(chunk + 8); UINTN got;
      // lettura a pezzi dispari (multipli di 4 per tenere il checksum allineato: 99988)
      chunk = 99988;
      while (off < f.Len) { INTN rr = ExfReadAt(&V, &f, off, chunk, b, &got); if (rr || got == 0) { printf("ERRORE read %s off %llu rr %d\n", full, (unsigned long long)off, (int)rr); Errs++; break; } ck = Ck(ck, b, got); off += got; }
      if (!f.NoChain && f.Len > 0) Chained++;
      printf("F %s %llu %08x\n", full, (unsigned long long)f.Len, ck);
      // seek all'indietro + lettura di 4 KiB a meta' file: deve coincidere con una lettura fresca
      if (f.Len > 70000) { UINT8 x[4096], y[4096]; UINTN g1, g2; UINT64 o = (f.Len / 2) & ~3ull; EXF_NODE f2 = E;
        if (ExfReadAt(&V, &f, o, 4096, x, &g1) || ExfReadAt(&V, &f2, o, 4096, y, &g2) || g1 != g2 || memcmp(x, y, g1)) { printf("ERRORE seek %s\n", full); Errs++; } }
      free(b);
    }
  }
}

int main(int argc, char **argv) {
  if (argc < 2) return 2;
  Img = fopen(argv[1], "rb"); if (!Img) { perror("img"); return 2; }
  Base = argc > 2 ? strtoull(argv[2], 0, 0) : 0;
  V.Read = RD; V.Alloc = AL; V.Free = FR;
  INTN r = ExfMount(&V); if (r) { printf("mount fallito %d\n", (int)r); return 1; }
  char lab[64]; U8(lab, V.Label);
  printf("MOUNT ok label=%s cluster=%u settore=%u cl=%u serial=%08x\n", lab, V.ClBytes, V.SecBytes, V.ClCount, V.Serial);
  Walk(&V.Root, "");
  // ricerca senza maiuscole/minuscole
  { EXF_NODE o; CHAR16 n[] = { 'h','e','l','l','o','.','t','x','t' }; r = ExfLookup(&V, &V.Root, n, 9, &o); printf("LOOKUP hello.txt (minuscolo) -> %d\n", (int)r); if (r < 0) Errs++; }
  printf("CATENA_FAT %d file\n", Chained);
  printf("ERRORI %d\n", Errs);
  return Errs ? 1 : 0;
}
