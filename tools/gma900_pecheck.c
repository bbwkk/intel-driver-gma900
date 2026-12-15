/*
 * tools/gma900_pecheck.c - check that every function gma900.sys imports really
 * exists in the corresponding Windows 7 binary.
 *
 * Kernel drivers import functions from ntoskrnl.exe, hal.dll and dxgkrnl.sys.
 * If one name is missing, the loader refuses the image with error 127
 * (ERROR_PROC_NOT_FOUND) and Device Manager shows code 39 - without saying
 * which name failed.  This tool parses the PE export tables of the system
 * binaries directly (no loading, no special privileges) and reports the
 * missing names.
 *
 * Usage:
 *   gma900-pecheck.exe                 check the default system paths
 *   gma900-pecheck.exe <file> [...]    dump the exports of the given files
 *
 * Build: i686-w64-mingw32-gcc -std=c11 -Wall -Wextra -Werror -O2 \
 *          tools/gma900_pecheck.c -o dist/gma900-pecheck.exe
 */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <stdio.h>
#include <string.h>

/* DxgkInitialize is NOT imported: it is linked from WDK Displib.lib into the
 * driver image (scripts/fetch_wdk_libs.sh), so ntoskrnl.exe does not need to
 * export it. */
static const char *k_ntoskrnl_imports[] = {
    "DbgPrint", "ExAllocatePoolWithTag", "ExFreePoolWithTag",
    "IoGetDeviceProperty", "MmMapIoSpace", "MmUnmapIoSpace",
    "RtlInitUnicodeString", "ZwClose", "ZwOpenKey", "ZwSetValueKey", NULL};

static const char *k_hal_imports[] = {"KeStallExecutionProcessor", NULL};

/* dxgkrnl.sys is loaded by DxgkInitialize itself; the driver imports nothing
 * from it (all dxgkrnl entry points arrive through DXGKRNL_INTERFACE). */

struct module_check {
    const char *path;
    const char **names;
};

static unsigned char *read_file(const char *path, DWORD *size)
{
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD file_size;
    unsigned char *buffer;

    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    file_size = GetFileSize(file, NULL);
    if (file_size == INVALID_FILE_SIZE || file_size == 0) {
        CloseHandle(file);
        return NULL;
    }
    buffer = (unsigned char *)HeapAlloc(GetProcessHeap(), 0, file_size);
    if (buffer == NULL) {
        CloseHandle(file);
        return NULL;
    }
    {
        DWORD read = 0;
        if (!ReadFile(file, buffer, file_size, &read, NULL) || read != file_size) {
            HeapFree(GetProcessHeap(), 0, buffer);
            CloseHandle(file);
            return NULL;
        }
    }
    CloseHandle(file);
    *size = file_size;
    return buffer;
}

/* Convert an RVA into a file offset using the section table. */
static DWORD rva_to_offset(const unsigned char *buffer, DWORD size, DWORD rva)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)buffer;
    const IMAGE_NT_HEADERS32 *nt;
    const IMAGE_SECTION_HEADER *section;
    unsigned i;

    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew <= 0 ||
        (DWORD)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > size) {
        return 0;
    }
    nt = (const IMAGE_NT_HEADERS32 *)(buffer + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return 0;
    }
    section = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        DWORD start = section->VirtualAddress;
        DWORD end = start + section->SizeOfRawData > section->VirtualAddress
                        ? start + section->SizeOfRawData
                        : start;
        if (rva >= start && rva < end) {
            DWORD offset = section->PointerToRawData + (rva - start);
            return offset < size ? offset : 0;
        }
    }
    return 0;
}

