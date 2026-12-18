/*
 * File: WadLoader.cpp
 *
 * Purpose:
 * Implements binary parsing for standard DOOM IWAD and PWAD files.
 *
 * Responsibilities:
 * - Validate WAD magic ("IWAD" or "PWAD"), lump count, and directory bounds.
 * - Read all 16-byte directory entries into m_lumps and index them by name.
 * - Fetch lump bytes safely on demand from disk.
 * - Convert the first 256 RGB triplets of PLAYPAL into ARGB8888 uint32_t values.
 *
 * Interfaces and dependencies:
 * - Implements WadLoader declared in include/WadLoader.h.
 *
 * Implementation work belonging here:
 * - Little-endian binary decoding and bounds validation.
 *
 * Work belonging elsewhere:
 * - Composite wall texture patching and sprite column decoding for live DOOM
 *   gameplay are handled via DoomBridge.
 *
 * Invariants:
 * - WAD header is 12 bytes: [4-byte ident][uint32 numlumps][uint32 infotableofs].
 * - Each directory entry is 16 bytes: [uint32 filepos][uint32 size][char[8] name].
 * - When duplicate lump names exist (e.g. map markers THINGS/LINEDEFS), the
 *   ordered m_lumps vector preserves all occurrences while m_nameIndex maps to
 *   the last entry (standard WAD override semantics).
 */

#include "WadLoader.h"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>

namespace {

inline uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace

std::string WadLoader::normalizeName(const std::string& raw) {
    std::string out;
    out.reserve(8);
    for (char ch : raw) {
        if (ch == '\0') break;
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        if (out.size() == 8) break;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

bool WadLoader::load(const std::string& path) {
    m_path = path;
    m_ident.clear();
    m_numLumps = 0;
    m_lumps.clear();
    m_nameIndex.clear();

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        std::cerr << "WadLoader: could not open WAD file: " << path << "\n";
        return false;
    }

    const std::streamoff fileSize = file.tellg();
    if (fileSize < 12) {
        std::cerr << "WadLoader: file too small to be a valid WAD: " << path << "\n";
        return false;
    }

    file.seekg(0, std::ios::beg);
    uint8_t header[12]{};
    if (!file.read(reinterpret_cast<char*>(header), 12)) {
        std::cerr << "WadLoader: failed to read WAD header.\n";
        return false;
    }

    m_ident.assign(reinterpret_cast<const char*>(header), 4);
    if (m_ident != "IWAD" && m_ident != "PWAD") {
        std::cerr << "WadLoader: invalid WAD signature '" << m_ident << "'.\n";
        return false;
    }

    const uint32_t numLumps = readU32LE(header + 4);
    const uint32_t dirOffset = readU32LE(header + 8);
    const uint64_t dirBytes = static_cast<uint64_t>(numLumps) * 16ULL;

    if (static_cast<uint64_t>(dirOffset) + dirBytes > static_cast<uint64_t>(fileSize)) {
        std::cerr << "WadLoader: directory extends past end of file.\n";
        return false;
    }

    file.seekg(static_cast<std::streamoff>(dirOffset), std::ios::beg);
    std::vector<uint8_t> dirBuf(static_cast<size_t>(dirBytes));
    if (dirBytes > 0 && !file.read(reinterpret_cast<char*>(dirBuf.data()), static_cast<std::streamsize>(dirBytes))) {
        std::cerr << "WadLoader: failed to read WAD directory.\n";
        return false;
    }

    m_numLumps = numLumps;
    m_lumps.reserve(numLumps);

    for (uint32_t i = 0; i < numLumps; ++i) {
        const uint8_t* entry = dirBuf.data() + static_cast<size_t>(i) * 16;
        const uint32_t offset = readU32LE(entry);
        const uint32_t size = readU32LE(entry + 4);

        char rawName[9]{};
        for (int n = 0; n < 8; ++n) {
            rawName[n] = static_cast<char>(entry[8 + n]);
        }

        if (size > 0 && static_cast<uint64_t>(offset) + static_cast<uint64_t>(size) > static_cast<uint64_t>(fileSize)) {
            continue;
        }

        WadLump lump{offset, size, normalizeName(rawName)};
        const size_t idx = m_lumps.size();
        m_lumps.push_back(lump);
        if (!lump.name.empty()) {
            m_nameIndex[lump.name] = idx;
        }
    }

    return !m_lumps.empty() || numLumps == 0;
}

bool WadLoader::hasLump(const std::string& name) const {
    return m_nameIndex.find(normalizeName(name)) != m_nameIndex.end();
}

std::vector<uint8_t> WadLoader::getLumpData(const std::string& name) const {
    auto it = m_nameIndex.find(normalizeName(name));
    if (it == m_nameIndex.end()) return {};

    const WadLump& lump = m_lumps[it->second];
    if (lump.size == 0) return {};

    std::ifstream file(m_path, std::ios::binary);
    if (!file) return {};

    file.seekg(static_cast<std::streamoff>(lump.offset), std::ios::beg);
    std::vector<uint8_t> data(lump.size);
    if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(lump.size))) {
        return {};
    }
    return data;
}

std::vector<uint32_t> WadLoader::loadPalette(const std::string& paletteLumpName) const {
    std::vector<uint8_t> raw = getLumpData(paletteLumpName);
    if (raw.size() < 256 * 3) return {};

    std::vector<uint32_t> palette(256, 0xFF000000u);
    for (size_t i = 0; i < 256; ++i) {
        const uint8_t r = raw[i * 3 + 0];
        const uint8_t g = raw[i * 3 + 1];
        const uint8_t b = raw[i * 3 + 2];
        palette[i] = 0xFF000000u |
                     (static_cast<uint32_t>(r) << 16) |
                     (static_cast<uint32_t>(g) << 8) |
                     static_cast<uint32_t>(b);
    }
    return palette;
}
