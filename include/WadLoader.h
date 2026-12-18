/*
 * File: WadLoader.h
 *
 * Purpose:
 * Parses DOOM IWAD/PWAD archive files to inspect directory entries and read
 * raw lump bytes (palettes, flats, textures, patches).
 *
 * Responsibilities:
 * - Parse the 12-byte WAD header (identification, numlumps, infotableofs).
 * - Parse the 16-byte directory entries (filepos, size, 8-byte lump name).
 * - Return raw lump bytes by name (case-insensitive, up to 8 characters).
 * - Decode a 256-entry ARGB8888 palette from a PLAYPAL lump.
 *
 * Interfaces and dependencies:
 * - Depends only on standard C++ headers.
 * - Independent of SDL2 and doomgeneric.
 *
 * Implementation work belonging here:
 * - Public interface and WadLump metadata struct; parsing lives in
 *   src/gpu/WadLoader.cpp.
 *
 * Work belonging elsewhere:
 * - Texture sampling belongs in Texture; live DOOM world extraction belongs
 *   in DoomBridge.
 *
 * Invariants:
 * - All lump names are normalized to uppercase with trailing NUL/spaces
 *   stripped.
 * - Invalid offsets or sizes exceeding file size are rejected cleanly.
 */

// Ensure this header is only included once per translation unit.
#pragma once

// Fixed-width integer types (uint8_t, uint32_t).
#include <cstdint>
// Strings for file paths, WAD identification, and lump names.
#include <string>
// Hash map for fast name-to-directory-index lookups.
#include <unordered_map>
// Contiguous buffers for lump directory entries and raw bytes.
#include <vector>

// Metadata describing a single directory entry inside a DOOM WAD archive.
struct WadLump {
    // Byte offset from the start of the WAD file to this lump's data.
    uint32_t offset = 0;
    // Length of this lump's payload in bytes.
    uint32_t size = 0;
    // Normalized uppercase lump name (up to 8 characters).
    std::string name;
}; // struct WadLump

// Reader and directory index for DOOM IWAD and PWAD archive files.
class WadLoader {
// Public WAD loading, lookup, and palette decoding API.
public:
    // Open the WAD file at path and parse its 12-byte header and lump directory.
    bool load(const std::string& path);

    // Return true if a lump matching name (case-insensitive) exists in the directory.
    bool hasLump(const std::string& name) const;
    // Read and return the raw bytes for the named lump (empty vector if missing/invalid).
    std::vector<uint8_t> getLumpData(const std::string& name) const;
    // Decode the first 256-colour palette from paletteLumpName into ARGB8888 entries.
    std::vector<uint32_t> loadPalette(const std::string& paletteLumpName = "PLAYPAL") const;

    // Return the 4-character WAD identification header (e.g. "IWAD" or "PWAD").
    const std::string& getIdentification() const { return m_ident; }
    // Return the total number of directory entries declared by the WAD header.
    uint32_t getNumLumps() const { return m_numLumps; }
    // Return the full parsed list of WAD directory entries.
    const std::vector<WadLump>& getLumps() const { return m_lumps; }

// Internal helper and parsed archive metadata.
private:
    // Normalize a lump name to uppercase and strip trailing NUL bytes and spaces.
    static std::string normalizeName(const std::string& raw);

    // Filesystem path of the currently loaded WAD archive.
    std::string m_path;
    // 4-byte ASCII magic string read from the WAD header.
    std::string m_ident;
    // Number of lumps in the loaded WAD directory.
    uint32_t m_numLumps = 0;
    // Ordered list of parsed directory entries matching the file's info table.
    std::vector<WadLump> m_lumps;
    // Maps normalized lump names to their index in m_lumps for O(1) lookup.
    std::unordered_map<std::string, size_t> m_nameIndex;
}; // class WadLoader
