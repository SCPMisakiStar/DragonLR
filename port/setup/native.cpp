// The setup's own installer, for a release folder (Tenkaichi3Decomp, Tenkaichi3Decomp.dat and Tenkaichi3Decomp-setup together, no build tools):
// reads the user's disc image directly, checks it, unpacks the game data and runs the self-test. No Python, no 7z.
// It reports through the same event lines as install.py (@step, @note, @ok, @skip, @fail, @stopped, @done), so the
// window (setup.cpp) shows both the same way.
//
//   disc image   ISO 9660: the volume descriptor at sector 16, directory records from the root
//   checks       SHA-1 of BIN/DBZP.BIN and of SLUS_216.78 laid out as a flat image from 0x100000 (the values of
//                config/DBZP.yaml and config/SLUS_216.78.yaml)
//   game data    gamedata/disc/<loose files>, and every DATA/*.AFS archive split into gamedata/<name>/00000.bin ...
//                (the layout of port/tools/extract_disc.py)
//   European     optional, a second image (SLES-54945): 410 entries of DATA/PZS3EU1.AFS for translated menus/HUD,
//                plus entry 1 of DATA/PZS3EU0.AFS for the native language selector and ZS3EUOP.ADX for the
//                EU opening soundtrack (as port/tools/extract_eu.py).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <exception>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef BT3_ANDROID
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#endif
#include <SDL3/SDL.h>
#include "native.h"

namespace {

const char *kRomSha1 = "caee6c2269bba89fc51eea9e7beac3adbec9dc52";
const char *kDbzpSha1 = "4f910969e05d9b25c83af7642b60da9949a4348b";
const Uint32 kRomBase = 0x100000, kRomEnd = 0x2FF180;
const char *kGame = "Tenkaichi3Decomp";

std::mutex sLock;
std::mutex sThreadLock;
std::vector<std::string> sLines;
std::thread sThread;
std::atomic<bool> sRunning(false), sCancel(false);
std::string sDiagnosticPath;

void say(const std::string &line) {
    std::lock_guard<std::mutex> lock(sLock);
    sLines.push_back(line);
    if (!sDiagnosticPath.empty()) {
        FILE *log = fopen(sDiagnosticPath.c_str(), "ab");
        if (log != NULL) { fprintf(log, "%s\n", line.c_str()); fflush(log); fclose(log); }
    }
}

struct Stop { std::string why; };

// ------------------------------------------------------------------------------------------------------- SHA-1
struct Sha1 {
    Uint32 h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    Uint8 block[64];
    Uint64 total = 0;
    size_t fill = 0;

