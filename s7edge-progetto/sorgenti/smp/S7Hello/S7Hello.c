// S7Hello: app EFI minima per provare "pw boot" (LoadImage/StartImage da FAT in RAM disk).
// Se parte, StartImage restituisce 0x7357 (uno stato "warning" riconoscibile), cosi' si distingue da "mai partita".
#include <Uefi.h>
#include <Library/UefiBootServicesTableLib.h>

EFI_STATUS
EFIAPI
S7HelloMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINT64 Mp;

  __asm__ volatile ("mrs %0, mpidr_el1" : "=r" (Mp));
  (VOID)Mp;
  return (EFI_STATUS)0x7357;
}
