/*
 * tools/gma900_rootdev.c - create a root-enumerated test device.
 *
 * The real driver binds to PCI\VEN_8086&DEV_2592, which does not exist in a
 * VM.  To exercise the WDDM handshake (DxgkInitialize, AddDevice,
 * StartDevice, child enumeration, VidPN, QueryAdapterInfo) without the
 * hardware, this tool creates a root-enumerated device with that hardware ID
 * and the display class GUID.  The driver then sees no translated PCI
 * resources and switches to its simulated 1280x800 register file.
 *
 * Run as Administrator, then let gma900-bind.exe bind the package to it
 * (or run "Update driver" on the new "GMA900 test device").
 * Remove it again with:  gma900-rootdev.exe remove
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <initguid.h>
#include <devguid.h>
#include <setupapi.h>
#include <stdio.h>
#include <string.h>

#define GMA900_TEST_INSTANCE L"GMA900_TEST"
#define GMA900_TEST_HWID L"PCI\\VEN_8086&DEV_2592"

static void print_error(const char *what)
{
    DWORD error = GetLastError();
    char *message = NULL;

    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS,
                   NULL, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                   (LPSTR)&message, 0, NULL);
    printf("%s failed (error %lu): %s\n", what, (unsigned long)error,
           message != NULL ? message : "(no description)");
    if (message != NULL) {
        LocalFree(message);
    }
}

static int create_device(void)
{
    HDEVINFO dev_info;
    SP_DEVINFO_DATA dev_data;
    const wchar_t hardware_ids[] = GMA900_TEST_HWID L"\0";
    wchar_t instance_id[64];
    DWORD instance_id_size = sizeof(instance_id) / sizeof(instance_id[0]);

    dev_info = SetupDiCreateDeviceInfoList(&GUID_DEVCLASS_DISPLAY, NULL);
    if (dev_info == INVALID_HANDLE_VALUE) {
        print_error("SetupDiCreateDeviceInfoList");
        return 1;
    }
    ZeroMemory(&dev_data, sizeof(dev_data));
    dev_data.cbSize = sizeof(dev_data);
    if (!SetupDiCreateDeviceInfoW(dev_info, GMA900_TEST_INSTANCE,
                                  &GUID_DEVCLASS_DISPLAY,
                                  L"GMA900 test device (simulated)", NULL,
                                  DICD_GENERATE_ID, &dev_data)) {
        print_error("SetupDiCreateDeviceInfo");
        SetupDiDestroyDeviceInfoList(dev_info);
        return 1;
    }
    if (!SetupDiSetDeviceRegistryPropertyW(
            dev_info, &dev_data, SPDRP_HARDWAREID,
            (const BYTE *)hardware_ids, sizeof(hardware_ids))) {
        print_error("SetupDiSetDeviceRegistryProperty(HARDWAREID)");
        SetupDiDestroyDeviceInfoList(dev_info);
        return 1;
    }
    if (!SetupDiCallClassInstaller(DIF_REGISTERDEVICE, dev_info, &dev_data)) {
        print_error("DIF_REGISTERDEVICE");
        SetupDiDestroyDeviceInfoList(dev_info);
        return 1;
    }
    if (SetupDiGetDeviceInstanceIdW(dev_info, &dev_data, instance_id,
                                    instance_id_size, NULL)) {
        printf("created: %ls\n", instance_id);
    }
    SetupDiDestroyDeviceInfoList(dev_info);
    printf("hardware ID: %ls\n", GMA900_TEST_HWID);
    return 0;
}

static int remove_devices(void)
{
    HDEVINFO dev_info;
    SP_DEVINFO_DATA dev_data;
    DWORD index = 0;
    int removed = 0;

    dev_info = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, NULL, NULL,
                                    DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (dev_info == INVALID_HANDLE_VALUE) {
        print_error("SetupDiGetClassDevs");
        return 1;
    }
    for (index = 0; SetupDiEnumDeviceInfo(dev_info, index, &dev_data); index++) {
        wchar_t instance_id[256];
        if (!SetupDiGetDeviceInstanceIdW(dev_info, &dev_data, instance_id,
                                         sizeof(instance_id) /
                                             sizeof(instance_id[0]),
                                         NULL)) {
            continue;
        }
        if (wcsstr(instance_id, L"GMA900_TEST") == NULL) {
            continue;
        }
        if (SetupDiCallClassInstaller(DIF_REMOVE, dev_info, &dev_data)) {
            printf("removed: %ls\n", instance_id);
            removed++;
        } else {
            print_error("DIF_REMOVE");
        }
    }
    SetupDiDestroyDeviceInfoList(dev_info);
    if (removed == 0) {
        printf("no GMA900_TEST device found\n");
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && _stricmp(argv[1], "remove") == 0) {
        return remove_devices();
    }
    return create_device();
}