    static Uint32 rol(Uint32 v, int n) { return (v << n) | (v >> (32 - n)); }
    void compress() {
        Uint32 w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 16; i++) {
            w[i] = (Uint32)block[i * 4] << 24 | (Uint32)block[i * 4 + 1] << 16 | (Uint32)block[i * 4 + 2] << 8 | block[i * 4 + 3];
        }
        for (int i = 16; i < 80; i++) {
            w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        for (int i = 0; i < 80; i++) {
            Uint32 f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
            Uint32 k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
            Uint32 t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    void add(const Uint8 *p, size_t n) {
        total += n;
        while (n > 0) {
            size_t take = 64 - fill < n ? 64 - fill : n;
            memcpy(block + fill, p, take);
            fill += take; p += take; n -= take;
            if (fill == 64) {
                compress();
                fill = 0;
            }
        }
    }
    std::string hex() {
        Uint64 bits = total * 8;
        Uint8 pad = 0x80, zero = 0, len[8];
        char out[41];
        add(&pad, 1);
        while (fill != 56) {
            add(&zero, 1);
        }
        for (int i = 0; i < 8; i++) {
            len[i] = (Uint8)(bits >> (56 - i * 8));
        }
        add(len, 8);
        for (int i = 0; i < 5; i++) {
            snprintf(out + i * 8, 9, "%08x", h[i]);
        }
        return out;
    }
};

// ------------------------------------------------------------------------------------------------- the disc image
struct IsoFile { std::string path; Uint64 offset, size; };

struct Iso {
    SDL_IOStream *io = NULL;
    Uint64 imageSize = 0;
    std::vector<IsoFile> files;

    void read(Uint64 offset, void *buf, size_t n) {
        if (io == NULL || offset > imageSize || (Uint64)n > imageSize - offset ||
            offset > (Uint64)INT64_MAX ||
            SDL_SeekIO(io, (Sint64)offset, SDL_IO_SEEK_SET) < 0 || SDL_ReadIO(io, buf, n) != n) {
            throw Stop{"The disc image could not be read to its end. It may be incomplete."};
        }
    }
    void walk(Uint32 lba, Uint32 size, const std::string &dir, int depth) {
        const Uint64 base = (Uint64)lba * 2048;
        if (base > imageSize || (Uint64)size > imageSize - base) {
            throw Stop{"The disc image contains an invalid directory extent."};
        }
        Uint8 sector[2048];
        for (Uint64 sectorOffset = 0; sectorOffset < size;) {
            const size_t sectorBytes = size - sectorOffset < sizeof(sector)
                ? (size_t)(size - sectorOffset) : sizeof(sector);
            read(base + sectorOffset, sector, sectorBytes);
            for (size_t pos = 0; pos < sectorBytes;) {
                Uint8 len = sector[pos];
                if (len == 0) break; // Directory records do not cross sector boundaries.
                if (len < 34 || (size_t)len > sectorBytes - pos) {
                    throw Stop{"The disc image contains a damaged directory record."};
                }
                Uint8 nameLen = sector[pos + 32];
                if ((size_t)nameLen > (size_t)len - 33) {
                    throw Stop{"The disc image contains a damaged directory name."};
                }
                Uint32 ext, bytes;
                memcpy(&ext, sector + pos + 2, 4);
                memcpy(&bytes, sector + pos + 10, 4);
                Uint8 flags = sector[pos + 25];
                std::string name((const char *)&sector[pos + 33], nameLen);
                pos += len;
                if (nameLen == 1 && (name[0] == 0 || name[0] == 1)) continue;
                size_t semi = name.find(';');
                if (semi != std::string::npos) name.resize(semi);
                if (!name.empty() && name.back() == '.') name.pop_back();
                const Uint64 extent = (Uint64)ext * 2048;
                if (extent > imageSize || (Uint64)bytes > imageSize - extent) {
                    throw Stop{"The disc image contains an invalid file extent."};
                }
                if (flags & 2) {
                    if (depth < 8) walk(ext, bytes, dir + name + "/", depth + 1);
                } else if (!files.empty() && files.back().path == dir + name) {
                    if (files.back().size > UINT64_MAX - bytes) {
                        throw Stop{"The disc image contains an oversized file."};
                    }
                    files.back().size += bytes; // A file in several extents: they follow each other.
                } else {
                    files.push_back({dir + name, extent, bytes});
                }
            }
            sectorOffset += sectorBytes;
        }
    }
    void open(const std::string &path) {
        Uint8 pvd[2048];
        Uint32 lba, size;
        io = SDL_IOFromFile(path.c_str(), "rb");
        if (io == NULL) throw Stop{"The disc image could not be opened: " + path};
        const Sint64 length = SDL_GetIOSize(io);
        if (length < 0) throw Stop{"The disc image size could not be determined."};
        imageSize = (Uint64)length;
        if (imageSize < 17ull * 2048 ||
            SDL_SeekIO(io, 16 * 2048, SDL_IO_SEEK_SET) < 0 ||
            SDL_ReadIO(io, pvd, sizeof(pvd)) != sizeof(pvd) || pvd[0] != 1 ||
            memcmp(pvd + 1, "CD001", 5) != 0 ||
            pvd[156] < 34 || pvd[156] > sizeof(pvd) - 156) {
            throw Stop{"This file is not a valid disc image (.iso). Compressed images (.chd, .cso, .gz) have to be converted to .iso first."};
        }
        memcpy(&lba, pvd + 156 + 2, 4);
        memcpy(&size, pvd + 156 + 10, 4);
        walk(lba, size, "", 0);
    }
    const IsoFile *find(const char *path) {
        for (auto &f : files) {
            if (SDL_strcasecmp(f.path.c_str(), path) == 0) return &f;
        }
        return NULL;
    }
    ~Iso() {
        if (io != NULL) SDL_CloseIO(io);
    }
};
// TLOT may recognize a VOL\0-tagged archive only when its dynamically-sized
// (count, offset/size) table is internally consistent. Strict mode remains AFS-only.
bool afs_header_supported(const Uint8 head[8], bool tlot) {
    return memcmp(head, "AFS\0", 4) == 0 ||
           (tlot && memcmp(head, "VOL\0", 4) == 0);
}

Uint32 afs_entry_count(const Uint8 head[8]) {
    Uint32 count = 0;
    memcpy(&count, head + 4, sizeof(count)); // PS2/Android AFS fields are little-endian.
    return count;
}

class AfsTableReader {
    Iso &iso;
    const IsoFile &archive;
    Uint32 count;
    bool volArchive;
    bool volLayout;
    bool volIgnoreZeroOffsets;
    Uint32 values[8192];
    Uint32 first = 0, loaded = 0;
    bool ready = false;
    // TLOT VOL archives store the first absolute data offset, then zero offsets
    // for packed entries. Reconstruct those offsets in index order.
    Uint64 volNextOffset = 0;
    Uint32 volNextIndex = 0;

public:
    AfsTableReader(Iso &source, const IsoFile &file, Uint32 entries, bool tlot = false)
        : iso(source), archive(file), count(entries),
          volArchive(tlot && [&]() { Uint8 h[4]; iso.read(file.offset, h, sizeof(h)); return memcmp(h, "VOL\0", 4) == 0; }()),
          volLayout(volArchive && getenv("BT3_TLOT_ALTERNATE") != NULL &&
                    strcmp(getenv("BT3_TLOT_ALTERNATE"), "1") == 0 &&
                    !(getenv("BT3_TLOT_IGNORE_ZERO_OFFSETS") != NULL &&
                      strcmp(getenv("BT3_TLOT_IGNORE_ZERO_OFFSETS"), "1") == 0)),
          volIgnoreZeroOffsets(volArchive && getenv("BT3_TLOT_IGNORE_ZERO_OFFSETS") != NULL &&
                    strcmp(getenv("BT3_TLOT_IGNORE_ZERO_OFFSETS"), "1") == 0) {
        if ((Uint64)count * 8 + 8 > archive.size) {
            throw Stop{"An archive on the disc (" + archive.path + ") is damaged."};
        }
        // TLOT-only VOL investigation: capture raw header/table words without relaxing
        // any validation or changing the interpretation used by the extractor.
        if (volLayout) {
            Uint8 raw[72] = {};
            const size_t rawBytes = archive.size < sizeof(raw) ? (size_t)archive.size : sizeof(raw);
            iso.read(archive.offset, raw, rawBytes);
            char dump[3 * sizeof(raw) + 1] = {};
            size_t used = 0;
            for (size_t i = 0; i < rawBytes && used + 4 < sizeof(dump); ++i) {
                used += (size_t)snprintf(dump + used, sizeof(dump) - used, "%02X%s",
                                         raw[i], (i + 1 == rawBytes) ? "" : " ");
            }
            say("[diag] TLOT VOL raw header/table bytes " + archive.path + ": " + dump);
            const Uint32 sampleCount = count < 8 ? count : 8;
            for (Uint32 i = 0; i < sampleCount; ++i) {
                Uint32 a = 0, b = 0;
                memcpy(&a, raw + 8 + (size_t)i * 8, sizeof(a));
                memcpy(&b, raw + 12 + (size_t)i * 8, sizeof(b));
                say("[diag] TLOT VOL raw entry " + archive.path + " index=" + std::to_string(i) +
                    " word0=" + std::to_string(a) + " word1=" + std::to_string(b) +
                    " swappedOffset=" + std::to_string(b) + " swappedSize=" + std::to_string(a));
            }

            // Full TLOT-only index survey. This is observational: it does not alter
            // the AFS reader, accept entries, or relax any bounds checks.
            const Uint64 tableBytes = (Uint64)count * 8;
            std::vector<Uint8> tableRaw((size_t)tableBytes);
            if (tableBytes != 0) {
                iso.read(archive.offset + 8, tableRaw.data(), (size_t)tableBytes);
            }
            Uint64 zeroWords = 0, nonzeroWords = 0, inArchiveWords = 0;
            Uint64 aligned16Words = 0, aligned2048Words = 0, monotonicPairs = 0;
            Uint32 previous = 0;
            bool havePrevious = false;
            Uint32 minNonzero = UINT32_MAX, maxWord = 0;
            for (size_t p = 0; p + 4 <= tableRaw.size(); p += 4) {
                Uint32 value = 0;
                memcpy(&value, tableRaw.data() + p, sizeof(value));
                if (value == 0) ++zeroWords;
                else {
                    ++nonzeroWords;
                    if (value < minNonzero) minNonzero = value;
                    if (value < archive.size) ++inArchiveWords;
                    if ((value & 15u) == 0) ++aligned16Words;
                    if ((value & 2047u) == 0) ++aligned2048Words;
                }
                if (value > maxWord) maxWord = value;
                if (havePrevious && value >= previous) ++monotonicPairs;
                previous = value;
                havePrevious = true;
            }
            say("[diag] TLOT VOL full index survey " + archive.path +
                ": bytes=" + std::to_string(tableBytes) +
                " words32=" + std::to_string(tableRaw.size() / 4) +
                " zeroWords=" + std::to_string(zeroWords) +
                " nonzeroWords=" + std::to_string(nonzeroWords) +
                " inArchiveWords=" + std::to_string(inArchiveWords) +
                " aligned16=" + std::to_string(aligned16Words) +
                " aligned2048=" + std::to_string(aligned2048Words) +
                " nondecreasingAdjacent=" + std::to_string(monotonicPairs) +
                " minNonzero=" + std::to_string(minNonzero == UINT32_MAX ? 0 : minNonzero) +
                " maxWord=" + std::to_string(maxWord));

            // Dump the first 48 32-bit words with their byte positions. This reveals
            // whether the apparent 8-byte records are actually interleaved arrays.
            const size_t wordDumpCount = tableRaw.size() / 4 < 48 ? tableRaw.size() / 4 : 48;
            for (size_t i = 0; i < wordDumpCount; ++i) {
                Uint32 value = 0;
                memcpy(&value, tableRaw.data() + i * 4, sizeof(value));
                say("[diag] TLOT VOL index word " + archive.path +
                    " byte=" + std::to_string(8 + i * 4) +
                    " word=" + std::to_string(i) +
                    " value=" + std::to_string(value));
            }

            // Summarize candidate record strides without interpreting them as valid.
            for (size_t stride : { (size_t)8, (size_t)12, (size_t)16 }) {
                const size_t records = tableRaw.size() / stride;
                Uint64 allZero = 0, firstZeroSecondNonzero = 0;
                Uint64 firstNonzeroSecondZero = 0, bothNonzero = 0;
                for (size_t i = 0; i < records; ++i) {
                    Uint32 a = 0, b = 0;
                    memcpy(&a, tableRaw.data() + i * stride, sizeof(a));
                    memcpy(&b, tableRaw.data() + i * stride + 4, sizeof(b));
                    if (a == 0 && b == 0) ++allZero;
                    else if (a == 0 && b != 0) ++firstZeroSecondNonzero;
                    else if (a != 0 && b == 0) ++firstNonzeroSecondZero;
                    else ++bothNonzero;
                }
                say("[diag] TLOT VOL candidate stride " + archive.path +
                    ": stride=" + std::to_string(stride) +
                    " records=" + std::to_string(records) +
                    " bothZero=" + std::to_string(allZero) +
                    " firstZeroSecondNonzero=" + std::to_string(firstZeroSecondNonzero) +
                    " firstNonzeroSecondZero=" + std::to_string(firstNonzeroSecondZero) +
                    " bothNonzero=" + std::to_string(bothNonzero));
            }
        }
    }

    void read(Uint32 index, Uint32 &offset, Uint32 &size) {
        if (index >= count) {
            throw Stop{"An archive on the disc (" + archive.path + ") is damaged."};
        }
        if (!ready || index < first || index >= first + loaded) {
            first = (index / 4096) * 4096;
            loaded = count - first;
            if (loaded > 4096) loaded = 4096;
            iso.read(archive.offset + 8 + (Uint64)first * 8, values, (size_t)loaded * 8);
            ready = true;
        }
        const Uint32 slot = (index - first) * 2;
        offset = values[slot];
        size = values[slot + 1];
        const Uint64 tableEnd = (Uint64)count * 8 + 8;
        if (volIgnoreZeroOffsets && offset == 0) {
            say("[diag] TLOT VOL zero-offset entry ignored by experimental switch: " + archive.path +
                " index=" + std::to_string(index) + " storedSize=" + std::to_string(size));
            offset = 0;
            size = 0;
            return;
        }
        if (volLayout) {
            if (index != volNextIndex) {
                throw Stop{"TLOT VOL entries must be resolved in sequential index order (" + archive.path + ")."};
            }
            const Uint32 storedOffset = offset;
            Uint64 resolvedOffset = storedOffset;
            if (index != 0 && storedOffset == 0) {
                resolvedOffset = volNextOffset;
            } else if (index != 0 && resolvedOffset < volNextOffset) {
                say("[diag] TLOT VOL explicit offset overlaps preceding entry: " + archive.path +
                    " index=" + std::to_string(index) +
                    " storedOffset=" + std::to_string(storedOffset) +
                    " minimumOffset=" + std::to_string(volNextOffset));
                throw Stop{"The TLOT VOL archive (" + archive.path + ") contains overlapping entries."};
            }
            if (size != 0 && resolvedOffset < tableEnd) {
                say("[diag] TLOT VOL reconstructed entry overlaps index: " + archive.path +
                    " index=" + std::to_string(index) +
                    " offset=" + std::to_string(resolvedOffset) +
                    " size=" + std::to_string(size) +
                    " tableEnd=" + std::to_string(tableEnd));
                throw Stop{"The TLOT VOL archive (" + archive.path + ") contains an entry overlapping its index."};
            }
            if (resolvedOffset > archive.size || (Uint64)size > archive.size - resolvedOffset) {
                say("[diag] TLOT VOL reconstructed entry exceeds archive: " + archive.path +
                    " index=" + std::to_string(index) +
                    " offset=" + std::to_string(resolvedOffset) +
                    " size=" + std::to_string(size) +
                    " archiveBytes=" + std::to_string(archive.size));
                throw Stop{"The TLOT VOL archive (" + archive.path + ") contains an entry outside its bounds."};
            }
            offset = (Uint32)resolvedOffset;
            Uint64 next = resolvedOffset + size;
            // VOL payloads are packed on 16-byte boundaries. Keep the cursor
            // wide until after bounds checks to avoid 32-bit wraparound.
            if (next > UINT64_MAX - 15) {
                throw Stop{"The TLOT VOL archive (" + archive.path + ") has an overflowing entry boundary."};
            }
            volNextOffset = (next + 15) & ~((Uint64)15);
            ++volNextIndex;
            return;
        }
        if ((Uint64)offset + size > archive.size) {
            const std::string detail = "[diag] VOL/AFS table entry out of archive bounds: " + archive.path +
                " index=" + std::to_string(index) + " offset=" + std::to_string(offset) +
                " size=" + std::to_string(size) + " archiveBytes=" + std::to_string(archive.size) +
                " tableEnd=" + std::to_string(tableEnd);
            say(detail);
            throw Stop{"An archive on the disc (" + archive.path + ") is damaged: an entry exceeds the archive bounds."};
        }
        if (volArchive && size != 0 && offset < tableEnd) {
            const std::string detail = "[diag] VOL/AFS table entry overlaps header/table: " + archive.path +
                " index=" + std::to_string(index) + " offset=" + std::to_string(offset) +
                " size=" + std::to_string(size) + " archiveBytes=" + std::to_string(archive.size) +
                " tableEnd=" + std::to_string(tableEnd);
            say(detail);
            throw Stop{"An archive on the disc (" + archive.path + ") is damaged: an entry overlaps its table."};
        }
    }
};


std::string lower(std::string s) {
    for (auto &c : s) {
        c = (char)tolower((unsigned char)c);
    }
    return s;
}

std::string upper(std::string s) {
    for (auto &c : s) {
        c = (char)toupper((unsigned char)c);
    }
    return s;
}

void check_cancel() {
    if (sCancel) {
        throw Stop{"Cancelled. Install continues from where it stopped."};
    }
}

// Copies `size` bytes of the image at `offset` into a new file.
void copy_out(Iso &iso, Uint64 offset, Uint64 size, const std::string &path, std::vector<Uint8> &buf) {
    SDL_IOStream *out = SDL_IOFromFile(path.c_str(), "wb");
    if (out == NULL) {
        throw Stop{"Could not write " + path + ". Is the disk full or the folder read-only?"};
    }
    while (size > 0) {
        size_t n = size < buf.size() ? (size_t)size : buf.size();
        iso.read(offset, buf.data(), n);
        if (SDL_WriteIO(out, buf.data(), n) != n) {
            SDL_CloseIO(out);
            throw Stop{"Could not write " + path + ". Is the disk full?"};
        }
        offset += n;
        size -= n;
    }
    if (!SDL_CloseIO(out)) {
        throw Stop{"Could not write " + path + ". Is the disk full?"};
    }
}

// Android storage preflight and resumable, atomic writes for the main game-data extraction.
#ifdef BT3_ANDROID
Uint64 sVerifiedOutputCount = 0;

bool file_matches(const std::string &path, Uint64 size) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && (Uint64)info.st_size == size;
}

bool regular_file_exists(const std::string &path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

bool safe_repair_relative_path(const std::string &path) {
    if (path.empty() || path[0] == '/' || path.find('\\\\') != std::string::npos
            || path.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        size_t end = path.find('/', start);
        std::string part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

// Compare an installed output with the exact byte range in the source ISO. Size alone
// cannot distinguish a damaged file from a same-size file, or an intentional mod.
bool file_matches_iso(const std::string &path, Iso &iso, Uint64 offset, Uint64 size) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || (Uint64)info.st_size != size) return false;
    FILE *input = fopen(path.c_str(), "rb");
    if (input == NULL) return false;
    Uint8 expected[64 * 1024], actual[64 * 1024];
    Uint64 remaining = size, sourceOffset = offset;
    bool matches = true;
    try {
        while (remaining > 0) {
            check_cancel();
            const size_t n = remaining < sizeof(expected) ? (size_t)remaining : sizeof(expected);
            if (fread(actual, 1, n, input) != n) { matches = false; break; }
            iso.read(sourceOffset, expected, n);
            if (memcmp(actual, expected, n) != 0) { matches = false; break; }
            sourceOffset += n;
            remaining -= n;
        }
    } catch (...) {
        fclose(input);
        throw;
    }
    fclose(input);
    return matches;
}

// Preserve every existing file before replacing it. Backups live outside the game's
// active lookup folders and are never overwritten by a later repair.
void backup_repair_file(const std::string &path, const std::string &data, const std::string &relative) {
    if (!safe_repair_relative_path(relative)) {
        throw Stop{"Refusing an unsafe path from the source ISO during repair: " + relative};
    }
    struct stat sourceInfo;
    if (stat(path.c_str(), &sourceInfo) != 0) {
        if (errno == ENOENT) return;
        throw Stop{"Could not inspect existing file before repair: " + path};
    }
    if (!S_ISREG(sourceInfo.st_mode)) {
        throw Stop{"Refusing to replace a non-regular installation file: " + path};
    }
    const std::string backupRoot = data + ".repair-backup/";
    const std::string backup = backupRoot + relative + "." + std::to_string(SDL_GetTicksNS());
    const std::string parent = backup.substr(0, backup.find_last_of('/'));
    if (!SDL_CreateDirectory(parent.c_str())) {
        struct stat parentInfo;
        if (stat(parent.c_str(), &parentInfo) != 0 || !S_ISDIR(parentInfo.st_mode)) {
            throw Stop{"Could not create repair backup folder: " + parent};
        }
    }
    const std::string part = backup + ".part";
    int input = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (input < 0) throw Stop{"Could not open file for repair backup: " + path};
    int output = open(part.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (output < 0) {
        close(input);
        throw Stop{"Could not create repair backup: " + part};
    }
    Uint8 buffer[64 * 1024];
    bool ok = true;
    for (;;) {
        ssize_t count = read(input, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) { ok = false; break; }
        if (count == 0) break;
        ssize_t written = 0;
        while (written < count) {
            ssize_t n = write(output, buffer + written, (size_t)(count - written));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = false; break; }
            written += n;
        }
        if (!ok) break;
    }
    if (ok && fsync(output) != 0) ok = false;
    if (close(input) != 0) ok = false;
    if (close(output) != 0) ok = false;
    if (!ok || rename(part.c_str(), backup.c_str()) != 0) {
        unlink(part.c_str());
        throw Stop{"Could not finish repair backup for: " + path};
    }
    say("[diag] Repair backup saved: " + backup);
}

bool checked_add(Uint64 &value, Uint64 amount) {
    if (amount > UINT64_MAX - value) return false;
    value += amount;
    return true;
}

bool checked_mul(Uint64 a, Uint64 b, Uint64 &result) {
    if (a != 0 && b > UINT64_MAX / a) return false;
    result = a * b;
    return true;
}

bool add_repair_backup_space(const std::string &path, Uint64 &backupBytes, Uint64 &largest) {
    struct stat info;
    if (stat(path.c_str(), &info) != 0) return errno == ENOENT;
    if (!S_ISREG(info.st_mode)) return false;
    const Uint64 size = (Uint64)info.st_size;
    if (!checked_add(backupBytes, size)) return false;
    if (size > largest) largest = size;
    return true;
}

void verify_android_outputs(const std::string &data, Iso &iso,
                            const std::vector<const IsoFile *> &take, bool repair, bool tlot) {
    Uint64 verified = 0;
    for (const IsoFile *f : take) {
        std::string u = upper(f->path);
        bool afs = u.rfind("DATA/", 0) == 0 && u.size() > 4 && u.compare(u.size() - 4, 4, ".AFS") == 0;
        if (!afs) {
            const std::string out = data + "disc/" + u;
            const bool valid = repair ? file_matches_iso(out, iso, f->offset, f->size)
                                      : file_matches(out, f->size);
            if (!valid) {
                throw Stop{"Verification failed: " + out + " does not match the source ISO."};
            }
            ++verified;
            check_cancel();
            continue;
        }
        Uint8 head[8];
        Uint32 count;
        iso.read(f->offset, head, sizeof(head));
        count = afs_entry_count(head);
        if (!afs_header_supported(head, tlot) || (Uint64)count * 8 + 8 > f->size) {
            throw Stop{"An archive on the disc (" + f->path + ") is damaged."};
        }
        const std::string stem = lower(u.substr(5, u.size() - 9));
        const std::string dir = data + stem + "/";
        AfsTableReader table(iso, *f, count, tlot);
        for (Uint32 i = 0; i < count; ++i) {
            Uint32 offset, size;
            table.read(i, offset, size);
            char name[32];
            snprintf(name, sizeof(name), "%05u.bin", i);
            const std::string out = dir + name;
            const bool valid = repair ? file_matches_iso(out, iso, f->offset + offset, size)
                                      : file_matches(out, size);
            if (!valid) {
                throw Stop{"Verification failed: " + out + " does not match the source ISO."};
            }
            ++verified;
            check_cancel();
        }
    }
    sVerifiedOutputCount = verified;
}

void check_android_space(const std::string &root, const std::string &data, Iso &iso,
                         const std::vector<const IsoFile *> &take, bool repair, bool tlot) {
    Uint64 bytes = 0, backupBytes = 0, files = 0, largest = 0;
    for (const IsoFile *f : take) {
        say(std::string("[diag] Processing ISO file: ") + f->path);
        std::string u = upper(f->path);
        bool afs = u.rfind("DATA/", 0) == 0 && u.size() > 4 && u.compare(u.size() - 4, 4, ".AFS") == 0;
        if (!afs) {
            std::string out = data + "disc/" + u;
            const bool matches = repair ? file_matches_iso(out, iso, f->offset, f->size)
                                        : file_matches(out, f->size);
            if (!matches) {
                if (!checked_add(bytes, f->size) || !checked_add(files, 1)) {
                    throw Stop{"The game data size exceeds Android's supported storage accounting range."};
                }
                if (repair && !add_repair_backup_space(out, backupBytes, largest)) {
                    throw Stop{"Repair backup size could not be safely accounted for."};
                }
                if (f->size > largest) largest = f->size;
            }
            continue;
        }
        say(std::string("[diag] Preflight reading AFS header: ") + f->path);
        Uint8 head[8];
        Uint32 count;
        iso.read(f->offset, head, sizeof(head));
        count = afs_entry_count(head);
        char afsHeaderInfo[256];
        snprintf(afsHeaderInfo, sizeof(afsHeaderInfo),
                 "[diag] AFS header %s: magic=%02X %02X %02X %02X countLE=%u archiveBytes=%llu tableBytes=%llu",
                 f->path.c_str(), head[0], head[1], head[2], head[3], count,
                 (unsigned long long)f->size,
                 (unsigned long long)((Uint64)count * 8 + 8));
        say(afsHeaderInfo);
        if (!afs_header_supported(head, tlot) || (Uint64)count * 8 + 8 > f->size) {
            const char *reason = !afs_header_supported(head, tlot)
                ? "unsupported archive magic (TLOT accepts VOL\\0 only when enabled)"
                : "entry table exceeds archive size";
            say(std::string("[diag] AFS preflight rejected ") + f->path + ": " + reason);
            throw Stop{"An archive on the disc (" + f->path + ") is damaged."};
        }
        say(std::string("[diag] Preflight scanning AFS entries with bounded reads: ") + f->path + " entries=" + std::to_string(count));
        std::string stem = lower(u.substr(5, u.size() - 9)), dir = data + stem + "/";
        AfsTableReader table(iso, *f, count, tlot);
        for (Uint32 i = 0; i < count; i++) {
            Uint32 offset, size;
            table.read(i, offset, size);
            char name[32];
            snprintf(name, sizeof(name), "%05u.bin", i);
            const std::string output = dir + name;
            const bool matches = repair ? file_matches_iso(output, iso, f->offset + offset, size)
                                        : file_matches(output, size);
            if (!matches) {
                if (!checked_add(bytes, size) || !checked_add(files, 1)) {
                    throw Stop{"The game data size exceeds Android's supported storage accounting range."};
                }
                if (repair && !add_repair_backup_space(output, backupBytes, largest)) {
                    throw Stop{"Repair backup size could not be safely accounted for."};
                }
                if (size > largest) largest = size;
            }
        }
    }
    struct statvfs space;
    if (statvfs(root.c_str(), &space) != 0) {
        throw Stop{"Android could not check the available storage. Check the app's storage permission and try again."};
    }
    Uint64 available;
    if (!checked_mul((Uint64)space.f_bavail, (Uint64)space.f_frsize, available)) {
        throw Stop{"Android reported an invalid available-storage value."};
    }
    // Reserve one 4 KiB filesystem block per output file, 5% safety margin and 16 MiB for metadata/temp files.
    Uint64 required = bytes, blockReserve;
    if (!checked_add(required, backupBytes) || !checked_mul(files, 4096, blockReserve) || !checked_add(required, blockReserve) ||
        !checked_add(required, bytes / 20) || !checked_add(required, largest) ||
        !checked_add(required, 16ull << 20)) {
        required = UINT64_MAX;
    }
    if (available < required) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "Not enough free storage. Remaining game data needs about %.2f GB; Android reports %.2f GB free. "
                 "Free up storage and retry. Completed files will be reused.",
                 required / 1073741824.0, available / 1073741824.0);
        throw Stop{msg};
    }
    char line[128];
    snprintf(line, sizeof(line), "@note storage OK: about %.2f GB needed, %.2f GB free",
             required / 1073741824.0, available / 1073741824.0);
    say(line);
}
#else
// The repair UI is Android-only. Keep desktop builds linkable and fail closed if
// a repair flag is ever passed there.
bool safe_repair_relative_path(const std::string &) { return false; }
bool file_matches_iso(const std::string &, Iso &, Uint64, Uint64) { return false; }
void backup_repair_file(const std::string &, const std::string &, const std::string &) {
    throw Stop{"ISO repair is only available on Android."};
}
#endif

#ifdef BT3_ANDROID
// Time spent in each kind of operation since the last "[perf]" line (installer thread only).
struct Perf {
    Uint64 check = 0, read = 0, create = 0, write = 0, close = 0, rename = 0; // nanoseconds
    Uint64 bytes = 0, since = 0;
    Uint32 files = 0, retries = 0;
} sPerf;

struct Timed {
    Uint64 &sum, start;
    explicit Timed(Uint64 &s) : sum(s), start(SDL_GetTicksNS()) {}
    ~Timed() { sum += SDL_GetTicksNS() - start; }
};

void perf_reset() {
    sPerf = Perf();
    sPerf.since = SDL_GetTicksNS();
}

// One line for the files handled since the last one. It also times the lookup of a name that does not exist in
// `dir`: if that grows with the number of files in the folder, the storage layer is searching the whole folder.
void perf_report(const std::string &archive, Uint32 at, Uint32 count, const std::string &dir) {
    struct stat info;
    const std::string probe = dir + "probe-" + std::to_string(at) + ".none";
    const Uint64 before = SDL_GetTicksNS();
    (void)stat(probe.c_str(), &info);
    const Uint64 lookup = SDL_GetTicksNS() - before;
    const double seconds = (double)(before - sPerf.since) / 1e9;
    char line[320];
    snprintf(line, sizeof(line),
             "[perf] %s %u/%u: %u files, %.1f MB in %.2f s (%.0f files/s); ms: check=%.0f read=%.0f create=%.0f "
             "write=%.0f close=%.0f rename=%.0f; missing-name lookup=%.0f us; retries=%u",
             archive.c_str(), (unsigned)at, (unsigned)count, (unsigned)sPerf.files, sPerf.bytes / 1048576.0, seconds,
             seconds > 0 ? sPerf.files / seconds : 0.0, sPerf.check / 1e6, sPerf.read / 1e6, sPerf.create / 1e6,
             sPerf.write / 1e6, sPerf.close / 1e6, sPerf.rename / 1e6, lookup / 1e3, (unsigned)sPerf.retries);
    say(line);
    perf_reset();
}

// The filesystem a path is on, from the kernel's mount list (the longest mount point that contains it).
std::string filesystem_of(const std::string &path) {
    char *real = realpath(path.c_str(), NULL);
    const std::string full = real != NULL ? real : path;
    free(real);
    std::string best = "unknown";
    size_t bestLength = 0;
    FILE *mounts = fopen("/proc/self/mounts", "r");
    if (mounts == NULL) {
        return best;
    }
    char row[1024], device[256], point[512], type[64];
    while (fgets(row, sizeof(row), mounts) != NULL) {
        if (sscanf(row, "%255s %511s %63s", device, point, type) != 3) continue;
        const size_t n = strlen(point);
        const bool inside = full.compare(0, n, point) == 0 && (n == 1 || full.size() == n || full[n] == '/');
        if (inside && n >= bestLength) { // (a later mount on the same point hides the earlier one)
            bestLength = n;
            best = std::string(type) + " at " + point;
        }
    }
    fclose(mounts);
    return best;
}

// One attempt at path.part -> path. Returns 0, or the errno of the step named in `what`; the temporary file is
// left for the caller to look at and remove.
int write_entry(Iso &iso, Uint64 offset, Uint64 size, const std::string &path, const std::string &part,
                std::vector<Uint8> &buf, const char *&what) {
    int fd;
    {
        Timed t(sPerf.create);
        fd = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    }
    if (fd < 0) {
        what = "create temporary file";
        return errno;
    }
    Uint64 remaining = size;
    while (remaining > 0) {
        size_t n = remaining < buf.size() ? (size_t)remaining : buf.size();
        try {
            check_cancel();
            Timed t(sPerf.read);
            iso.read(offset, buf.data(), n);
        } catch (...) {
            close(fd);
            unlink(part.c_str());
            throw;
        }
        Timed t(sPerf.write);
        size_t written = 0;
        while (written < n) {
            ssize_t result = write(fd, buf.data() + written, n - written);
            if (result < 0 && errno == EINTR) continue;
            if (result <= 0) {
                const int e = result < 0 ? errno : EIO;
                close(fd);
                what = "write temporary file";
                return e;
            }
            written += (size_t)result;
        }
        offset += n;
        remaining -= n;
    }
    {
        Timed t(sPerf.close);
        if (close(fd) != 0) {
            what = "close temporary file";
            return errno;
        }
    }
    Timed t(sPerf.rename);
    if (rename(part.c_str(), path.c_str()) != 0) {
        what = "finalize";
        return errno;
    }
    return 0;
}
#endif

void copy_out_atomic(Iso &iso, Uint64 offset, Uint64 size, const std::string &path,
                     std::vector<Uint8> &buf, bool force = false) {
#ifdef BT3_ANDROID
    sPerf.files++;
    {
        Timed t(sPerf.check);
        if (!force && file_matches(path, size)) {
            return;
        }
    }
    // The archive directory is verified once before its entries are extracted.
#endif
    const std::string part = path + ".part";
#ifdef BT3_ANDROID
    for (int attempt = 1;; attempt++) {
        const char *what = "";
        const int e = write_entry(iso, offset, size, path, part, buf, what);
        if (e == 0) {
            sPerf.bytes += size;
            return;
        }
        struct stat info;
        const size_t slash = path.find_last_of('/');
        const bool parentExists = slash != std::string::npos &&
                                  stat(path.substr(0, slash).c_str(), &info) == 0 && S_ISDIR(info.st_mode);
        const bool tempExists = stat(part.c_str(), &info) == 0;
        say("[diag] Failed to " + std::string(what) + " " + path + ": attempt=" + std::to_string(attempt) +
            ", temp_exists=" + (tempExists ? "yes" : "no") + ", parent_exists=" + (parentExists ? "yes" : "no") +
            ", errno=" + std::to_string(e) + " (" + strerror(e) + ")");
        unlink(part.c_str());
        // "No such file" with the folder still there: write the whole entry again, a limited number of times.
        // A missing folder is never recreated: the files already in it are gone.
        if (e == ENOENT && parentExists && attempt < 3) {
            sPerf.retries++;
            SDL_Delay(50 * attempt);
            continue;
        }
        std::string why = "Could not " + std::string(what) + " " + (strcmp(what, "finalize") == 0 ? path : part) +
                          ". Android error " + std::to_string(e) + ": " + strerror(e);
        if (!parentExists) {
            why += ". Its folder disappeared during the extraction.";
        }
        throw Stop{why};
    }
#else
    SDL_IOStream *out = SDL_IOFromFile(part.c_str(), "wb");
    if (out == NULL) {
        throw Stop{"Could not write " + part + ". Is the disk full or the folder read-only?"};
    }
    Uint64 remaining = size;
    while (remaining > 0) {
        size_t n = remaining < buf.size() ? (size_t)remaining : buf.size();
        iso.read(offset, buf.data(), n);
        if (SDL_WriteIO(out, buf.data(), n) != n) {
            SDL_CloseIO(out);
            SDL_RemovePath(part.c_str());
            throw Stop{"Could not write " + part + ". Is the disk full?"};
        }
        offset += n;
        remaining -= n;
    }
    if (!SDL_CloseIO(out)) {
        SDL_RemovePath(part.c_str());
        throw Stop{"Could not finish writing " + part + ". Is the disk full?"};
    }
    SDL_RemovePath(path.c_str());
    if (!SDL_RenamePath(part.c_str(), path.c_str())) {
        SDL_RemovePath(part.c_str());
        throw Stop{"Could not finalize " + path + ". Check available storage and permissions."};
    }
#endif
}

// "@step k n Title": the steps of this run are numbered as the window lists them (setup.cpp, reset_rows).
int sStep, sSteps;
void step(const char *title) {
    char line[96];
    snprintf(line, sizeof(line), "@step %d %d %s", ++sStep, sSteps, title);
    say(line);
}

bool valid_ps2_elf(const std::vector<Uint8> &elf) {
    if (elf.size() < 52 || memcmp(elf.data(), "\177ELF", 4) != 0 ||
        elf[4] != 1 || elf[5] != 1 || elf[6] != 1) return false;
    Uint16 type, machine, phentsize, phnum;
    Uint32 phoff;
    memcpy(&type, elf.data() + 16, 2);
    memcpy(&machine, elf.data() + 18, 2);
    memcpy(&phoff, elf.data() + 28, 4);
    memcpy(&phentsize, elf.data() + 42, 2);
    memcpy(&phnum, elf.data() + 44, 2);
    if (type != 2 || machine != 8 || phentsize < 32 || phnum == 0 ||
        phoff > elf.size() || (Uint64)phnum * phentsize > elf.size() - phoff) return false;
    bool hasGameLoadSegment = false;
    for (Uint32 i = 0; i < phnum; ++i) {
        const Uint8 *ph = elf.data() + phoff + (Uint64)i * phentsize;
        Uint32 kind, offset, address, fileSize, memorySize;
        memcpy(&kind, ph, 4);
        if (kind != 1) continue;
        memcpy(&offset, ph + 4, 4);
        memcpy(&address, ph + 8, 4);
        memcpy(&fileSize, ph + 16, 4);
        memcpy(&memorySize, ph + 20, 4);
        if ((Uint64)offset + fileSize > elf.size() || memorySize < fileSize ||
            (Uint64)address + memorySize > UINT32_MAX) return false;
        if ((Uint64)address < kRomEnd && (Uint64)address + memorySize > kRomBase) {
            hasGameLoadSegment = true;
        }
    }
    return hasGameLoadSegment;
}

void step_disc(Iso &iso, const std::string &path, bool flexible, bool tlot) {
    step("Disc image");
    say("[diag] Opening ISO and reading its directory tree.");
    iso.open(path);
    say(std::string("[diag] ISO directory tree loaded; entries: ") + std::to_string(iso.files.size()));
    const IsoFile *slus = iso.find("SLUS_216.78"), *dbzp = iso.find("BIN/DBZP.BIN");
    if (slus == NULL || dbzp == NULL) {
        throw Stop{"This is not a disc image of the USA release of Budokai Tenkaichi 3 (no SLUS_216.78 on it).\n"
                   "Other regions and the Wii version have different programs and are not supported."};
    }
    say("@note checking");
    std::vector<Uint8> elf((size_t)slus->size), rom(kRomEnd - kRomBase, 0), menu((size_t)dbzp->size);
    iso.read(slus->offset, elf.data(), elf.size());
    iso.read(dbzp->offset, menu.data(), menu.size());
    if (elf.size() > 0x34 && memcmp(elf.data(), "\177ELF", 4) == 0) {
        Uint32 shoff;
        Uint16 shentsize, shnum;
        memcpy(&shoff, &elf[0x20], 4);
        memcpy(&shentsize, &elf[0x2E], 2);
        memcpy(&shnum, &elf[0x30], 2);
        for (Uint32 i = 0; i < shnum && (size_t)shoff + (size_t)(i + 1) * shentsize <= elf.size(); i++) {
            Uint32 sh[6]; // name, type, flags, address, offset, size
            memcpy(sh, &elf[shoff + (size_t)i * shentsize], sizeof(sh));
            if ((sh[2] & 2) && sh[1] != 8 && sh[5] != 0 && sh[3] >= kRomBase && sh[3] + sh[5] <= kRomEnd && (size_t)sh[4] + sh[5] <= elf.size()) {
                memcpy(&rom[sh[3] - kRomBase], &elf[sh[4]], sh[5]);
            }
        }
    }
    Sha1 a, b;
    a.add(rom.data(), rom.size());
    b.add(menu.data(), menu.size());
    const bool romMatches = a.hex() == kRomSha1;
    const bool dbzpMatches = b.hex() == kDbzpSha1;
    if (!flexible && !tlot) {
        if (!romMatches || !dbzpMatches) {
            throw Stop{"The game's programs on this disc do not have the expected checksums.\n"
                       "Enable flexible ISO identification only for a modified image you trust."};
        }
        say("@ok the USA release, checksums match");
        return;
    }
    if (!valid_ps2_elf(elf)) {
        throw Stop{"Flexible identification rejected this image: SLUS_216.78 is not a structurally valid PS2 MIPS ELF."};
    }
    // DBZP.BIN is a proprietary overlay without a generic parser; keep conservative size bounds.
    if (dbzp->size < 4096 || dbzp->size > (64ull << 20)) {
        throw Stop{"Flexible identification rejected this image: BIN/DBZP.BIN has an implausible size."};
    }
    const char *mode = tlot ? "TLOT" : "flexible";
    say(std::string("[diag] ") + mode + " identification accepted structurally valid PS2 ELF; SLUS SHA-1=" +
        (romMatches ? "original" : "modified") + "; DBZP SHA-1=" +
        (dbzpMatches ? "original" : "modified") + ".");
    say(std::string("@ok ") + (tlot ? "TLOT-compatible" : "USA-compatible") +
        " disc structure; checksum differences were tolerated");
}

void step_data(Iso &iso, const std::string &root, const std::string &installName, bool repair, bool tlot) {
    step("Game data");
    say("[diag] Entered Game data stage.");
    say("[diag] Preparing installation paths.");
    std::string data = root + "gamedata/" + (installName.empty() ? "" : installName + "/");
    say("[diag] Data path prepared.");
    std::string marker = data + ".installed";
    say("[diag] Marker path prepared.");
    say(std::string("[diag] Marker check path: ") + marker);
#ifdef BT3_ANDROID
    struct stat markerStat;
    errno = 0;
    int markerStatResult = stat(marker.c_str(), &markerStat);
    int markerErrno = errno;
    say(std::string("[diag] POSIX stat marker returned: result=") + std::to_string(markerStatResult) + ", errno=" + std::to_string(markerErrno));
    bool markerExists = markerStatResult == 0 && S_ISREG(markerStat.st_mode);
    say(std::string("[diag] Marker existence determined with POSIX stat: exists=") + (markerExists ? "yes" : "no"));
#else
    SDL_PathInfo info;
    say("[diag] About to call SDL_GetPathInfo for marker.");
    bool markerExists = SDL_GetPathInfo(marker.c_str(), &info);
    say(std::string("[diag] SDL_GetPathInfo marker returned; exists=") + (markerExists ? "yes" : "no"));
#endif
    if (markerExists && !repair) {
        say("@skip already unpacked");
        return;
    }
    if (repair) say("[diag] Repair mode: comparing installed outputs byte-for-byte with the verified source ISO.");
    say("[diag] Preparing the list of files to extract.");
    std::vector<const IsoFile *> take;
    Uint64 total = 0, done = 0;
    say(std::string("[diag] ISO entries to scan: ") + std::to_string(iso.files.size()));
    size_t scanned = 0;
    for (auto &f : iso.files) {
        if ((scanned++ % 8) == 0) say(std::string("[diag] Scanning ISO directory entry ") + std::to_string(scanned));
        std::string u = upper(f.path);
        if (repair && !safe_repair_relative_path(u)) {
            throw Stop{"Repair refused an unsafe path in the source ISO: " + u};
        }
        if (u == "SLUS_216.78" || u.rfind("BIN/", 0) == 0 || u.rfind("DATA/", 0) == 0) {
            take.push_back(&f);
            if (f.size > UINT64_MAX - total) {
                throw Stop{"The selected game data exceeds the installer's supported size range."};
            }
            total += f.size;
        }
    }
    say(std::string("[diag] Extraction selection complete: ") + std::to_string(take.size()) + " files; total bytes=" + std::to_string(total));
#ifdef BT3_ANDROID
    say("[diag] Checking free storage and AFS tables.");
    check_android_space(root, data, iso, take, repair, tlot);
    say("[diag] Storage preflight completed.");
#endif
#ifdef BT3_ANDROID
    say("[perf] game data storage: " + filesystem_of(root));
    if (!sDiagnosticPath.empty()) {
        say("[perf] shared app storage (this log): " +
            filesystem_of(sDiagnosticPath.substr(0, sDiagnosticPath.rfind('/'))));
    }
    const Uint64 started = SDL_GetTicksNS();
    perf_reset();
#endif
    say("[diag] Allocating 1 MiB extraction buffer.");
    std::vector<Uint8> buf(1 << 20);
    say("[diag] Extraction buffer ready.");
    int files = 0, lastPercent = -1;
    auto progress = [&](Uint64 n) {
        if (n > UINT64_MAX - done) {
            throw Stop{"The extraction progress exceeds the installer's supported size range."};
        }
        done += n;
        int percent = total ? (int)std::min<Uint64>(99, done * 100 / total) : 0;
        if (percent != lastPercent) {
            char line[64];
            snprintf(line, sizeof(line), "@note %d%%, %d files", percent, files);
            say(line);
            lastPercent = percent;
        }
        check_cancel();
    };
    for (const IsoFile *f : take) {
        std::string u = upper(f->path);
        bool afs = u.rfind("DATA/", 0) == 0 && u.size() > 4 && u.compare(u.size() - 4, 4, ".AFS") == 0;
        if (!afs) {
            std::string out = data + "disc/" + u; // upper case, as the game asks for them
            SDL_CreateDirectory(out.substr(0, out.rfind('/')).c_str());
            if (repair) {
                if (!file_matches_iso(out, iso, f->offset, f->size)) {
                    backup_repair_file(out, data, "disc/" + u);
                    copy_out_atomic(iso, f->offset, f->size, out, buf, true);
                }
            } else {
                copy_out_atomic(iso, f->offset, f->size, out, buf);
            }
#ifdef BT3_ANDROID
#endif
            files++;
            progress(f->size);
            continue;
        }
        // an AFS archive: "AFS\0", the number of entries, then (offset, size) of each; one loose file per entry
        std::string stem = lower(u.substr(5, u.size() - 9)), dir = data + stem + "/";
        Uint8 head[8];
        Uint32 count;
        SDL_CreateDirectory(dir.c_str());
#ifdef BT3_ANDROID
        struct stat archiveDirInfo;
        if (stat(dir.c_str(), &archiveDirInfo) != 0 || !S_ISDIR(archiveDirInfo.st_mode)) {
            const int e = errno;
            throw Stop{"Could not prepare extraction folder " + dir +
                       ". Android error " + std::to_string(e) + ": " + strerror(e)};
        }
#endif
        iso.read(f->offset, head, 8);
        count = afs_entry_count(head);
        if (!afs_header_supported(head, tlot) || (Uint64)count * 8 + 8 > f->size) {
            throw Stop{"An archive on the disc (" + f->path + ") is damaged."};
        }
        say(std::string("[diag] AFS archive ") + f->path + " has " + std::to_string(count) + " entries; reading entries on demand.");
        Uint64 inArchive = 0;
#ifdef BT3_ANDROID
        perf_reset();
#endif
        AfsTableReader table(iso, *f, count, tlot);
        for (Uint32 i = 0; i < count; i++) {
#ifdef BT3_ANDROID
            if (i != 0 && (i % 500) == 0) perf_report(f->path, i, count, dir);
#endif
            char name[32];
            snprintf(name, sizeof(name), "%05u.bin", i);
            Uint32 entryOffset, entrySize;
            table.read(i, entryOffset, entrySize);
            if (repair) {
                const std::string out = dir + name;
                if (!file_matches_iso(out, iso, f->offset + entryOffset, entrySize)) {
                    backup_repair_file(out, data, stem + "/" + name);
                    copy_out_atomic(iso, f->offset + entryOffset, entrySize, out, buf, true);
                }
            } else {
                copy_out_atomic(iso, f->offset + entryOffset, entrySize, dir + name, buf);
            }
#ifdef BT3_ANDROID
#endif
            files++;
            inArchive += entrySize;
            progress(entrySize);
        }
#ifdef BT3_ANDROID
        perf_report(f->path, count, count, dir);
#endif
        progress(f->size > inArchive ? f->size - inArchive : 0); // the archive's table and padding
    }
#ifdef BT3_ANDROID
    // Re-scan the source directory tables instead of retaining one path string per output.
    say("@phase verifying");
    say("[diag] Verifying extracted files.");
    const Uint64 verifying = SDL_GetTicksNS();
    sVerifiedOutputCount = 0;
    verify_android_outputs(data, iso, take, repair, tlot);
    const Uint64 finished = SDL_GetTicksNS();
    char summary[160];
    snprintf(summary, sizeof(summary), "[perf] total: %llu files verified in %.1f s; extraction and verification %.1f s",
             (unsigned long long)sVerifiedOutputCount, (finished - verifying) / 1e9, (finished - started) / 1e9);
    say(summary);
#endif
#ifdef BT3_ANDROID
    say("@phase finalizing");
    if (repair && markerExists) {
        say("[diag] Existing installation marker retained after repair.");
    } else {
        const std::string markerPart = marker + ".part";
        SDL_IOStream *m = SDL_IOFromFile(markerPart.c_str(), "wb");
        if (m == NULL) {
            throw Stop{"Could not create the installation marker in " + data + ". Check available storage and permissions."};
        }
        if (!SDL_CloseIO(m)) {
            SDL_RemovePath(markerPart.c_str());
            throw Stop{"Could not finish the installation marker in " + data + "."};
        }
        if (!SDL_RenamePath(markerPart.c_str(), marker.c_str())) {
            SDL_RemovePath(markerPart.c_str());
            throw Stop{"Could not publish the installation marker in " + data + "."};
        }
    }
#else
    SDL_IOStream *m = SDL_IOFromFile(marker.c_str(), "wb");
    if (m == NULL) {
        throw Stop{"Could not create the installation marker in " + data + ". Check available storage and permissions."};
    }
    if (!SDL_CloseIO(m)) {
        throw Stop{"Could not finish the installation marker in " + data + "."};
    }
#endif
    char line[64];
    snprintf(line, sizeof(line), "@ok %d files in gamedata/", files);
    say(line);
    snprintf(line, sizeof(line), "@note 100%%, %d files", files);
    say(line);
}

void step_test(const std::string &root) {
    std::string exe = root + kGame, saves = root + "gamedata/.selftest";
    const char *args[2] = {exe.c_str(), NULL};
    step("Self-test");
    say("@note the game's demo fight, no window");
    SDL_Environment *env = SDL_CreateEnvironment(true);
    SDL_SetEnvironmentVariable(env, "BT3_DEMO", "1", true);
    SDL_SetEnvironmentVariable(env, "BT3_SETTINGS", "", true);
    SDL_SetEnvironmentVariable(env, "BT3_SAVES", saves.c_str(), true);
    SDL_SetEnvironmentVariable(env, "BT3_GS", "none", true); // no window: a release program opens one by default
    // (BT3_A11Y_LOG: the setup's own speech log, which the demo fight would start over)
    for (const char *name : {"BT3_REPLAY", "BT3_PAD_PLAY", "BT3_PAD_REC", "BT3_DATA", "BT3_A11Y_LOG"}) {
        SDL_UnsetEnvironmentVariable(env, name);
    }
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env);
    SDL_SetStringProperty(props, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, root.c_str());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    SDL_Process *proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    if (proc == NULL) {
        throw Stop{std::string("The game could not be started: ") + SDL_GetError()};
    }
    size_t size = 0;
    int code = -1;
    char *out = (char *)SDL_ReadProcess(proc, &size, &code);
    std::string text = out != NULL ? std::string(out, size) : "";
    SDL_free(out);
    SDL_DestroyProcess(proc);
    // How the game ended goes into the log too: when it never got as far as printing anything (the system refused
    // to start it, or something stopped it), the exit code is all there is to go on.
    char ended[160];
    const char *why = "";
    switch ((unsigned)code) {
    case 0xC0000135u: why = " (a DLL the program needs was not found)"; break;
    case 0xC0000018u: why = " (the program could not be loaded at its fixed address)"; break;
    case 0xC0000022u: why = " (access denied: often security software blocking the program)"; break;
    case 0xC000007Bu: why = " (a DLL of the wrong kind was loaded)"; break;
    case 0xC0000005u: why = " (crashed: bad memory access)"; break;
    case 0xC0000409u: why = " (stopped by a security check)"; break;
    default: break;
    }
    snprintf(ended, sizeof(ended), "\n[setup] the game exited with code %d (0x%08X)%s\n", code, (unsigned)code, why);
    text += ended;
    {   // a crash report the game wrote itself
        size_t n = 0;
        char *crash = (char *)SDL_LoadFile((root + "bt3_crash.txt").c_str(), &n);
        if (crash != NULL) {
            text += "[setup] bt3_crash.txt:\n" + std::string(crash, n);
            SDL_free(crash);
        }
    }
    SDL_IOStream *log = SDL_IOFromFile((root + "install.log").c_str(), "wb");
    if (log != NULL) {
        SDL_WriteIO(log, text.data(), text.size());
        SDL_CloseIO(log);
    }
    if (text.find("battle finished") == std::string::npos) {
        size_t end = text.find_last_not_of("\r\n"), begin = end == std::string::npos ? std::string::npos : text.rfind('\n', end);
        std::string last = end == std::string::npos ? "no output" : text.substr(begin == std::string::npos ? 0 : begin + 1, end - (begin == std::string::npos ? 0 : begin + 1) + 1);
        throw Stop{"The game's demo fight did not finish. Its last line was:\n" + last + "\nThe full output is in install.log."};
    }
    say("@ok the demo fight ran to its end");
}

