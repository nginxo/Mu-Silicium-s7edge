// Stub inserito da patch.py al posto di "smc #0" nella routine SMCCC di ntoskrnl (RVA 0x200258).
// Entra con x0 = ID funzione, x1.. = argomenti. Per PSCI CPU_ON (0xC4000003) salva entry (x2) e context id (x3) in una mailbox
// (coda della pagina .data del kernel, VA 0x141005800) e al posto di entry passa l'indirizzo fisico di un trampolino che il
// core secondario (MMU spenta) esegue: legge il proprio MPIDR, carica x0 = context id e salta all'entry vero di Windows.
// Il firmware Samsung (PSCI 0.1) non passa il context id in x0: questo lo ricostruisce.
.text
.globl stub
stub:
Lstart:
    movz    w9, #3
    movk    w9, #0xC400, lsl #16
    cmp     x0, x9
    b.ne    Lsmc
    adr     x13, Lstart             // il kernel e' rilocato (ASLR): indirizzi solo relativi allo stub (RVA 0x5590B0)
    movz    x14, #0xc750
    movk    x14, #0xaa, lsl #16     // 0x1005800 - 0x5590B0
    add     x13, x13, x14           // x13 = VA del trampolino (pagina dati in coda a .data, +0x800)
    str     x13, [x13, #0x1f8]      // diagnostica: VA della pagina (il guardiano ricava la base del kernel)
    ubfx    x10, x1, #8, #4         // Aff1
    and     x11, x1, #3             // Aff0 (core)
    add     x10, x11, x10, lsl #2
    and     x10, x10, #7            // slot 0..7
    add     x12, x13, #0x100        // mailbox = trampolino + 0x100
    add     x12, x12, x10, lsl #4   // 16 byte per slot
    stp     x2, x3, [x12]           // entry, context id
    adr     x15, Ltpl               // copia il trampolino (36 byte) nella pagina RW
    ldp     x16, x17, [x15]
    stp     x16, x17, [x13]
    ldp     x16, x17, [x15, #16]
    stp     x16, x17, [x13, #16]
    ldp     x16, x17, [x15, #32]
    stp     x16, x17, [x13, #32]
    ldp     x16, x17, [x15, #48]
    stp     x16, x17, [x13, #48]
    dc      cvac, x13               // porta tutto fino al PoC: il core nuovo parte con MMU e cache spente
    dc      cvac, x12
    dsb     sy
    at      s1e1r, x13
    isb
    mrs     x14, par_el1
    tbnz    x14, #0, Lsmc           // traduzione fallita: chiamata normale
    and     x14, x14, #0xfffffffff000
    and     x15, x13, #0xfff
    orr     x2, x14, x15            // entry = indirizzo fisico del trampolino
Lsmc:
    smc     #0
    .word   0x14000000              // b <ritorno>: ricalcolato da patch.py
    .balign 8
Ltpl:                               // trampolino (14 istruzioni + nop, eseguito dal core secondario con MMU spenta)
    mrs     x1, mpidr_el1
    ubfx    x2, x1, #8, #4
    and     x1, x1, #3
    add     x1, x1, x2, lsl #2
    and     x1, x1, #7
    adr     x3, . + 0xec            // mailbox a +0x100 dall'inizio del trampolino
    add     x3, x3, x1, lsl #4
    ldp     x4, x0, [x3]
    mrs     x5, S3_1_C15_C2_1       // CPUECTLR_EL1 (Cortex-A53): bit 6 = SMPEN
    str     x5, [x3, #0x80]         // diagnostica: valore letto (letto dal guardiano)
    orr     x5, x5, #0x40
    msr     S3_1_C15_C2_1, x5
    isb
#ifdef PARK
    b       .                       // prova diagnostica: il core secondario si ferma qui (non esegue il codice di Windows)
#else
    br      x4
#endif
    nop
    nop