/* Returns 1 if the export exists, 0 if not, -1 if the file cannot be parsed. */
static int export_exists(const unsigned char *buffer, DWORD size,
                         const char *name)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)buffer;
    const IMAGE_NT_HEADERS32 *nt;
    const IMAGE_DATA_DIRECTORY *directory;
    DWORD export_rva;
    DWORD export_offset;
    const IMAGE_EXPORT_DIRECTORY *exports;
    DWORD names_offset;
    const DWORD *names;
    unsigned i;

    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        (DWORD)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > size) {
        return -1;
    }
    nt = (const IMAGE_NT_HEADERS32 *)(buffer + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return -1;
    }
    directory = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    export_rva = directory->VirtualAddress;
    if (export_rva == 0 || directory->Size == 0) {
        return 0; /* no export directory at all */
    }
    export_offset = rva_to_offset(buffer, size, export_rva);
    if (export_offset == 0) {
        return -1;
    }
    exports = (const IMAGE_EXPORT_DIRECTORY *)(buffer + export_offset);
    names_offset = rva_to_offset(buffer, size, exports->AddressOfNames);
    if (names_offset == 0 || exports->NumberOfNames > 100000) {
        return -1;
    }
    names = (const DWORD *)(buffer + names_offset);
    for (i = 0; i < exports->NumberOfNames; i++) {
        DWORD name_offset = rva_to_offset(buffer, size, names[i]);
        if (name_offset != 0 && strcmp((const char *)buffer + name_offset, name) == 0) {
            return 1;
        }
    }
    return 0;
}


/* ------------------------------------------------------------------------
 * Dynamic mode: read the import directory of gma900.sys itself and check
 * every name against the module that exports it.
 * ------------------------------------------------------------------------ */
static void string_from(const unsigned char *buffer, DWORD size, DWORD rva,
                        char *out, DWORD capacity)
{
    DWORD offset = rva_to_offset(buffer, size, rva);
    DWORD i = 0;

    out[0] = '\0';
    if (offset == 0 || capacity == 0) {
        return;
    }
    while (i + 1 < capacity && offset + i < size &&
           buffer[offset + i] != 0) {
        out[i] = (char)buffer[offset + i];
        i++;
    }
    out[i] = '\0';
}

/* Structural checks a driver image must pass before the loader accepts it:
 * sections aligned, ordered and contiguous (a gap left by deleting a section
 * in the middle yields STATUS_INVALID_IMAGE_FORMAT / error 193), and every
 * export function/name RVA inside the image. */
static int validate_image(const unsigned char *buffer, DWORD size)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)buffer;
    const IMAGE_NT_HEADERS32 *nt;
    const IMAGE_SECTION_HEADER *section;
    DWORD prev_end;
    DWORD alignment;
    DWORD size_of_headers;
    unsigned i;
    int problems = 0;

    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        (DWORD)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > size) {
        printf("image     : cannot parse\n");
        return 1;
    }
    nt = (const IMAGE_NT_HEADERS32 *)(buffer + dos->e_lfanew);
    alignment = nt->OptionalHeader.SectionAlignment;
    size_of_headers = nt->OptionalHeader.SizeOfHeaders;
    prev_end = size_of_headers;
    section = IMAGE_FIRST_SECTION(nt);

    printf("\n[image structure]\n");
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        DWORD va = section->VirtualAddress;
        DWORD vs = section->Misc.VirtualSize;
        DWORD expected = (prev_end + alignment - 1) / alignment * alignment;
        if (va != expected || va % alignment != 0) {
            printf("  PROBLEM  section %.8s at %#lx, expected %#lx (gap or wrong order)\n",
                   (const char *)section->Name, (unsigned long)va,
                   (unsigned long)expected);
            problems++;
        }
        prev_end = va + vs;
    }
    if (problems == 0) {
        printf("  sections aligned, ordered and contiguous: ok\n");
    }

    /* every exported function/name RVA must be inside the image */
    if (nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress) {
        DWORD rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
        DWORD offset = rva_to_offset(buffer, size, rva);
        if (offset == 0) {
            printf("  PROBLEM  export directory is not mapped\n");
            problems++;
        } else {
            const IMAGE_EXPORT_DIRECTORY *exports =
                (const IMAGE_EXPORT_DIRECTORY *)(buffer + offset);
            DWORD names_offset = rva_to_offset(buffer, size, exports->AddressOfNames);
            DWORD functions_offset = rva_to_offset(buffer, size, exports->AddressOfFunctions);
            unsigned j;
            if (names_offset == 0 || functions_offset == 0) {
                printf("  PROBLEM  export tables are not mapped\n");
                problems++;
            } else {
                const DWORD *names = (const DWORD *)(buffer + names_offset);
                const DWORD *functions = (const DWORD *)(buffer + functions_offset);
                for (j = 0; j < exports->NumberOfNames; j++) {
                    if (rva_to_offset(buffer, size, names[j]) == 0) {
                        printf("  PROBLEM  export name RVA %#lx outside image\n",
                               (unsigned long)names[j]);
                        problems++;
                        break;
                    }
                }
                for (j = 0; j < exports->NumberOfFunctions; j++) {
                    if (functions[j] != 0 &&
                        rva_to_offset(buffer, size, functions[j]) == 0) {
                        printf("  PROBLEM  export function RVA %#lx outside image\n",
                               (unsigned long)functions[j]);
                        problems++;
                        break;
                    }
                }
            }
            if (problems == 0) {
                printf("  export table (%lu name(s)): ok\n",
                       (unsigned long)exports->NumberOfNames);
            }
        }
    }

    if (problems) {
        printf("  result: %d structural problem(s) - the loader rejects this image\n",
               problems);
    }
    return problems;
}

