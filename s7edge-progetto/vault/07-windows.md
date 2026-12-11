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

## Aggiornamento 10 dic 2026: pezzi gia' pronti per il punto 1 e 3
- Immagine grande in RAM da microSD: FATTO (`rd load`, sorgenti\ramdisk\RamDisk.c): 1100 MiB in 50,6 s, in RAM alta (0x8bb400000), esposta come EFI_BLOCK_IO con DevicePath vendor; ConnectController trova GPT + FAT32 dentro. Con exFAT sulla scheda (sorgenti\exfat) un install.wim da piu' di 4 GB si puo' leggere (provato un file di 4500 MiB a offset oltre i 4 GiB).
- Mancano ancora: un WinPE/Windows ARM64 vero (non presente), ACPI/SMP/GIC/timer per Windows, un boot manager. Nota: l'immagine caricata e' memoria BootServicesData: se il loader la deve tenere dopo ExitBootServices va riservata (ora non serve: bootmgfw legge boot.wim prima).
- Nota onesta: la sola lettura di bootmgfw.efi dal RAM disk non dimostra che parta; il test vero richiede una immagine WinPE ARM64 (ADK + add-on WinPE ARM64) e i prerequisiti sopra.

## Aggiornamento 10 dic 2026 (sera): ACPI, SMP, boot da RAM disk (t107)
- Misurato: UEFI a EL1, GICv2 (8 CPU), PSCI 0.1 Samsung: `CPU_ON` 0xC4000003 via SMC accende tutti i core, ma VERSION/FEATURES/AFFINITY_INFO = -1 e x0 non porta il context id. PMU 0x105C2004 + ((cluster<<2)|cpu)*0x80 dice se un core e' acceso.
- ACPI nel firmware (sorgenti\acpi): FADT/MADT/GTDT/DSDT/SSDT verificate dal firmware vivo (`pw acpi`), checksum 0. FILE_GUID di AcpiTables.inf deve restare 7E374E25-8E01-4FEE-87F2-390C23C606CD.
- SMP: parcheggio ACPI (Parking Protocol) in `pw park`, collaudato con `pw wake`. Alternativa PSCI lasciata nel FADT se `pw park 0`.
- `pw boot` carica e avvia un .efi da qualunque SimpleFileSystem (provato dal RAM disk con S7Hello.efi).
- Per provare davvero Windows servono: WinPE ARM64 (ADK), l'immagine in exFAT/FAT sulla microSD, `rd load`, `pw boot 1 /EFI/BOOT/BOOTAA64.EFI` (bootmgfw.efi rinominato) - e occhi sullo schermo/webcam. Previsti blocchi: Windows al primo giro puo' restare su logo o riavviare; senza seriale/USB la diagnosi e' solo visiva.

## Aggiornamento 10 dic 2026 (notte): WinPE 19041 ARM64 PARTE
- Con ADK 19041, t116 e `pw boot c /EFI/BOOT/BOOTAA64.EFI` (RAM disk da microSD) il WinPE arriva al prompt cmd; foto-prova in `prova-winpe-19041-su-s7.png`. Il rischio "ARMv8.0 non basta" vale per Windows 11, NON per Windows 10 19041 (Cortex-A53 rev 4, Model D03). Il "riavvio" visto con bootmgr era il nostro watchdog. Dettagli e trappole in STATO.md.
