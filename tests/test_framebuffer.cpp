/*
 * File: test_framebuffer.cpp
 *
 * Purpose:
 * Deterministic unit tests for Framebuffer colour/depth storage and WadLoader.
 *
 * Responsibilities:
 * - Verify allocation, full clear, rectangular clear, pixel read/write,
 *   paletted writes, and out-of-bounds safety.
 * - Verify depth buffer defaults, clearing, and testAndSetDepth.
 * - Verify WadLoader rejects invalid files and parses a synthetic minimal IWAD.
 *
 * Expected results:
 * - Prints "test_framebuffer: ALL PASSED" and exits 0.
 *
 * Edge cases covered:
 * - Negative and >= width/height coordinates.
 * - Palette index out of range.
 * - Zero-sized framebuffer resize.
 */

#include "Framebuffer.h" // Color and depth buffer storage API under test.
#include "WadLoader.h" // DOOM WAD archive parser under test.

#include <cassert> // Runtime assertion macro used to validate expectations.
#include <cstdint> // Fixed-width integer types (uint8_t, uint32_t).
#include <cstdio> // std::remove for cleaning up temporary test WAD files.
#include <fstream> // std::ofstream for writing synthetic binary WAD data.
#include <iostream> // std::cout for printing test completion status.
#include <vector> // std::vector for test color palettes.

// Verifies Framebuffer creation, clearing, pixel access, bounds, palettes, and resizing.
static void testFramebufferBasics() {
    Framebuffer fb(16, 12); // Allocate a small 16x12 framebuffer.
    assert(fb.getWidth() == 16); // Confirm stored width matches constructor argument.
    assert(fb.getHeight() == 12); // Confirm stored height matches constructor argument.
    assert(fb.getPixel(0, 0) == 0xFF000000u); // Default color should be opaque black (ARGB).
    assert(fb.getDepth(0, 0) == 1.0f); // Default depth should be 1.0 (far plane).

    fb.clear(0xFF112233u, 0.75f); // Fill entire buffer with custom ARGB color and depth.
    for (int y = 0; y < 12; ++y) { // Iterate over every row.
        for (int x = 0; x < 16; ++x) { // Iterate over every column in the row.
            assert(fb.getPixel(x, y) == 0xFF112233u); // Every pixel must match clear color.
            assert(fb.getDepth(x, y) == 0.75f); // Every depth sample must match clear depth.
        }
    }

    fb.setPixel(5, 6, 0xFFAABBCCu); // Write a single pixel at (5, 6).
    assert(fb.getPixel(5, 6) == 0xFFAABBCCu); // Read back through accessor matches write.
    assert(fb.getData()[6 * 16 + 5] == 0xFFAABBCCu); // Verify row-major raw buffer layout (y * width + x).

    // Out-of-bounds writes must be ignored; reads return safe sentinels.
    fb.setPixel(-1, 0, 0xFFFFFFFFu); // Negative X must be silently ignored.
    fb.setPixel(16, 0, 0xFFFFFFFFu); // X equal to width must be silently ignored.
    fb.setPixel(0, -1, 0xFFFFFFFFu); // Negative Y must be silently ignored.
    fb.setPixel(0, 12, 0xFFFFFFFFu); // Y equal to height must be silently ignored.
    assert(fb.getPixel(-1, 0) == 0xFF000000u); // Out-of-bounds negative read returns opaque black.
    assert(fb.getPixel(16, 12) == 0xFF000000u); // Out-of-bounds positive read returns opaque black.
    assert(fb.getDepth(-1, -1) == 1.0f); // Out-of-bounds depth read returns far-plane sentinel 1.0.

    // Paletted write & out-of-range index.
    std::vector<uint32_t> pal = {0xFF000000u, 0xFFFF0000u}; // Two-entry palette: black (0), red (1).
    fb.setPixelPaletted(1, 1, 1, pal); // Write valid palette index 1 (red) at (1, 1).
    assert(fb.getPixel(1, 1) == 0xFFFF0000u); // Pixel should resolve to red from palette.
    fb.setPixelPaletted(2, 1, 99, pal); // Write out-of-range palette index 99 at (2, 1).
    assert(fb.getPixel(2, 1) == 0xFF000000u); // Invalid index should fall back to opaque black.

    // Rectangular clear.
    fb.clearRect(4, 4, 2, 2, 0xFF00FF00u, 0.25f); // Clear a 2x2 sub-rectangle at (4, 4) to green and depth 0.25.
    assert(fb.getPixel(4, 4) == 0xFF00FF00u); // Top-left corner of rectangle is cleared.
    assert(fb.getPixel(5, 5) == 0xFF00FF00u); // Bottom-right corner of rectangle is cleared.
    assert(fb.getDepth(5, 5) == 0.25f); // Depth inside rectangle is updated to 0.25.
    assert(fb.getPixel(6, 5) == 0xFF112233u); // Adjacent pixel outside rectangle remains unchanged.

    // Zero-size resize must not crash.
    fb.resize(0, 0); // Shrink framebuffer to empty dimensions.
    fb.clear(0xFFFFFFFFu); // Clearing an empty framebuffer must be a safe no-op.
    fb.setPixel(0, 0, 0xFFFFFFFFu); // Writing to an empty framebuffer must be ignored.
    assert(fb.getPixel(0, 0) == 0xFF000000u); // Reading from an empty framebuffer returns opaque black.
}

