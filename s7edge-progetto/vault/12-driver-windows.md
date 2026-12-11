# Driver Windows (ARM64) per l'S7 edge: toolchain, driver, prove (10 dic 2026, notte)

## Toolchain (nessun WDK installato: si usa NuGet + clang di WSL)
- Pacchetti NuGet scaricati in `C:\Users\Public\wdk\` (zip + cartelle scompattate): `microsoft.windows.wdk.arm64`, `microsoft.windows.sdk.cpp`, `microsoft.windows.sdk.cpp.arm64`, versione 10.0.26100.6584 (header 10.0.26100.0).
- Compilazione: `build\build-winufs.sh` (miniport storport), `build\build-winkeys.sh` (KMDF 1.19 + VHF). Si lanciano da PowerShell: `wsl -d Ubuntu -u root -- bash "/mnt/c/.../build/build-winufs.sh"`. Da Git Bash il percorso viene convertito male: usare PowerShell.
- clang `--target=aarch64-pc-windows-msvc` + `lld-link /driver`. `vhfkm.lib` e' fatta con cl e chiede intrinseci MSVC: `sorgenti\winkeys\shim.c` (usare `__asm__("nome")`, perche' il nome e' "builtin"). Uscita in `out\winufs\*.sys`.
- Driver non firmati: il BCD del WinPE ha `testsigning` (16000049) e `nointegritychecks` (16000048) sul loader {7619dcc9-...}. bcdedit non serve (richiede admin): si modifica l'hive con `hivexregedit --merge` (WSL, pacchetto libwin-hivex-perl). Vedi `strumenti\ramdisk\mkmedia-ufs.sh`.

## Dispositivi ACPI aggiunti al DSDT (`sorgenti\acpi\DSDT.asl`)
- `UFS0` HID `SMSG0001`, `_CCA 0`, memoria 0x155A0000 (0x2000): per `ufsexy.sys`.
- `KEY0` HID `SMSG0002`, memoria 0x10580000 (0x1000, GPIO ALIVE): per `s7keys.sys`.

## ufsexy.sys (sorgenti\winufs\ufsexy.c)
Perche' non basta `storufs.sys` inbox (che si lega a `ACPI\CC_010901`): l'HCI Exynos ha il quirk UFSHCI_QUIRK_BROKEN_DWORD_UTRD (offset/lunghezze UTRD in byte), che il driver Microsoft non conosce.
Miniport storport a polling, 1 slot, comando alla volta, LUN 0 come Bus0/Target0/Lun0. Parte dallo stato lasciato da S-Boot/UEFI (HCE=1, link su): riprogramma UTRL, sveglia il device con START STOP UNIT alla W-LUN 0xD0. Layout UCD: comando +0, risposta +0x200, PRDT +0x400. Supporta lettura E scrittura (UFS R/W autorizzata, vedi memoria utente).
INF: `sorgenti\winufs\ufsexy.inf` (HW ID `ACPI\SMSG0001`). Carico a mano nel WinPE con `drvload`.

## s7keys.sys (sorgenti\winkeys\s7keys.c)
KMDF + VHF: tastiera HID virtuale. GPIO attivi bassi: Vol Su = GPA0[3] -> '1', Vol Giu = GPA0[4] -> '2', Home = GPA0[5] -> '3', Power = GPA2[4] -> '4'. Indirizzi: GPA0 DAT = 0x10580004, GPA2 DAT = 0x10580044 (NB: l'appunto in 05-pulsanti.md con 0x10580044/0x10580064 e' sbagliato: banco GPA2 = +0x40, GPA3 = +0x60; vedi KeypadDeviceLib.c). Menu batch con `choice /c 1234`.

## SMP: stato (da `pw boot`)
- `pw boot 11` (park + FADT senza PSCI + WDT spento) e `pw boot 21` (park + guardiano sul core 3): Windows parte, scrive le prime righe di `info.cmd` e poi si pianta (dopo `ver`); non e' un problema del watchdog.
- Modi nuovi di `pw boot`: 0x20 = guardiano su core 3 (A53 0x103, tolto dalla MADT), 0x40 = parcheggia solo A53 (core 1,2), 0x80 = solo core 1. Il guardiano scrive in INFORM4 `0xD | maschera core con mailbox usata (bit 16..23) | contatore`: dopo il reset `peek 105c0810` dice quali core Windows ha tentato di avviare.

## RISULTATO 11 dic 2026 (notte): WINDOWS VEDE IL DISCO UFS DELL'S7 EDGE
diskpart nel WinPE 19041 (RAM disk) mostra `Disk 0  Online  29 GB  Gpt`: `ufsexy.sys` (miniport storport, `sorgenti\winufs\ufsexy.c`) legge il GPT dell'UFS interno.

### Cosa e' servito (in ordine, ognuno trovato con prove; cicli di prova ~13 min ciascuno con `strumenti\telefono\ciclo.ps1`)
1. **Firma**: i driver non firmati non si installano nemmeno in WinPE. Cert di test (`strumenti\winsign\firma.ps1`, firma `.sys` e `.cat` con signtool+makecat), cert messo in ROOT e TrustedPublisher dell'hive SOFTWARE (`mkcertreg.py`), BCD con testsigning + nointegritychecks (`hivexregedit`, bcdedit chiede admin). INF con `CatalogFile` + GUID di classe giusti (SCSIAdapter `{4D36E97B-E325-11CE-BFC1-08002BE10318}`, System `{4D36E97D-...}`: i miei primi erano sbagliati).
2. **PE**: `lld-link /base:0x1C0000000 /subsystem:native,10.0 /osversion:10.0 /version:10.0 /tsaware:no` (con la base di default `0x140000000` il kernel da' STATUS_CONFLICTING_ADDRESSES 0xC0000018).
3. **storport**: `AdapterInterfaceType = ACPIBus (17)`, `NumberOfAccessRanges = 6` (come storufs.sys), `ObReferenceObject(DriverObject)` se si usa un work item, e per evitare STATUS_DEVICE_CONFIGURATION_ERROR (0xC0000182) `MaxNumberOfIO/MaxIOsPerLun/InitialLunQueueDepth` != 0, `TaggedQueuing`, `MultipleRequestPerLu`, `ResetTargetSupported`, `FeatureSupport |= STOR_ADAPTER_DMA_V3_PREFERRED`. Un interrupt nel DSDT (SPI 209 = GSIV 241) c'e' ma il driver lavora a polling (IE=0).
4. **Memoria uncached = Device memory su ARM64**: niente memcpy/memset non allineati (fault): accessi a byte (`UcZero/UcCopyTo`).
5. **Cache non coerente**: l'HCI scrive in RAM senza passare dalla cache: `dc civac` per VA attorno a ogni trasferimento (`DcRange`), `MapBuffers = STOR_MAP_ALL_BUFFERS`. Sintomo senza: READ CAPACITY letto come zeri => Windows crede settori da 512 byte => READ(10) da 512 B mentre il device manda 4096 => OCS 7 (FATAL_ERROR) => rc -4.
6. **MODE SENSE(6/10)**: l'HCI va in OCS 7 se il device risponde con meno dei dati attesi: risposta sintetica dal driver (header di 4/8 byte, scrivibile).
7. IOCTL `SRB_FUNCTION_IO_CONTROL` (FIRMWARE `0x1B0780`, HYBRID, ...): rispondere INVALID_REQUEST va bene.

### Metodi di debug senza seriale (da riusare)
- PMU INFORM4 `0x105C0810` (sopravvive al reset): il driver scrive `0x7sdddddd`; l'UEFI lo legge con `peek 105c0810` (`leggi-traccia.ps1`). Il guardiano del watchdog (core 3) lo lascia stare se il nibble alto e' 7.
- Anello di log in RAM + work item a PASSIVE che lo scrive nel registro (`Z_L00..`), mostrato da `reg query ... | find "Z_L"` nel `ufstest.cmd`.
- Console WinPE a 64 px (`0x00400000`), ~40 righe: unica dimensione leggibile dalla webcam. `echo ... 0>> file` e' un redirect di handle: serve lo spazio prima di `>>`.
- SetupAPI: `type X:\Windows\INF\setupapi.dev.log | find "!!!"`.

## ESITO FINALE 11 dic mattina (cicli 41-53)
- Dopo la cache e il MODE SENSE, Windows vedeva il disco (`Disk 0 Online 29 GB`, TOSHIBA THGBF7G8K4LBATRA) ma solo la partizione protettiva MBR. I dati letti erano corretti (log dei dword chiave: `EFI PART`, CRC header 0x0cbe9be3, primo dword array 0xebd0a0a2, backup header 0xb60f9a70; identici a TWRP: `adb exec-out dd if=/dev/block/sda bs=4096 count=12` e CRC32 in Python).
- Causa: GPT Samsung con `HeaderSize = 512` (CRC valido su 512 byte): Windows la scarta. Fix: in lettura, per LBA 1 e ultimo LBA, `HeaderSize := 92` e CRC32 ricalcolato (`PatchGptHeader`). Risultato: `list partition` mostra le 18 partizioni giuste.
- Per leggere il buffer dei dati serve un VA: `Srb->DataBuffer` e `StorPortGetSystemAddress` sono NULL (anche con STOR_MAP_ALL_BUFFERS); funziona `StorPortGetOriginalMdl` + `MmGetSystemAddressForMdlSafe(Mdl, NormalPagePriority | MdlMappingNoExecute)` (non rilasciato: possibile perdita). La cache la gestisco con `DcFlushAll` (set/way) prima e dopo ogni DMA (con una sola CPU). `KeFlushIoBuffers` e `MmMapIoSpace` sulla RAM facevano crash.
- Montaggio automatico delle partizioni Android = schermata blu (codice non leggibile dalla webcam). Con `san policy=OfflineAll` eseguito prima di `drvload` tutto e' stabile (`mountvol` mostra solo X:).
- Scrittura bloccata nel driver (ALLOW_WRITES 0): GPT del telefono verificata identica (hash) prima e dopo.
- Dumper di sicurezza: `adb exec-out dd if=/dev/block/sda ...` da TWRP e' SOLA lettura e funziona con `MSYS_NO_PATHCONV=1` da Git Bash.

## Aggiunte 11 dic (lavoro senza il telefono, nessun reset)
- **Codice della schermata blu in INFORM4**: `ufsexy.c` registra `KeRegisterBugCheckCallback`; il callback legge `KiBugCheckData` del kernel di WinPE (ntoskrnl.exe 10.0.19041 ARM64 estratto dal boot.wim; RVA **0xC2E620**, trovato disassemblando `KeBugCheck2`: `stp x9,x27,[x19]` con x19 = 0x140C2E620; `KeBugCheckEx` esportata a RVA 0x3B47C0, usata per ricavare la base) e scrive `0x7B | codice(12 bit) | parametro1(12 bit)` in PMU INFORM4. `leggi-traccia.ps1` lo decodifica ("BSOD: codice stop = 0x..."). Vale SOLO per questo kernel; se l'intestazione PE non torna il callback non fa nulla (Z_E2_bc nel registro: 0 = attivo, 1..4 = motivo).
- **Scrittura sicura**: `ufsexy.c` ha `WRITE_CACHE_ONLY` (build `ufsexy-wcache.sys`): WRITE(10)/(16) ammesse solo dentro CACHE (partizione 15, LBA 1148928..1200127), tutto il resto protetto. Il default (`ufsexy.sys`) resta senza scritture.
- **Varianti di test**: `strumenti\telefono\ciclo.ps1 -Test <nome> -Sys <driver>` (`prepara-variante.ps1`): test `ufstest` (partizioni, come prima), `mounttest` (SENZA SAN policy: provoca il BSOD e ne legge il codice), `rwtest` (formatta NTFS la partizione 15 e scrive un file, richiede `-Sys ufsexy-wcache`), `keytest` (contatori tasti `Z_K*` e touch `Z_T*`).
- **Tasti**: `s7keys` ora conta le pressioni (`Z_K0_volup`, `Z_K1_voldown`, `Z_K2_home`, `Z_K3_power`, `Z_KA/KB` = valori grezzi GPIO) in un work item a PASSIVE.
- Touchscreen: vedi `13-touch.md`.
