/*
 * tools/zipmini.h - tiny ZIP writer (method 0 / stored, no compression).
 *
 * Used by gma900-report.exe so the report can be packed without any external
 * tool: Windows 7 has no zip.exe, PowerShell 2.0 has no Compress-Archive, and
 * shipping a zip.dll is not an option.  Only what a diagnostics bundle needs:
 * a couple of dozen small files in one archive.
 *
 * Kept portable (stdio + stdint + stdlib) so the same code is unit-tested on
 * the build machine against Python's zipfile.
 */
#ifndef GMA900_ZIPMINI_H
#define GMA900_ZIPMINI_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GMA900_ZIP_MAX_ENTRIES 64

typedef struct {
    char name[260];
    uint32_t crc;
    uint32_t size;
    uint32_t offset;
    uint16_t time;
    uint16_t date;
} gma900_zip_entry;

typedef struct {
    FILE *file;
    unsigned entries;
    gma900_zip_entry entry[GMA900_ZIP_MAX_ENTRIES];
} gma900_zip;

static uint32_t gma900_zip_crc32(const unsigned char *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int bit;

    for (i = 0; i < length; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void gma900_zip_put16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
}

static void gma900_zip_put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static int gma900_zip_open(gma900_zip *zip, const char *path)
{
    memset(zip, 0, sizeof(*zip));
    zip->file = fopen(path, "wb");
    return zip->file != NULL;
}

/* time/date are already in DOS format. */
static int gma900_zip_add(gma900_zip *zip, const char *disk_path,
                          const char *zip_name, uint16_t dos_time,
                          uint16_t dos_date)
{
    FILE *source;
    long length;
    unsigned char *data;
    unsigned char header[30];

    size_t name_length;
    long offset;

    if (zip->file == NULL || zip->entries >= GMA900_ZIP_MAX_ENTRIES) {
        return 0;
    }
    name_length = strlen(zip_name);
    if (name_length == 0 || name_length > 255) {
        return 0;
    }
    source = fopen(disk_path, "rb");
    if (source == NULL) {
        return 0;
    }
    if (fseek(source, 0, SEEK_END) != 0) {
        fclose(source);
        return 0;
    }
    length = ftell(source);
    if (length < 0) {
        fclose(source);
        return 0;
    }
    if (fseek(source, 0, SEEK_SET) != 0) {
        fclose(source);
        return 0;
    }
    data = (unsigned char *)malloc(length > 0 ? (size_t)length : 1u);
    if (data == NULL) {
        fclose(source);
        return 0;
    }
    if (length > 0 && fread(data, 1, (size_t)length, source) != (size_t)length) {
        free(data);
        fclose(source);
        return 0;
    }
    fclose(source);

    offset = ftell(zip->file);
    if (offset < 0) {
        free(data);
        return 0;
    }

    memset(header, 0, sizeof(header));
    gma900_zip_put32(header + 0, 0x04034B50u);      /* local file header */
    gma900_zip_put16(header + 4, 20);               /* version needed */
    gma900_zip_put16(header + 6, 0);                /* flags */
    gma900_zip_put16(header + 8, 0);                /* method: stored */
    gma900_zip_put16(header + 10, dos_time);
    gma900_zip_put16(header + 12, dos_date);
    gma900_zip_put32(header + 14, gma900_zip_crc32(data, (size_t)length));
    gma900_zip_put32(header + 18, (uint32_t)length);
    gma900_zip_put32(header + 22, (uint32_t)length);
    gma900_zip_put16(header + 26, (uint16_t)name_length);
    gma900_zip_put16(header + 28, 0);               /* extra length */

    if (fwrite(header, 1, sizeof(header), zip->file) != sizeof(header) ||
        fwrite(zip_name, 1, name_length, zip->file) != name_length ||
        (length > 0 &&
         fwrite(data, 1, (size_t)length, zip->file) != (size_t)length)) {
        free(data);
        return 0;
    }

    {
        gma900_zip_entry *entry = &zip->entry[zip->entries];
        memcpy(entry->name, zip_name, name_length + 1);
        entry->crc = gma900_zip_crc32(data, (size_t)length);
        entry->size = (uint32_t)length;
        entry->offset = (uint32_t)offset;
        entry->time = dos_time;
        entry->date = dos_date;
    }
    zip->entries++;
    free(data);
    return 1;
}

static int gma900_zip_close(gma900_zip *zip)
{
    long directory_offset;
    unsigned i;
    unsigned char eocd[22];
    int ok = 1;

    if (zip->file == NULL) {
        return 0;
    }
    directory_offset = ftell(zip->file);
    if (directory_offset < 0) {
        ok = 0;
    }
    for (i = 0; ok && i < zip->entries; i++) {
        const gma900_zip_entry *entry = &zip->entry[i];
        unsigned char central[46];
        size_t name_length = strlen(entry->name);

        memset(central, 0, sizeof(central));
        gma900_zip_put32(central + 0, 0x02014B50u);  /* central directory */
        gma900_zip_put16(central + 4, 20);           /* made by */
        gma900_zip_put16(central + 6, 20);           /* needed */
        gma900_zip_put16(central + 8, 0);            /* flags */
        gma900_zip_put16(central + 10, 0);           /* method: stored */
        gma900_zip_put16(central + 12, entry->time);
        gma900_zip_put16(central + 14, entry->date);
        gma900_zip_put32(central + 16, entry->crc);
        gma900_zip_put32(central + 20, entry->size);
        gma900_zip_put32(central + 24, entry->size);
        gma900_zip_put16(central + 28, (uint16_t)name_length);
        gma900_zip_put16(central + 30, 0);           /* extra */
        gma900_zip_put16(central + 32, 0);           /* comment */
        gma900_zip_put16(central + 34, 0);           /* disk */
        gma900_zip_put16(central + 36, 0);           /* internal attrs */
        gma900_zip_put32(central + 38, 0);           /* external attrs */
        gma900_zip_put32(central + 42, entry->offset);

        if (fwrite(central, 1, sizeof(central), zip->file) != sizeof(central) ||
            fwrite(entry->name, 1, name_length, zip->file) != name_length) {
            ok = 0;
        }
    }

    {
        long directory_end = ftell(zip->file);
        if (directory_end < 0 || directory_offset < 0) {
            ok = 0;
        } else {
            memset(eocd, 0, sizeof(eocd));
            gma900_zip_put32(eocd + 0, 0x06054B50u); /* end of directory */
            gma900_zip_put16(eocd + 4, 0);           /* this disk */
            gma900_zip_put16(eocd + 6, 0);           /* directory disk */
            gma900_zip_put16(eocd + 8, (uint16_t)zip->entries);
            gma900_zip_put16(eocd + 10, (uint16_t)zip->entries);
            gma900_zip_put32(eocd + 12, (uint32_t)(directory_end - directory_offset));
            gma900_zip_put32(eocd + 16, (uint32_t)directory_offset);
            gma900_zip_put16(eocd + 20, 0);          /* comment length */
            if (fwrite(eocd, 1, sizeof(eocd), zip->file) != sizeof(eocd)) {
                ok = 0;
            }
        }
    }
    if (fclose(zip->file) != 0) {
        ok = 0;
    }
    zip->file = NULL;
    return ok;
}

#endif /* GMA900_ZIPMINI_H */