/* Returns 1 when the driver file was found and scanned, 0 otherwise. */
static int check_driver_imports(const char *driver_path, const char *system_root)
{
    DWORD size = 0;
    unsigned char *buffer = read_file(driver_path, &size);
    const IMAGE_DOS_HEADER *dos;
    const IMAGE_NT_HEADERS32 *nt;
    DWORD import_rva;
    DWORD import_offset;
    int index;
    int missing_total = 0;

    if (buffer == NULL) {
        return 0;
    }
    dos = (const IMAGE_DOS_HEADER *)buffer;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        (DWORD)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > size) {
        printf("cannot parse %s as PE32\n", driver_path);
        HeapFree(GetProcessHeap(), 0, buffer);
        return 1;
    }
    nt = (const IMAGE_NT_HEADERS32 *)(buffer + dos->e_lfanew);
    import_rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    printf("\n%s\n", driver_path);
    validate_image(buffer, size);
    printf("\nimports from:\n");
    if (import_rva == 0) {
        printf("  (no import table)\n");
        HeapFree(GetProcessHeap(), 0, buffer);
        return 1;
    }
    import_offset = rva_to_offset(buffer, size, import_rva);
    if (import_offset == 0) {
        printf("  cannot map the import directory\n");
        HeapFree(GetProcessHeap(), 0, buffer);
        return 1;
    }

    for (index = 0; index < 32; index++) {
        const IMAGE_IMPORT_DESCRIPTOR *descriptor =
            (const IMAGE_IMPORT_DESCRIPTOR *)(buffer + import_offset +
                                              index * sizeof(*descriptor));
        char dll[128];
        char target[MAX_PATH];
        DWORD thunk_rva;
        DWORD thunk_offset;
        unsigned char *module = NULL;
        DWORD module_size = 0;
        const IMAGE_DOS_HEADER *mod_dos;
        int thunk_index;
        int missing = 0;
        int checked = 0;

        if (descriptor->Name == 0 && descriptor->FirstThunk == 0 &&
            descriptor->OriginalFirstThunk == 0) {
            break;
        }
        string_from(buffer, size, descriptor->Name, dll, sizeof(dll));
        printf("\n[%s]\n", dll);

        if (_strnicmp(dll, "ntoskrnl.exe", 128) == 0) {
            _snprintf(target, MAX_PATH, "%s\\System32\\ntoskrnl.exe", system_root);
        } else if (_strnicmp(dll, "hal.dll", 128) == 0) {
            _snprintf(target, MAX_PATH, "%s\\System32\\hal.dll", system_root);
        } else if (strlen(dll) > 4 && _stricmp(dll + strlen(dll) - 4, ".sys") == 0) {
            _snprintf(target, MAX_PATH, "%s\\System32\\drivers\\%s", system_root, dll);
        } else {
            _snprintf(target, MAX_PATH, "%s\\System32\\%s", system_root, dll);
        }
        target[MAX_PATH - 1] = '\0';

        module = read_file(target, &module_size);
        if (module == NULL) {
            printf("  ERROR: cannot read %s\n", target);
            continue;
        }
        mod_dos = (const IMAGE_DOS_HEADER *)module;
        if (module_size < sizeof(*mod_dos) ||
            mod_dos->e_magic != IMAGE_DOS_SIGNATURE) {
            printf("  ERROR: %s is not a PE file\n", target);
            HeapFree(GetProcessHeap(), 0, module);
            continue;
        }

        thunk_rva = descriptor->OriginalFirstThunk != 0
                        ? descriptor->OriginalFirstThunk
                        : descriptor->FirstThunk;
        thunk_offset = rva_to_offset(buffer, size, thunk_rva);
        if (thunk_offset == 0) {
            printf("  ERROR: cannot map the thunk table\n");
            HeapFree(GetProcessHeap(), 0, module);
            continue;
        }
        for (thunk_index = 0; thunk_index < 4096; thunk_index++) {
            DWORD value = ((const DWORD *)(buffer + thunk_offset))[thunk_index];
            char symbol[256];
            int result;

            if (value == 0) {
                break;
            }
            if (value & 0x80000000u) {
                printf("  ordinal  %lu\n", (unsigned long)(value & 0xFFFFu));
                checked++;
                continue;
            }
            string_from(buffer, size, value + 2, symbol, sizeof(symbol));
            if (symbol[0] == '\0') {
                continue;
            }
            result = export_exists(module, module_size, symbol);
            checked++;
            if (result == 1) {
                printf("  ok       %s\n", symbol);
            } else if (result == 0) {
                printf("  MISSING  %s\n", symbol);
                missing++;
            } else {
                printf("  parse error for %s\n", symbol);
            }
        }
        if (missing == 0 && checked > 0) {
            printf("  result: all %d name(s) present\n", checked);
        }
        missing_total += missing;
        HeapFree(GetProcessHeap(), 0, module);
    }

    printf("\n");
    if (missing_total == 0) {
        printf("result: every imported name is present in the target module\n");
    } else {
        printf("result: %d name(s) missing - the driver image fails with error 127\n"
               "(Device Manager code 39)\n", missing_total);
    }
    HeapFree(GetProcessHeap(), 0, buffer);
    return 1;
}

