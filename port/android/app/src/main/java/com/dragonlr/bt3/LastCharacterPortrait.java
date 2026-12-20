package com.dragonlr.bt3;

import android.graphics.Bitmap;
import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileReader;
import java.io.IOException;
import java.util.Arrays;

/** Loads the exact packed character-select portrait used by the in-game fighter panels. */
final class LastCharacterPortrait {
    private static final int WIDTH = 256;
    private static final int HEIGHT = 512;
    private static final int[][] BLOCK32 = {
            {0, 1, 4, 5, 16, 17, 20, 21}, {2, 3, 6, 7, 18, 19, 22, 23},
            {8, 9, 12, 13, 24, 25, 28, 29}, {10, 11, 14, 15, 26, 27, 30, 31}
    };
    private static final int[][] COL32 = {
            {0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15},
            {16, 17, 20, 21, 24, 25, 28, 29}, {18, 19, 22, 23, 26, 27, 30, 31},
            {32, 33, 36, 37, 40, 41, 44, 45}, {34, 35, 38, 39, 42, 43, 46, 47},
            {48, 49, 52, 53, 56, 57, 60, 61}, {50, 51, 54, 55, 58, 59, 62, 63}
    };
    private static final int[][] COL8_FIRST = {
            {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54},
            {8, 12, 24, 28, 40, 44, 56, 60, 10, 14, 26, 30, 42, 46, 58, 62},
            {33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23},
            {41, 45, 57, 61, 9, 13, 25, 29, 43, 47, 59, 63, 11, 15, 27, 31}
    };

    private LastCharacterPortrait() { }

    static Bitmap load(File installDirectory) {
        File record = new File(installDirectory, "last_player1_character.txt");
        try (BufferedReader reader = new BufferedReader(new FileReader(record))) {
            int character = Integer.parseInt(reader.readLine());
            Integer.parseInt(reader.readLine()); // costume is part of the saved identity
            String path = reader.readLine();
            if (character < 0 || character >= 0xA1 || path == null || path.isEmpty()) return null;
            File portrait = new File(path);
            if (!portrait.isFile()) return null;
            return decode(portrait);
        } catch (Exception ignored) {
            return null;
        }
    }

    private static Bitmap decode(File file) throws IOException {
        byte[] packed = readFile(file);
        byte[] raw = bpeDecode(packed);
        if (raw == null || raw.length < 0x60) return null;
        long dataOffset = u32(raw, 0x20) * 4L + 0x60L;
        long clutOffset = u32(raw, 0x24) * 4L + 0x60L;
        if (dataOffset + 131072L > raw.length || clutOffset + 1024L > raw.length) return null;

        int[] palette = new int[256];
        for (int i = 0; i < 256; i++) {
            int p = (int)clutOffset + csm1(i) * 4;
            int alpha = raw[p + 3] & 255;
            alpha = alpha >= 0x80 ? 255 : alpha * 2;
            palette[i] = (alpha << 24) | ((raw[p] & 255) << 16)
                    | ((raw[p + 1] & 255) << 8) | (raw[p + 2] & 255);
        }

        byte[] gs = new byte[1 << 20];
        for (int y = 0; y < 256; y++) {
            for (int x = 0; x < 128; x++) {
                int destination = (addr32(2, x, y) * 4) & 0xFFFFC;
                int source = (int)dataOffset + (y * 128 + x) * 4;
                System.arraycopy(raw, source, gs, destination, 4);
            }
        }
        int[] pixels = new int[WIDTH * HEIGHT];
        for (int y = 0; y < HEIGHT; y++) {
            for (int x = 0; x < WIDTH; x++) {
                int index = gs[addr8(4, x, y) & 0xFFFFF] & 255;
                pixels[y * WIDTH + x] = palette[index];
            }
        }
        return Bitmap.createBitmap(pixels, WIDTH, HEIGHT, Bitmap.Config.ARGB_8888);
    }

    private static byte[] readFile(File file) throws IOException {
        try (FileInputStream input = new FileInputStream(file);
             ByteArrayOutputStream output = new ByteArrayOutputStream()) {
            byte[] buffer = new byte[8192];
            int count;
            while ((count = input.read(buffer)) != -1) {
                output.write(buffer, 0, count);
                if (output.size() > (8 << 20)) throw new IOException("Portrait file too large");
            }
            return output.toByteArray();
        }
    }

    private static byte[] bpeDecode(byte[] data) {
        if (data.length < 8) return null;
        long totalLong = u32(data, 0), packLong = u32(data, 4);
        if (totalLong == 0 || totalLong > (8 << 20) || packLong + 8 > data.length) return null;
        int total = (int)totalLong, end = 8 + (int)packLong, p = 8, written = 0;
        byte[] output = new byte[total];
        long steps = 0, budget = (long)total * 512L + (1 << 20);
        while (p < end && written < total) {
            int[] left = new int[256], right = new int[256], stack = new int[512];
            for (int i = 0; i < 256; i++) left[i] = i;
            if (p >= end) return null;
            int c = 0, count = data[p++] & 255;
            while (true) {
                if (count > 127) { c += count - 127; count = 0; }
                if (c >= 256) break;
                for (int i = 0; i <= count && c < 256; i++, c++) {
                    if (p >= end) return null;
                    left[c] = data[p++] & 255;
                    if (c != left[c]) {
                        if (p >= end) return null;
                        right[c] = data[p++] & 255;
                    }
                }
                if (c >= 256) break;
                if (p >= end) return null;
                count = data[p++] & 255;
            }
            if (p + 2 > end) return null;
            int size16 = (data[p++] & 255) * 256 + (data[p++] & 255), sp = 0;
            for (;;) {
                if (++steps > budget) return null;
                int ch;
                if (sp > 0) ch = stack[--sp];
                else {
                    if (size16-- == 0) break;
                    if (p >= end) return null;
                    ch = data[p++] & 255;
                }
                if (ch == left[ch]) {
                    if (written < total) output[written++] = (byte)ch;
                } else if (sp < 510) {
                    stack[sp++] = right[ch];
                    stack[sp++] = left[ch];
                } else return null;
            }
        }
        return written == total ? output : null;
    }

    private static long u32(byte[] data, int offset) {
        return (data[offset] & 255L) | ((data[offset + 1] & 255L) << 8)
                | ((data[offset + 2] & 255L) << 16) | ((data[offset + 3] & 255L) << 24);
    }
    private static int csm1(int i) { return (i & 0x18) == 8 ? i + 8 : (i & 0x18) == 16 ? i - 8 : i; }
    private static int addr32(int bw, int x, int y) {
        return (((y & ~0x1F) * bw + ((x >> 1) & ~0x1F) + BLOCK32[(y >> 3) & 3][(x >> 3) & 7]) << 6)
                + COL32[y & 7][x & 7];
    }
    private static int addr8(int bw, int x, int y) {
        int col = (y & 15) >> 2, sx = (col & 1) != 0 ? ((x & 15) ^ 4) : (x & 15);
        return ((((y >> 1) & ~0x1F) * (bw >> 1) + ((x >> 2) & ~0x1F)
                + BLOCK32[(y >> 4) & 3][(x >> 4) & 7]) << 8) + COL8_FIRST[y & 3][sx] + col * 64;
    }
}
