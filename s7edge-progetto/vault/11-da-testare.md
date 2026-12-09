# Bug aperti e cose da testare (aggiornato 10 dic 2026)

## Da testare (serve hardware / un'occasione)
- **Scheda microSD FAT32/GPT esterna (formattata da Windows)** (formattata da Windows, tipo chiavetta d'installazione): l'utente non ce l'ha ora. Provare `sd mount` + `sd connect`
  e vedere se il firmware crea le partizioni e SimpleFileSystem. Finche' non c'e', si prova con la scheda di sviluppo formattata da noi (vedi 03-storage.md).
- Scheda FAT con file grossi (>4 GB) e nomi lunghi: non provati.
- Scheda diversa da quella da 119 GiB SanDisk (es. SDHC da 32 GB, scheda lenta/non high-speed): il bring-up assume SDXC con high-speed.
- Estrazione/reinserimento della scheda a telefono acceso (hotplug): non gestito.

- La nostra scheda GPT/FAT32 formattata da mkcard.py funziona (letta e scritta dal firmware); resta da provare una scheda formattata da Windows (FAT32/exFAT, MBR o GPT).
- exFAT: il firmware non ha driver exFAT (solo FAT32): una scheda exFAT non si monta.

## Bug noti / limiti
- **BUG: scrittura a 4 bit sulla microSD fallisce** (DCRC + EBE in RINTSTS, DAT0 non vede il CRC status), a qualsiasi clock; a 1 bit va. Provati senza effetto: drive e pull dei pad gpj0
  (0x15690008/0c), fasi CLKSEL (0xA8), clock 400 kHz, 1 blocco, FIFOTH diversi. Soluzione provvisoria: scrittura a 1 bit (ACMD6+CTYPE per ogni scrittura, ~6 MB/s).
  Ipotesi da indagare: uscita dei pad DAT1-3 (gpj0-4..6), CARDTHRCTL/UHS_REG, ENABLE_SHIFT, SYSREG_FSYS1, sequenza vendor (dw_mmc-exynos.c) a 4 bit.
- `sd connect` va fatto DOPO `sd wen 1` se si vuole scrivere (la partizione copia il flag sola lettura).
- Dopo un errore di scrittura la scheda resta bloccata finche' non si riavvia (serve riavvio dell'UEFI).
- Il bring-up della microSD richiede `sd mount` a mano (non parte da solo all'avvio).
- Scrittura microSD: funziona (a 1 bit), vedi STATO.md.
- `sd connect` su scheda ext4 grezza: ritorna NOT_FOUND (nessun driver FS), non e' un bug.
- Timer: il registro cntfrq_el0 e' vuoto su questo SoC (errata): le misure di tempo vanno calibrate con Stall().
- I nomi comandi `sd` usano numeri ESADECIMALI (es. `sd bench 2048 0x2000`).