static void dump_exports_filtered(const char *path, const char *filter)
{
    DWORD size = 0;
    unsigned char *buffer = read_file(path, &size);
    const IMAGE_DOS_HEADER *dos;
    const IMAGE_NT_HEADERS32 *nt;
    const IMAGE_EXPORT_DIRECTORY *exports;
    DWORD offset;
    DWORD name_offset;
    unsigned i;

    if (buffer == NULL) {
        printf("%s: cannot read\n", path);
        return;
    }
    dos = (const IMAGE_DOS_HEADER *)buffer;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        (DWORD)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > size) {
        printf("%s: not a PE32 file\n", path);
        HeapFree(GetProcessHeap(), 0, buffer);
        return;
    }
    nt = (const IMAGE_NT_HEADERS32 *)(buffer + dos->e_lfanew);
    offset = rva_to_offset(buffer, size, nt->OptionalHeader.DataDirectory[0].VirtualAddress);
    if (offset == 0) {
        printf("%s: no export directory\n", path);
        HeapFree(GetProcessHeap(), 0, buffer);
        return;
    }
    exports = (const IMAGE_EXPORT_DIRECTORY *)(buffer + offset);
    printf("%s: %lu exports\n", path, (unsigned long)exports->NumberOfNames);
    {
        DWORD names_offset = rva_to_offset(buffer, size, exports->AddressOfNames);
        for (i = 0; i < exports->NumberOfNames; i++) {
            const char *name;
            if (names_offset == 0) {
                break;
            }
            name_offset = rva_to_offset(buffer, size,
                ((const DWORD *)(buffer + names_offset))[i]);
            if (name_offset == 0) {
                continue;
            }
            name = (const char *)buffer + name_offset;
            if (filter != NULL) {
                const char *needle = filter;
                const char *hay = name;
                size_t needle_len = strlen(needle);
                while (*hay != '\0') {
                    size_t k = 0;
                    while (k < needle_len && hay[k] != '\0' &&
                           (hay[k] | 0x20) == (needle[k] | 0x20)) {
                        k++;
                    }
                    if (k == needle_len) {
                        printf("  %s\n", name);
                        break;
                    }
                    hay++;
                }
            } else if (i < 40) {
                printf("  %s\n", name);
            }
        }
    }
    HeapFree(GetProcessHeap(), 0, buffer);
}

