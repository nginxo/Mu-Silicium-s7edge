# Display e fps

## Fatti verificati
- Il display e' pilotato dal framebuffer di S-Boot: 1440x2560 BGRA a 0xE2A00000 (0xE10000 byte, stride 1440 px).
  Panel s6e3hf4 (SVC OCTA AMOLED). L'UEFI lo disegna con SimpleFbDxe + il nostro FillRect.
- Refresh: nella SEC (PlatformSecLib) il fork scrive DECON 0x13960070 (trigger HW/SW). Dopo, il refresh continua
  da solo (HW trigger, TE), quindi disegnare in memoria + WriteBackDataCacheRange basta.
- Registri DECON (kernel vendor 3.18, regs-decon.h): INTERRUPT_ENABLE 0x40 (bit12 FRAME_DONE_INT_EN, bit0 INT_EN),
  INTERRUPT_PENDING 0x48 (write-1-to-clear), HW_SW_TRIG_CONTROL 0x70, SHADOW_UPDATE 0x60, IDMA_G1 0x13952000
  (+0x74 = indirizzo fb). Fonte nostra: src/mainline/hero_decon/hero_decon.c (60 Hz con TE, frame-done irq).
- Su Linux (ieri) il pannello e' risultato limitato a ~30 fps in certe condizioni (causa non cercata, STATO.md di pmOS).

## Test fps nell'UEFI (patch-fps.py, tick 70)
- Riga 18: numero di FRAME_DONE contati in 1 s (= fps reali del pannello).
- Riga 19: frame disegnati dalla CPU in 1 s sincronizzati sul FRAME_DONE (rettangolo 300x300 verde che si sposta).
- Riga 20: PENDING grezzo a fine misura. Riga 21: INT_EN prima della misura.
- Se la riga 18 e' 0: [IPOTESI] PENDING non si aggiorna senza INT_EN bit12|bit0 (da abilitare, GIC non instradato).
## Non fatto
- Nessun driver DRM (non serve ad un UEFI); la fluidita' in UEFI dipende solo dal disegno CPU + cache.

## RISULTATI MISURATI (9 dicembre 2026, 17:45): `adb shell fps` conta i FRAME_DONE in 1 s
- Stato lasciato da S-Boot: HW_SW_TRIG_CONTROL (0x13960070) = 0x00001290 -> 30 fps.
- Azzerando il bit 12 (TRIG_AUTO_MASK_TRIG): `adb shell "poke 0x13960070 0x290"` -> 42 fps (0x2a). Rimettendo 0x1290 -> 30.
- [IPOTESI] un frame impiega ~23,8 ms (limite DSI/clock del blocco display lasciato da S-Boot; DSI HS clock del pannello nel dtsi vendor = 1100 Mbps);
  con la maschera automatica DECON salta un TE ogni due (30 fps). Per 60 fps servono clock piu' alti (CMU_DISP / DSIM PLL):
  da studiare in dsim_reg_8890.c e decon_core.c del kernel vendor. La CPU disegna ~32 frame/s sincronizzati sul FRAME_DONE.
- INT_EN DECON lasciato da S-Boot = 0x01141101. Il pending FRAME_DONE (bit 12) si aggiorna anche senza abilitarlo.
