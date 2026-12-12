/*
 * core/pci.c - see core/pci.h.
 */
#include "pci.h"

static const gma900_pci_device k_devices[] = {
    {GMA900_PCI_DEVICE_915G, "Intel 915G/915GV/910GL (GMA 900)"},
    {GMA900_PCI_DEVICE_E7221, "Intel E7221 (GMA 900)"},
    {GMA900_PCI_DEVICE_915GM, "Intel 915GM/915GMS/910GML (GMA 900)"},
};

const gma900_pci_device *gma900_pci_supported(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(k_devices) / sizeof(k_devices[0]);
    }
    return k_devices;
}

bool gma900_pci_is_supported(uint16_t vendor, uint16_t device)
{
    size_t count = 0;
    const gma900_pci_device *devices = gma900_pci_supported(&count);

    if (vendor != GMA900_PCI_VENDOR_INTEL) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (devices[i].device == device) {
            return true;
        }
    }
    return false;
}

const char *gma900_pci_name(uint16_t device)
{
    size_t count = 0;
    const gma900_pci_device *devices = gma900_pci_supported(&count);

    for (size_t i = 0; i < count; i++) {
        if (devices[i].device == device) {
            return devices[i].name;
        }
    }
    if (device == GMA900_PCI_DEVICE_915GM_FUNCTION1) {
        return "Intel 915GM legacy function 1 (not used by WDDM)";
    }
    return "unknown GMA 900 family device";
}

bool gma900_pci_is_secondary_function(uint16_t device)
{
    return device == GMA900_PCI_DEVICE_915GM_FUNCTION1;
}