// The European release's archive entries: the battle HUD (5 to 9, one per language: English, Spanish, German,
// French, Italian) and the menu archives (USA 448 + k is 451 + k + 31 per language).
std::vector<Uint32> eu_entries() {
    std::vector<Uint32> out;
    for (Uint32 bank = 0; bank < 5; bank++) {
        out.push_back(5 + bank);
        for (Uint32 usa = 448; usa < 479; usa++) {
            out.push_back(451 + (usa - 448) + bank * 31);
        }
    }
    // Story dialogue: 50 episodes for each of the five European languages.
    for (Uint32 entry = 656; entry < 906; entry++) out.push_back(entry);
    return out;
}

void step_eu(const std::string &root, const std::string &path) {
    Iso iso;
    std::string dir = root + "gamedata/pzs3eu1/";
    step("European languages");
    iso.open(path);
    const IsoFile *sles = iso.find("SLES_549.45"), *afs = iso.find("DATA/PZS3EU1.AFS"), *selector = iso.find("DATA/PZS3EU0.AFS");
    const IsoFile *openingAudio = iso.find("DATA/ZS3EUOP.ADX");
    if (sles == NULL || afs == NULL || selector == NULL || openingAudio == NULL) {
        throw Stop{"This is not a disc image of the European release of Budokai Tenkaichi 3 (no SLES_549.45 on it).\n"
                   "The languages come from the European release (SLES-54945); the game itself is set up from the USA one."};
    }
    Uint8 head[8];
    Uint32 count;
    iso.read(afs->offset, head, 8);
    memcpy(&count, head + 4, 4);
    if (memcmp(head, "AFS\0", 4) != 0 || count == 0 || (Uint64)count * 8 + 8 > afs->size) {
        throw Stop{"An archive on the European disc image (DATA/PZS3EU1.AFS) is damaged."};
    }
    std::vector<Uint8> buf(1 << 20);
    std::vector<Uint32> want = eu_entries();
    SDL_CreateDirectory(dir.c_str());
    int done = 0;
    AfsTableReader table(iso, *afs, count);
    for (Uint32 e : want) {
        char name[32], line[64];
        Uint32 entryOffset, entrySize;
        if (e >= count) {
            throw Stop{"An archive on the European disc image (DATA/PZS3EU1.AFS) is damaged or not the European release's."};
        }
        table.read(e, entryOffset, entrySize);
        snprintf(name, sizeof(name), "%05u", e);
#ifdef BT3_ANDROID
        copy_out_atomic(iso, afs->offset + entryOffset, entrySize, dir + name + ".bin", buf);
#else
        copy_out(iso, afs->offset + entryOffset, entrySize, dir + name + ".part", buf);
        if (!SDL_RenamePath((dir + name + ".part").c_str(), (dir + name + ".bin").c_str())) {
            throw Stop{"Could not write " + dir + name + ".bin."};
        }
#endif
        snprintf(line, sizeof(line), "@note %d of %d", ++done, (int)want.size());
        say(line);
        check_cancel();
    }
    iso.read(selector->offset, head, 8);
    memcpy(&count, head + 4, 4);
    if (memcmp(head, "AFS\0", 4) != 0 || count < 2 || selector->size < 24) {
        throw Stop{"The language selector archive on the European disc image (DATA/PZS3EU0.AFS) is damaged."};
    }
    Uint32 selectorEntry[2];
    iso.read(selector->offset + 16, selectorEntry, sizeof(selectorEntry));
    if (selectorEntry[1] == 0 || selectorEntry[1] > (1u << 20) ||
        (Uint64)selectorEntry[0] + selectorEntry[1] > selector->size) {
        throw Stop{"The language selector archive on the European disc image (DATA/PZS3EU0.AFS) is damaged."};
    }
    std::string selectorDir = root + "gamedata/pzs3eu0/";
    SDL_CreateDirectory(selectorDir.c_str());
#ifdef BT3_ANDROID
    copy_out_atomic(iso, selector->offset + selectorEntry[0], selectorEntry[1], selectorDir + "00001.bin", buf);
#else
    copy_out(iso, selector->offset + selectorEntry[0], selectorEntry[1], selectorDir + "00001.part", buf);
    if (!SDL_RenamePath((selectorDir + "00001.part").c_str(), (selectorDir + "00001.bin").c_str())) {
        throw Stop{"Could not write " + selectorDir + "00001.bin."};
    }
#endif
    std::string movieDir = root + "gamedata/disc/DATA/";
    SDL_CreateDirectory((root + "gamedata/disc/").c_str());
    SDL_CreateDirectory(movieDir.c_str());
    Uint8 magic[2];
    if (openingAudio->size < 2 || openingAudio->size > (16u << 20)) {
        throw Stop{"The European opening soundtrack has an invalid size."};
    }
    iso.read(openingAudio->offset, magic, sizeof(magic));
    if (magic[0] != 0x80 || magic[1] != 0) {
        throw Stop{"The European opening soundtrack has an invalid header."};
    }
    std::string dest = movieDir + "ZS3EUOP.ADX";
#ifdef BT3_ANDROID
    copy_out_atomic(iso, openingAudio->offset, openingAudio->size, dest, buf);
#else
    copy_out(iso, openingAudio->offset, openingAudio->size, dest + ".part", buf);
    if (!SDL_RenamePath((dest + ".part").c_str(), dest.c_str())) {
        throw Stop{"Could not write " + dest + "."};
    }
#endif
    say("@ok European languages and opening soundtrack: the game makes the languages at its next start");
}

