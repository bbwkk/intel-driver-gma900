/*
 * core/pci.c - see core/pci.h.
 */
#include "pci.h"

static const gma900_pci_device k_devices[] = {
    {GMA900_PCI_DEVICE_915G, "Intel 915G/915GV/910GL (GMA 900)"},
    {GMA900_PCI_DEVICE_E7221, "Intel E7221 (GMA 900)"},
    {GMA900_PCI_DEVICE_915GM, "Intel 915GM/915GMS/910GML (GMA 900)"},
    {GMA900_PCI_DEVICE_915G_2, "Intel 915G/915GV/910GL (GMA 900)"},
};

static char ascii_upper(char c)
{
    if (c >= 'a' && c <= 'z') {
        return (char)(c - 'a' + 'A');
    }
    return c;
}

static const char *find_token(const char *text, const char *token)
{
    size_t token_length = 0;
    while (token[token_length] != '\0') {
        token_length++;
    }
    for (size_t i = 0; text[i] != '\0'; i++) {
        size_t j = 0;
        while (j < token_length && text[i + j] != '\0' &&
               ascii_upper(text[i + j]) == token[j]) {
            j++;
        }
        if (j == token_length) {
            return text + i + token_length;
        }
    }
    return NULL;
}

static bool parse_hex(const char *text, unsigned digits, uint32_t *value)
{
    uint32_t result = 0;

    for (unsigned i = 0; i < digits; i++) {
        char c = ascii_upper(text[i]);
        uint32_t nibble;
        if (c >= '0' && c <= '9') {
            nibble = (uint32_t)(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            nibble = (uint32_t)(c - 'A' + 10);
        } else {
            return false;
        }
        result = (result << 4) | nibble;
    }
    *value = result;
    return true;
}

bool gma900_pci_parse_hardware_id(const char *hardware_id,
                                  gma900_pci_id_info *info)
{
    const char *token;
    uint32_t value;

    if (hardware_id == NULL || info == NULL) {
        return false;
    }
    for (unsigned i = 0; i < sizeof(*info); i++) {
        ((unsigned char *)info)[i] = 0;
    }

    token = find_token(hardware_id, "VEN_");
    if (token == NULL || !parse_hex(token, 4, &value)) {
        return false;
    }
    info->vendor = (uint16_t)value;

    token = find_token(hardware_id, "DEV_");
    if (token == NULL || !parse_hex(token, 4, &value)) {
        return false;
    }
    info->device = (uint16_t)value;

    token = find_token(hardware_id, "SUBSYS_");
    if (token != NULL) {
        uint32_t subsystem;
        if (parse_hex(token, 8, &subsystem)) {
            info->subsystem_device = (uint16_t)(subsystem >> 16);
            info->subsystem_vendor = (uint16_t)(subsystem & 0xFFFFu);
        }
    }

    token = find_token(hardware_id, "REV_");
    if (token != NULL && parse_hex(token, 2, &value)) {
        info->revision = (uint16_t)value;
    }
    return true;
}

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

bool gma900_pci_is_test_device(uint16_t vendor, uint16_t device)
{
    return vendor == GMA900_PCI_VENDOR_QEMU &&
           device == GMA900_PCI_DEVICE_QEMU_PCI_TESTDEV;
}
