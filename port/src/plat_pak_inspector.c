/*
 * Conservative read-only BT3 PS2 PAK container inspector.
 * The known community tools use a little-endian 32-bit entry count followed by
 * count+1 little-endian offsets; the final offset is the total PAK size.
 * Payloads remain opaque unless a documented LIPS/LIPW signature is present.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "plat_pak_inspector.h"

#define PORT_PAK_HEADER_SIZE 4u
#define PORT_PAK_OFFSET_SIZE 4u

static uint32_t read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static PortPakEntryKind entry_kind(const unsigned char *p, size_t size) {
    if (size < 4) return PORT_PAK_ENTRY_OPAQUE;
    if (memcmp(p, "LIPS", 4) == 0) return PORT_PAK_ENTRY_LPS_PS2;
    if (memcmp(p, "LIPW", 4) == 0) return PORT_PAK_ENTRY_LPS_WII;
    return PORT_PAK_ENTRY_OPAQUE;
}

static int validate_offsets(const unsigned char *bytes, size_t size,
                            PortPakInfo *info) {
    uint32_t previous = 0;
    uint32_t i;
    uint64_t table_end = (uint64_t)PORT_PAK_HEADER_SIZE +
        ((uint64_t)info->entry_count + 1u) * PORT_PAK_OFFSET_SIZE;

    if (table_end > size || table_end > 0xffffffffu) return 0;
    info->table_end = (uint32_t)table_end;
    info->first_data_offset = read_le32(bytes + PORT_PAK_HEADER_SIZE);
    if (info->first_data_offset < info->table_end ||
        info->first_data_offset > size) return 0;

    for (i = 0; i <= info->entry_count; i++) {
        uint32_t offset = read_le32(bytes + PORT_PAK_HEADER_SIZE +
                                    (size_t)i * PORT_PAK_OFFSET_SIZE);
        if (offset < info->table_end || offset > size) return 0;
        if (i != 0 && offset < previous) return 0;
        previous = offset;
    }
    return previous == size;
}

int PortPak_InspectMemory(const void *data, size_t size, PortPakInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    PortPakInfo info;
    uint32_t i;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&info, 0, sizeof(info));
    if (bytes == NULL || size < PORT_PAK_HEADER_SIZE || size > 0xffffffffu) return 0;

    info.entry_count = read_le32(bytes);
    info.file_size = (uint32_t)size;
    info.little_endian = 1;
    if (info.entry_count == 0 || info.entry_count > PORT_PAK_MAX_ENTRIES ||
        !validate_offsets(bytes, size, &info)) return 0;

    for (i = 0; i < info.entry_count; i++) {
        uint32_t begin = read_le32(bytes + 4u + (size_t)i * 4u);
        uint32_t end = read_le32(bytes + 4u + ((size_t)i + 1u) * 4u);
        size_t entry_size = (size_t)(end - begin);
        PortPakEntryKind kind = entry_kind(bytes + begin, entry_size);
        if (entry_size == 0) info.empty_entry_count++;
        if (kind == PORT_PAK_ENTRY_LPS_PS2) info.lps_ps2_entry_count++;
        else if (kind == PORT_PAK_ENTRY_LPS_WII) info.lps_wii_entry_count++;
        else info.opaque_entry_count++;
    }
    info.valid = 1;
    *out = info;
    return 1;
}

int PortPak_GetEntry(const void *data, size_t size, const PortPakInfo *info,
                     uint32_t index, PortPakEntryInfo *out) {
    const unsigned char *bytes = (const unsigned char *)data;
    uint32_t begin, end;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (bytes == NULL || info == NULL || !info->valid ||
        index >= info->entry_count || size != info->file_size) return 0;
    begin = read_le32(bytes + 4u + (size_t)index * 4u);
    end = read_le32(bytes + 4u + ((size_t)index + 1u) * 4u);
    if (begin > end || end > size) return 0;
    out->index = index;
    out->offset = begin;
    out->size = end - begin;
    out->kind = entry_kind(bytes + begin, out->size);
    return 1;
}

int PortPak_InspectFile(const char *path, PortPakInfo *out) {
    FILE *fp;
    struct stat st;
    unsigned char count_bytes[4], signature[4];
    unsigned char *table = NULL;
    uint32_t count, i;
    uint64_t table_bytes;
    PortPakInfo info;
    int ok = 0;

    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    if (path == NULL || path[0] == '\0') return 0;
    fp = fopen(path, "rb");
    if (fp == NULL) return 0;
    if (fstat(fileno(fp), &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size < 4 || (uint64_t)st.st_size > 0xffffffffu) {
        fclose(fp);
        return 0;
    }
    if (fread(count_bytes, 1, 4, fp) != 4) {
        fclose(fp);
        return 0;
    }
    count = read_le32(count_bytes);
    if (count == 0 || count > PORT_PAK_MAX_ENTRIES) {
        fclose(fp);
        return 0;
    }
    table_bytes = ((uint64_t)count + 1u) * 4u;
    if (table_bytes > (uint64_t)st.st_size - 4u) {
        fclose(fp);
        return 0;
    }
    table = (unsigned char *)malloc((size_t)table_bytes);
    if (table == NULL) {
        fclose(fp);
        return 0;
    }
    if (fread(table, 1, (size_t)table_bytes, fp) != (size_t)table_bytes) goto done;

    memset(&info, 0, sizeof(info));
    info.entry_count = count;
    info.file_size = (uint32_t)st.st_size;
    info.table_end = (uint32_t)(4u + table_bytes);
    info.first_data_offset = read_le32(table);
    info.little_endian = 1;
    if (info.first_data_offset < info.table_end ||
        info.first_data_offset > info.file_size) goto done;

    {
        uint32_t previous = 0;
        for (i = 0; i <= count; i++) {
            uint32_t offset = read_le32(table + (size_t)i * 4u);
            if (offset < info.table_end || offset > info.file_size ||
                (i != 0 && offset < previous)) goto done;
            previous = offset;
        }
        if (previous != info.file_size) goto done;
    }

    for (i = 0; i < count; i++) {
        uint32_t begin = read_le32(table + (size_t)i * 4u);
        uint32_t end = read_le32(table + ((size_t)i + 1u) * 4u);
        size_t entry_size = (size_t)(end - begin);
        PortPakEntryKind kind = PORT_PAK_ENTRY_OPAQUE;
        if (entry_size == 0) info.empty_entry_count++;
        if (entry_size >= 4 && fseek(fp, (long)begin, SEEK_SET) == 0 &&
            fread(signature, 1, 4, fp) == 4) {
            kind = entry_kind(signature, sizeof(signature));
        }
        if (kind == PORT_PAK_ENTRY_LPS_PS2) info.lps_ps2_entry_count++;
        else if (kind == PORT_PAK_ENTRY_LPS_WII) info.lps_wii_entry_count++;
        else info.opaque_entry_count++;
    }
    info.valid = 1;
    *out = info;
    ok = 1;

done:
    free(table);
    fclose(fp);
    return ok;
}
