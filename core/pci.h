/*
 * core/pci.h - PCI identity of the Intel GMA 900 family (Gen 3.0, i915 core).
 *
 * The GMA 900 was sold under several chipset names; all of them expose the same
 * display controller and are driven by the same code:
 *
 *   0x2582  desktop 915G / 915GV / 910GL
 *   0x258A  server E7221 (GMA 900)
 *   0x2592  mobile 915GM / 915GMS / 910GML
 *
 * 0x2792 is the *second* PCI function of the mobile parts.  It is a legacy
 * artifact used by XPDM; under WDDM both the LVDS panel and the VGA output are
 * driven through function 0, so the driver deliberately does not bind it (see
 * inf/gma900.inf and the Stage 1 notes in STATE.md).
 *
 * The list matches INTEL_I915G_IDS / INTEL_I915GM_IDS in the Linux i915 driver
 * (include/drm/i915_pciids.h, v6.1) - the authoritative enumeration of the
 * parts that share this display core.
 */
#ifndef GMA900_CORE_PCI_H
#define GMA900_CORE_PCI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GMA900_PCI_VENDOR_INTEL 0x8086u
#define GMA900_PCI_DEVICE_915G 0x2582u   /* 915G/915GV/910GL, E7221 sibling below */
#define GMA900_PCI_DEVICE_E7221 0x258Au  /* E7221 server chipset */
#define GMA900_PCI_DEVICE_915GM 0x2592u  /* 915GM/915GMS/910GML, function 0 */
#define GMA900_PCI_DEVICE_915GM_FUNCTION1 0x2792u /* legacy function 1 */

/* Decoded PCI identity from a device hardware ID string. */
typedef struct gma900_pci_id_info {
    uint16_t vendor;
    uint16_t device;
    uint16_t subsystem_device;
    uint16_t subsystem_vendor;
    uint16_t revision;
} gma900_pci_id_info;

typedef struct gma900_pci_device {
    uint16_t device;
    const char *name;
} gma900_pci_device;

/* Supported device IDs (function 0 of every GMA 900 variant). */
const gma900_pci_device *gma900_pci_supported(size_t *count);

/* True when vendor/device belong to the supported GMA 900 family. */
bool gma900_pci_is_supported(uint16_t vendor, uint16_t device);

/* Human readable chipset name, or "unknown GMA 900 family device". */
const char *gma900_pci_name(uint16_t device);

/*
 * Parse a PCI hardware ID such as
 *   PCI\VEN_8086&DEV_2592&SUBSYS_008F1025&REV_03
 * (case insensitive).  Returns false when VEN_/DEV_ are missing or malformed.
 * SUBSYS/REV are optional; missing ones are reported as 0.
 */
bool gma900_pci_parse_hardware_id(const char *hardware_id,
                                  gma900_pci_id_info *info);

/* True for 0x2792: the legacy function 1 that the driver must not bind. */
bool gma900_pci_is_secondary_function(uint16_t device);

#endif /* GMA900_CORE_PCI_H */
