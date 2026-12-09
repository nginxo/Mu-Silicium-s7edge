Modifiche locali al sottomodulo Mu_Basecore (base: commit 3c9c7b2e211e62d2a954ad760a36fe05adc43aa3).
Applicare dalla radice del repo, dopo aver inizializzato i sottomoduli:

    git -C Mu_Basecore apply ../patches/Mu_Basecore-s7edge.patch

Riguardano i contatori ARM (errata cntfrq_el0 vuoto), BootManagerMenu, UsbBus.h, AsmMacroLib.h e AuthVariableLib.