void work(std::string root, std::string path, std::string eu, std::string installName,
          bool flexible, bool tlot, bool repair) {
    try {
        if (repair && flexible) {
            throw Stop{"ISO repair requires strict original-disc checksum validation."};
        }
        say("[diag] Installer worker started.");
        sStep = 0;
#ifdef BT3_ANDROID
        sSteps = (path.empty() ? 0 : 2) + (eu.empty() ? 0 : 1); /* (no self-test: the game cannot be run beside the app) */
#else
        sSteps = (path.empty() ? 0 : 3) + (eu.empty() ? 0 : 1);
#endif
        if (!path.empty()) {
            Iso iso;
            const char *mode = tlot ? "TLOT" : (flexible ? "flexible" : "strict");
            say(std::string("[diag] ISO identification mode: ") + mode);
            step_disc(iso, path, flexible, tlot);
            check_cancel();
            step_data(iso, root, installName, repair, tlot);
            check_cancel();
        }
        if (!eu.empty()) {
            step_eu(root, eu);
            check_cancel();
        }
#ifndef BT3_ANDROID
        if (!path.empty()) {
            step_test(root);
        }
#endif
        say("@done " + root + kGame);
    } catch (const Stop &s) {
        std::string why = s.why;
        for (size_t i = 0; (i = why.find('\n', i)) != std::string::npos;) {
            why.replace(i, 1, "\\n");
        }
        say("@fail");
        say("@stopped " + why);
    } catch (const std::exception &e) {
        say(std::string("[diag] C++ exception: ") + e.what());
        say("@fail");
        say(std::string("@stopped Unexpected native exception: ") + e.what());
    } catch (...) {
        say("[diag] Unknown native exception.");
        say("@fail");
        say("@stopped Unknown native exception.");
    }
    say("[diag] Installer worker finished.");
    sRunning = false;
}

} // namespace

