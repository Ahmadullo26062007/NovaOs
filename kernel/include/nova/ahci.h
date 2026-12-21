/* NovaOS — AHCI (SATA) host controller driver. */
#ifndef NOVA_AHCI_H
#define NOVA_AHCI_H

/* Initialises every AHCI controller found on the PCI bus and registers a
 * block device for each SATA disk. Returns the number of disks found. */
int ahci_init(void);

#endif
