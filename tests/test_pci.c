/*
 * tests/test_pci.c - unit tests for the GMA 900 PCI identity table.
 */
#include "framework.h"

#include "../core/pci.h"

#include <string.h>

TEST_CASE(test_pci_supported_family)
{
    size_t count = 0;
    const gma900_pci_device *devices = gma900_pci_supported(&count);

    CHECK(devices != NULL);
    CHECK_EQ_U32((uint32_t)count, 4u);

    /* Function 0 of every GMA 900 variant is supported. */
    CHECK(gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL,
                                  GMA900_PCI_DEVICE_915GM));
    CHECK(gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL,
                                  GMA900_PCI_DEVICE_915G));
    CHECK(gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL,
                                  GMA900_PCI_DEVICE_E7221));
    CHECK(gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL,
                                  GMA900_PCI_DEVICE_915G_2));

    /* Only Intel, and only this display core. */
    CHECK(!gma900_pci_is_supported(0x1234u, GMA900_PCI_DEVICE_915GM));
    CHECK(!gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL, 0x27A2u)); /* 945GM */
    CHECK(!gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL,
                                   GMA900_PCI_DEVICE_915GM_FUNCTION1));
    CHECK(!gma900_pci_is_supported(GMA900_PCI_VENDOR_INTEL, 0x0000u));
}

TEST_CASE(test_pci_names)
{
    CHECK(strstr(gma900_pci_name(GMA900_PCI_DEVICE_915GM), "915GM") != NULL);
    CHECK(strstr(gma900_pci_name(GMA900_PCI_DEVICE_915G), "915G") != NULL);
    CHECK(strstr(gma900_pci_name(GMA900_PCI_DEVICE_E7221), "E7221") != NULL);
    CHECK(strstr(gma900_pci_name(GMA900_PCI_DEVICE_915GM_FUNCTION1),
                 "function 1") != NULL);
    CHECK(strstr(gma900_pci_name(0x1234u), "unknown") != NULL);
}

TEST_CASE(test_pci_parse_hardware_id)
{
    gma900_pci_id_info ids;

    CHECK(gma900_pci_parse_hardware_id(
        "PCI\\VEN_8086&DEV_2592&SUBSYS_008F1025&REV_03", &ids));
    CHECK_EQ_U32(ids.vendor, 0x8086u);
    CHECK_EQ_U32(ids.device, 0x2592u);
    CHECK_EQ_U32(ids.subsystem_device, 0x008Fu);
    CHECK_EQ_U32(ids.subsystem_vendor, 0x1025u);
    CHECK_EQ_U32(ids.revision, 0x03u);

    /* case insensitive, no SUBSYS/REV */
    CHECK(gma900_pci_parse_hardware_id("pci\\ven_8086&dev_2582", &ids));
    CHECK_EQ_U32(ids.vendor, 0x8086u);
    CHECK_EQ_U32(ids.device, 0x2582u);
    CHECK_EQ_U32(ids.subsystem_device, 0u);
    CHECK_EQ_U32(ids.revision, 0u);

    /* malformed / missing tokens */
    CHECK(!gma900_pci_parse_hardware_id("PCI\\VEN_8086", &ids));
    CHECK(!gma900_pci_parse_hardware_id("not a hardware id", &ids));
    CHECK(!gma900_pci_parse_hardware_id("PCI\\VEN_ZZZZ&DEV_2592", &ids));
    CHECK(!gma900_pci_parse_hardware_id(NULL, &ids));
    CHECK(!gma900_pci_parse_hardware_id("PCI\\VEN_8086&DEV_2592", NULL));
}

TEST_CASE(test_pci_secondary_function)
{
    CHECK(gma900_pci_is_secondary_function(GMA900_PCI_DEVICE_915GM_FUNCTION1));
    CHECK(!gma900_pci_is_secondary_function(GMA900_PCI_DEVICE_915GM));
    CHECK(!gma900_pci_is_secondary_function(GMA900_PCI_DEVICE_915G));
}

TEST_CASE(test_pci_test_device)
{
    CHECK(gma900_pci_is_test_device(GMA900_PCI_VENDOR_QEMU,
                                    GMA900_PCI_DEVICE_QEMU_PCI_TESTDEV));
    CHECK(!gma900_pci_is_test_device(GMA900_PCI_VENDOR_INTEL,
                                     GMA900_PCI_DEVICE_915GM));
    CHECK(!gma900_pci_is_test_device(GMA900_PCI_VENDOR_QEMU, 0x0004u));
    CHECK(!gma900_pci_is_supported(GMA900_PCI_VENDOR_QEMU,
                                   GMA900_PCI_DEVICE_QEMU_PCI_TESTDEV));
}

TEST_CASE(test_pci_table_matches_constants)
{
    size_t count = 0;
    const gma900_pci_device *devices = gma900_pci_supported(&count);
    const uint16_t expected[] = {
        GMA900_PCI_DEVICE_915G,
        GMA900_PCI_DEVICE_E7221,
        GMA900_PCI_DEVICE_915GM,
    };
    unsigned found = 0;

    for (size_t i = 0; i < count; i++) {
        for (size_t j = 0; j < sizeof(expected) / sizeof(expected[0]); j++) {
            if (devices[i].device == expected[j]) {
                found++;
            }
        }
    }
    CHECK_EQ_U32(found, 3u);
}
