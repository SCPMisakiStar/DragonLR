#include "common.h"
#include "sys/bpe.h"
#include "sys/heap.h"

/* Expands byte-pair-encoded data (Philip Gage's "expand"); allocates the output when dst is NULL. Returns the output. */
void *Bpe_Decode(void *src, void *dst, s32 *rawSize) {
    u8 left[256];
    u8 right[256];
    u8 stack[256];
    s32 size;
    s32 packSize;
    u8 *in;
    u8 *out;
    s16 c;
    s16 count;
    s16 i;
    s16 blockSize;
    s32 hi;
    void *buf;

    size = *(s32 *)src;
    src = (s32 *)src + 1;
    packSize = *(s32 *)src;
    src = (s32 *)src + 1;
    if (rawSize != NULL) {
        *rawSize = size;
    }
    if (dst != NULL) {
        buf = dst;
    } else {
        buf = Heap_Alloc(size, 0x20, 0, HEAP_ANY);
    }
    out = buf;
    in = src;
    while (in - (u8 *)src != packSize) {
        count = *in++;
        for (i = 0; i < 256; i++) {
            left[i] = i;
        }
        c = 0;
        for (;;) {
            if (count > 127) {
                c += count - 127;
                count = 0;
            }
            if (c == 256) {
                break;
            }
            for (i = 0; i <= count; i++, c++) {
                left[c] = *in++;
                if (c != left[c]) {
                    right[c] = *in++;
                }
            }
            if (c == 256) {
                break;
            }
            count = *in++;
        }
        hi = *in++;
        blockSize = *in++ + (hi << 8);
        i = 0;
        for (;;) {
            if (i != 0) {
                c = stack[--i];
            } else {
                if (blockSize-- == 0) {
                    break;
                }
                c = *in++;
            }
            if (c == left[c]) {
                *out++ = c;
            } else {
                stack[i++] = right[c];
                stack[i++] = left[c];
            }
        }
    }
    return buf;
}


/* Bounded decoder for character motions. Unlike Bpe_Decode, this validates both the packed
   entry range and the caller's output capacity before every read, table access and write. */
void *Bpe_DecodeChecked(void *src, u32 srcSize, void *dst, u32 dstSize, s32 *rawSize) {
    u8 left[256];
    u8 right[256];
    u8 stack[256];
    const u8 *in;
    const u8 *end;
    u8 *out;
    u8 *outEnd;
    u32 size;
    u32 packSize;
    u32 c;
    u32 count;
    u32 i;
    u32 stackSize;
    u32 blockSize;
    u32 hi;

    if (src == NULL || dst == NULL || srcSize < 8 || dstSize == 0) {
        return NULL;
    }
    size = *(u32 *)src;
    packSize = *((u32 *)src + 1);
    if (size == 0 || size > dstSize || packSize == 0 || packSize > srcSize - 8) {
        return NULL;
    }
    if (rawSize != NULL) {
        *rawSize = (s32)size;
    }
    in = (const u8 *)src + 8;
    end = in + packSize;
    out = dst;
    outEnd = out + size;

    while (in < end) {
        if (in >= end) {
            return NULL;
        }
        count = *in++;
        for (i = 0; i < 256; i++) {
            left[i] = (u8)i;
        }
        c = 0;
        for (;;) {
            if (count > 127) {
                c += count - 127;
                count = 0;
            }
            if (c > 256) {
                return NULL;
            }
            if (c == 256) {
                break;
            }
            for (i = 0; i <= count; i++, c++) {
                if (c >= 256 || in >= end) {
                    return NULL;
                }
                left[c] = *in++;
                if (c != left[c]) {
                    if (in >= end) {
                        return NULL;
                    }
                    right[c] = *in++;
                }
            }
            if (c == 256) {
                break;
            }
            if (in >= end) {
                return NULL;
            }
            count = *in++;
        }
        if ((u32)(end - in) < 2) {
            return NULL;
        }
        hi = *in++;
        blockSize = *in++ + (hi << 8);
        stackSize = 0;
        for (;;) {
            u8 value;

            if (stackSize != 0) {
                value = stack[--stackSize];
            } else {
                if (blockSize == 0) {
                    break;
                }
                blockSize--;
                if (in >= end) {
                    return NULL;
                }
                value = *in++;
            }
            if (value == left[value]) {
                if (out >= outEnd) {
                    return NULL;
                }
                *out++ = value;
            } else {
                if (stackSize > 254) {
                    return NULL;
                }
                stack[stackSize++] = right[value];
                stack[stackSize++] = left[value];
            }
        }
    }
    if (in != end || out != outEnd) {
        return NULL;
    }
    return dst;
}