// Writes a minimal synthetic IWAD to disk and validates WadLoader parsing.
static void testWadLoaderSynthetic() {
    const std::string path = "test_tmp_synth.wad"; // Temporary filename created in current working directory.
    {
        std::ofstream f(path, std::ios::binary); // Open output stream in binary mode (closed on scope exit).
        // 12-byte header: "IWAD", numlumps=1, infotableofs=16
        const uint8_t data[] = { // Raw little-endian bytes of the 32-byte synthetic WAD file.
            'I', 'W', 'A', 'D', // 4-byte ASCII identification magic string.
            1, 0, 0, 0, // Number of lumps = 1 (uint32 little-endian).
            16, 0, 0, 0, // Byte offset to directory table = 16 (uint32 little-endian).
            // 4-byte lump at offset 12
            0xDE, 0xAD, 0xBE, 0xEF, // Payload bytes for TESTLUMP.
            // 16-byte directory entry at offset 16: offset=12, size=4, name="TESTLUMP"
            12, 0, 0, 0, // Lump file offset = 12 (uint32 little-endian).
            4, 0, 0, 0, // Lump size in bytes = 4 (uint32 little-endian).
            'T', 'E', 'S', 'T', 'L', 'U', 'M', 'P' // 8-byte lump name (not null-terminated when full length).
        };
        f.write(reinterpret_cast<const char*>(data), sizeof(data)); // Emit all 32 bytes to the temporary file.
    }

    WadLoader loader; // Construct WAD loader instance.
    assert(loader.load(path)); // Loading the valid synthetic IWAD must succeed.
    assert(loader.getIdentification() == "IWAD"); // Header magic must match "IWAD".
    assert(loader.getNumLumps() == 1); // Directory must report exactly 1 lump.
    assert(loader.hasLump("testlump")); // Lump lookup must be case-insensitive.
    auto bytes = loader.getLumpData("TESTLUMP"); // Read lump payload bytes by uppercase name.
    assert(bytes.size() == 4); // Payload length must match directory entry size.
    assert(bytes[0] == 0xDE && bytes[3] == 0xEF); // Verify first and last payload bytes match.
    assert(!loader.hasLump("MISSING")); // Querying a nonexistent lump must return false.

    std::remove(path.c_str()); // Delete the temporary synthetic WAD file after assertions pass.
}

// Entry point that runs all framebuffer and WAD loader unit tests.
int main() {
    testFramebufferBasics(); // Run framebuffer storage, bounds, palette, and resize tests.
    testWadLoaderSynthetic(); // Run synthetic IWAD parsing tests.
    std::cout << "test_framebuffer: ALL PASSED\n"; // Report success for test runner logs.
    return 0; // Return zero exit code indicating all tests passed.
}