static void check_module(const struct module_check *check)
{
    DWORD size = 0;
    unsigned char *buffer = read_file(check->path, &size);
    unsigned i;
    int missing = 0;

    printf("\n[%s]\n", check->path);
    if (buffer == NULL) {
        printf("  ERROR: cannot read the file\n");
        return;
    }
    for (i = 0; check->names[i] != NULL; i++) {
        int result = export_exists(buffer, size, check->names[i]);
        if (result == 1) {
            printf("  ok       %s\n", check->names[i]);
        } else if (result == 0) {
            printf("  MISSING  %s\n", check->names[i]);
            missing++;
        } else {
            printf("  parse error for %s\n", check->names[i]);
        }
    }
    if (missing == 0) {
        printf("  result: all names present\n");
    }
    HeapFree(GetProcessHeap(), 0, buffer);
}

int main(int argc, char **argv)
{
    char system_root[MAX_PATH];
    char ntoskrnl[MAX_PATH];
    char hal[MAX_PATH];
    DWORD length;
    int i;

    printf("gma900 PE import checker\n");
    printf("========================\n");

    length = GetEnvironmentVariableA("SystemRoot", system_root, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        strcpy(system_root, "C:\\Windows");
    }

    if (argc > 2) {
        dump_exports_filtered(argv[1], argv[2]);
        return 0;
    }
    if (argc > 1) {
        for (i = 1; i < argc; i++) {
            dump_exports_filtered(argv[i], NULL);
        }
        return 0;
    }

    /* Preferred: scan the driver next to this tool, so the check always
     * matches the import table of the binary that is actually installed. */
    {
        char self[MAX_PATH];
        char driver[MAX_PATH];
        DWORD length = GetModuleFileNameA(NULL, self, MAX_PATH);
        DWORD i;

        if (length > 0 && length < MAX_PATH) {
            for (i = length; i > 0; i--) {
                if (self[i - 1] == '\\') {
                    break;
                }
            }
            if (i + (DWORD)strlen("gma900.sys") + 1 < MAX_PATH) {
                memcpy(driver, self, i);
                strcpy(driver + i, "gma900.sys");
                if (GetFileAttributesA(driver) != INVALID_FILE_ATTRIBUTES) {
                    return check_driver_imports(driver, system_root) ? 0 : 0;
                }
            }
        }
    }

    _snprintf(ntoskrnl, MAX_PATH, "%s\\System32\\ntoskrnl.exe", system_root);
    _snprintf(hal, MAX_PATH, "%s\\System32\\hal.dll", system_root);

    {
        struct module_check checks[2] = {
            {ntoskrnl, k_ntoskrnl_imports},
            {hal, k_hal_imports},
        };
        for (i = 0; i < 2; i++) {
            check_module(&checks[i]);
        }
    }

    printf("\nIf a name is MISSING, the driver image fails to load with error 127\n"
           "(Device Manager code 39).  Send this output back.\n");
    return 0;
}
