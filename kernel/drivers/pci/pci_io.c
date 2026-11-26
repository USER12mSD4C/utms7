#include "../../../include/io.h"
#include "../../../include/types.h"
void pci_outl(u16 port, u32 val){ outl(port,val); }
u32 pci_inl(u16 port){ return inl(port); }
