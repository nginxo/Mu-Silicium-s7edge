# Windows: mappa del percorso (valutazione onesta, 9 dicembre 2026)

Obiettivo ragionevole: Windows 11/10 ARM64 (WinPE) caricato dall'UEFI. NON Windows 10 Mobile (ARM32, closed source,
nessun driver per Exynos). L'UEFI attuale e' AArch64 (giusto per Windows ARM64).

## Cosa serve (ordine)
1. Trasferire un'immagine grande nella RAM del telefono. Opzioni: USB (adb push custom) o lettura da microSD/UFS.
   La partizione BOOT ha 40 MB: non basta per WinPE (boot.wim ~400 MB+). => USB o storage sono indispensabili.
2. UEFI completo per Windows: tabelle ACPI (sottomodulo Silicium-ACPI c'e'), SMP via PSCI (S-Boot/TrustZone lo
   offre: Linux usa CPU_ON), GICv2 + timer (gia' usati dall'UEFI per il timer), memory map corretta (RAM alta 0x880000000).
3. Un boot manager: bootmgfw.efi ARM64 + BCD + boot.wim caricato in un RAM disk UEFI (protocollo EFI RamDisk) oppure da
   un volume FAT esposto come SimpleFileSystem.
4. Driver Windows: grafica = BasicDisplay con il framebuffer GOP (gia' disponibile). Storage dopo il boot: serve un driver
   miniport per UFS Exynos o SD DWMMC (non esistono; WinPE in RAM ne puo' fare a meno). Input: USB host o tastiera.
5. Driver SoC per kernel NT: HAL per GICv2 (Windows ARM64 lo supporta), timer generico ARM (ok). Per piu' core serve ACPI MADT giusto.

## Stato
- (1) USB: driver scritto, bloccato dal chip MUIC (fix in corso: HSI2C + CONTROL1=0x49, vedi 02-usb.md).
- (2) Nessun lavoro su ACPI/SMP.  (3)(4) Nessun lavoro.
## Rischi noti
- Windows 11 ARM64 richiede ARMv8.1+ e certe estensioni: Cortex-A53/Exynos M1 sono ARMv8.0 => Windows 11 puo' rifiutare di avviarsi;
  Windows 10 ARM64 (build 19041-ish) va su ARMv8.0 (verificare). Cache/errata e istruzioni crittografiche (la CPU le ha: +crypto).
- Senza debug seriale/USB ogni prova e' lenta (foto della webcam).
