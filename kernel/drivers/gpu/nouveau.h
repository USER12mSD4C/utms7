#ifndef NOUVEAU_H
#define NOUVEAU_H

#include "../../../include/types.h"
#include "../pci/pci.h"

int nouveau_init(pci_dev_t *pci);
int nouveau_present(void);
int nouveau_get_diag(char *out, int max);

#endif
