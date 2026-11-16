/* bus_iohid.c builds its real IOKit bus on macOS; the PS5 has none (the
 * kit's winebus has stubs here), so the host test links stubs. */
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include "windef.h"
#include "winternl.h"
NTSTATUS iohid_bus_init(void *args) { return STATUS_NOT_IMPLEMENTED; }
NTSTATUS iohid_bus_wait(void *args) { return STATUS_NOT_IMPLEMENTED; }
NTSTATUS iohid_bus_stop(void *args) { return STATUS_NOT_IMPLEMENTED; }