void Native_SetDiagnosticPath(const std::string &path) {
    std::lock_guard<std::mutex> lock(sLock);
    sDiagnosticPath = path;
}

bool Native_Start(const std::string &root, const std::string &iso, const std::string &eu,
                   const std::string &installName, bool flexible, bool tlot, bool repair) {
    try {
        std::lock_guard<std::mutex> lifecycle(sThreadLock);
        if (sThread.joinable()) {
            try {
                sThread.join();
            } catch (...) {
                // Do not change the running state when the previous worker could not be joined.
                return false;
            }
        }
        {
            std::lock_guard<std::mutex> lock(sLock);
            sLines.clear();
        }
        sCancel = false;
        sRunning = true;
        try {
            sThread = std::thread(work, root, iso, eu, installName, flexible, tlot, repair);
        } catch (...) {
            sCancel = true;
            sRunning = false;
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool Native_Poll(std::string &line) {
    std::lock_guard<std::mutex> lock(sLock);
    if (sLines.empty()) {
        return false;
    }
    line = sLines.front();
    sLines.erase(sLines.begin());
    return true;
}

bool Native_Running() { return sRunning; }

void Native_Cancel() { sCancel = true; }

bool Native_Join() {
    try {
        std::lock_guard<std::mutex> lifecycle(sThreadLock);
        sCancel = true;
        if (sThread.joinable()) {
            try {
                sThread.join();
            } catch (...) {
                return false;
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool Native_Installed(const std::string &root, const std::string &installName) {
    std::string data = root + "gamedata/" + (installName.empty() ? "" : installName + "/");
#ifdef BT3_ANDROID
    return regular_file_exists(data + ".installed");
#else
    SDL_PathInfo info;
    return SDL_GetPathInfo((data + ".installed").c_str(), &info);
#endif
}

bool Native_EuInstalled(const std::string &root) {
#ifdef BT3_ANDROID
    if (!regular_file_exists(root + "gamedata/pzs3eu0/00001.bin")) return false;
    if (!regular_file_exists(root + "gamedata/disc/DATA/ZS3EUOP.ADX")) return false;
#else
    SDL_PathInfo info;
    if (!SDL_GetPathInfo((root + "gamedata/pzs3eu0/00001.bin").c_str(), &info)) return false;
    if (!SDL_GetPathInfo((root + "gamedata/disc/DATA/ZS3EUOP.ADX").c_str(), &info)) return false;
#endif
    for (Uint32 e : eu_entries()) {
        char name[48];
        snprintf(name, sizeof(name), "gamedata/pzs3eu1/%05u.bin", e);
#ifdef BT3_ANDROID
        if (!regular_file_exists(root + name)) return false;
#else
        if (!SDL_GetPathInfo((root + name).c_str(), &info)) return false;
#endif
    }
    return true;
}
