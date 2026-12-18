/*
 * File: Texture.cpp
 *
 * Purpose:
 * Implements CPU-side texture storage and nearest-neighbor sampling for
 * WadFlat, IndexedTexture, and RgbaTexture.
 *
 * Responsibilities:
 * - Wrap or clamp normalized UV coordinates safely (including negative UVs).
 * - Resolve indexed texels with optional transparency masks.
 * - Resolve direct ARGB8888 texels.
 *
 * Interfaces and dependencies:
 * - Implements classes declared in include/Texture.h.
 *
 * Implementation work belonging here:
 * - Coordinate wrapping/clamping and bounds-safe texel fetches.
 *
 * Work belonging elsewhere:
 * - Palette lighting/shading belongs in Shader.cpp.
 *
 * Invariants:
 * - Power-of-two textures use bitmasking for fast wrapping; non-power-of-two
 *   textures (e.g. DOOM's 72- or 96-pixel-tall walls/sprites) use positive
 *   integer modulo.
 */

#include "Texture.h" // Declares WadFlat, IndexedTexture, and RgbaTexture.
#include <algorithm> // Provides std::clamp and std::max.
#include <cmath> // Provides std::floor for consistent negative-UV conversion.
#include <cstddef> // Provides size_t and std::ptrdiff_t for buffer indexing.

namespace { // File-local UV addressing helper functions.

// Wrap a normalized texture coordinate into the integer range [0, size - 1].
inline int wrapCoord(float coord, int size, bool pow2, int mask) {
    int i = static_cast<int>(std::floor(coord * static_cast<float>(size))); // Convert UV to integer texel index using floor.
    if (pow2) { // Fast path when dimension is a power of two.
        return i & mask; // Bitmask works for both positive and negative two's-complement indices.
    }
    i %= size; // Reduce modulo size for non-power-of-two dimensions (may be negative).
    if (i < 0) i += size; // Shift negative remainders into [0, size - 1].
    return i; // Return the wrapped texel coordinate.
}

// Clamp a normalized texture coordinate into the integer range [0, size - 1].
inline int clampCoord(float coord, int size) {
    int i = static_cast<int>(std::floor(coord * static_cast<float>(size))); // Convert UV to integer texel index using floor.
    if (i < 0) return 0; // Clamp indices below the lower edge to 0.
    if (i >= size) return size - 1; // Clamp indices past the upper edge to size - 1.
    return i; // Return the clamped texel coordinate.
}

} // namespace

// Copy raw palette-indexed flat bytes (e.g. DOOM 64x64 floor/ceiling textures) into storage.
bool WadFlat::loadFromWad(const std::vector<uint8_t>& rawData, int width, int height) {
    if (width <= 0 || height <= 0) return false; // Reject non-positive texture dimensions.
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height); // Compute required byte count.
    if (rawData.size() < needed) return false; // Fail if source lump does not contain enough texels.
    m_width = width; // Record flat width.
    m_height = height; // Record flat height.
    m_data.assign(rawData.begin(), rawData.begin() + static_cast<std::ptrdiff_t>(needed)); // Copy exact texel slice into internal storage.
    return true; // Report successful load.
}

// Sample the flat using wrapped normalized UVs and resolve the index through the given palette.
uint32_t WadFlat::samplePaletted(float u, float v, const std::vector<uint32_t>& palette) const {
    if (m_data.empty() || m_width <= 0 || m_height <= 0 || palette.empty()) return 0; // Return transparent black if uninitialized.

    u = u - std::floor(u); // Wrap U to fractional range [0, 1).
    v = v - std::floor(v); // Wrap V to fractional range [0, 1).

    int x = std::clamp(static_cast<int>(u * m_width), 0, m_width - 1); // Convert wrapped U to clamped texel X (guards against float rounding to 1.0).
    int y = std::clamp(static_cast<int>(v * m_height), 0, m_height - 1); // Convert wrapped V to clamped texel Y.

    uint8_t index = m_data[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Read palette index at (x, y).
    if (index >= palette.size()) return 0; // Return 0 if the palette index is out of bounds.
    return palette[index]; // Return the resolved ARGB8888 colour.
}

// Upload palette-indexed texels and an optional per-texel opacity mask (1 = opaque, 0 = transparent).
void IndexedTexture::setData(int width, int height, std::vector<uint8_t> indices,
                             std::vector<uint8_t> opaqueMask) {
    if (width <= 0 || height <= 0) { // Reset to an empty texture when dimensions are invalid.
        m_width = m_height = 0; // Clear dimensions.
        m_data.clear(); // Release index buffer.
        m_opaque.clear(); // Release opacity mask buffer.
        m_pow2W = m_pow2H = false; // Clear power-of-two flags.
        m_maskW = m_maskH = 0; // Clear wrap bitmasks.
        return; // Exit early.
    }
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height); // Compute expected texel count.
    m_width = width; // Store texture width.
    m_height = height; // Store texture height.
    m_data = std::move(indices); // Take ownership of caller's index buffer without copying.
    if (m_data.size() < needed) { // Pad undersized buffers with index 0 to keep sampling safe.
        m_data.resize(needed, 0); // Resize and zero-fill missing texels.
    }
    if (opaqueMask.size() == needed) { // Keep opacity mask only when its size matches the texture exactly.
        m_opaque = std::move(opaqueMask); // Take ownership of the mask.
    } else { // Otherwise treat the entire texture as fully opaque.
        m_opaque.clear(); // Discard mismatched or empty mask.
    }
    m_pow2W = (width & (width - 1)) == 0; // Check if width is a power of two (width > 0 here).
    m_pow2H = (height & (height - 1)) == 0; // Check if height is a power of two (height > 0 here).
    m_maskW = width - 1; // Precompute wrap mask for width.
    m_maskH = height - 1; // Precompute wrap mask for height.
}

// Sample a palette index at (u, v); returns false if empty or masked transparent.
bool IndexedTexture::sampleIndexed(float u, float v, uint8_t& outIndex, bool wrap) const {
    if (m_width <= 0 || m_height <= 0 || m_data.empty()) return false; // Reject sampling from an empty texture.
    int x = wrap ? wrapCoord(u, m_width, m_pow2W, m_maskW) : clampCoord(u, m_width); // Resolve texel X coordinate.
    int y = wrap ? wrapCoord(v, m_height, m_pow2H, m_maskH) : clampCoord(v, m_height); // Resolve texel Y coordinate.
    size_t idx = static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x); // Compute linear row-major texel offset.
    if (!m_opaque.empty() && m_opaque[idx] == 0) { // Check optional transparency mask.
        return false; // Signal transparent texel to caller.
    }
    outIndex = m_data[idx]; // Output the fetched palette index.
    return true; // Signal opaque texel hit.
}

// Sample the indexed texture as opaque grayscale ARGB8888 (or 0 if transparent/empty).
uint32_t IndexedTexture::sample(float u, float v) const {
    uint8_t idx = 0; // Holds the sampled palette index.
    if (!sampleIndexed(u, v, idx, true)) return 0; // Return 0 if texel is transparent or texture is empty.
    return 0xFF000000u | (static_cast<uint32_t>(idx) << 16) | // Pack full alpha and index into red channel.
           (static_cast<uint32_t>(idx) << 8) | static_cast<uint32_t>(idx); // Replicate index into green and blue channels.
}

// Construct an RgbaTexture filled with opaque black, clamping negative dimensions to 0.
RgbaTexture::RgbaTexture(int width, int height)
    : m_width(std::max(0, width)), // Clamp negative width to 0.
      m_height(std::max(0, height)), // Clamp negative height to 0.
      m_pixels(static_cast<size_t>(m_width) * static_cast<size_t>(m_height), 0xFF000000u) {} // Allocate opaque black ARGB8888 texels.

// Replace texture contents by taking ownership of a vector of ARGB8888 pixels.
void RgbaTexture::setData(int width, int height, std::vector<uint32_t> pixels) {
    if (width <= 0 || height <= 0) { // Clear texture on invalid dimensions.
        m_width = m_height = 0; // Reset dimensions.
        m_pixels.clear(); // Release pixel storage.
        return; // Exit early.
    }
    m_width = width; // Store new width.
    m_height = height; // Store new height.
    m_pixels = std::move(pixels); // Move pixel data into internal buffer.
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height); // Compute required pixel count.
    if (m_pixels.size() < needed) { // Pad undersized input with opaque black.
        m_pixels.resize(needed, 0xFF000000u); // Resize and fill missing texels.
    }
}

// Replace texture contents by copying from a raw ARGB8888 pixel pointer.
void RgbaTexture::setDataCopy(int width, int height, const uint32_t* pixels) {
    if (width <= 0 || height <= 0 || !pixels) { // Clear texture on invalid dimensions or null source pointer.
        m_width = m_height = 0; // Reset dimensions.
        m_pixels.clear(); // Release pixel storage.
        return; // Exit early.
    }
    const size_t needed = static_cast<size_t>(width) * static_cast<size_t>(height); // Compute number of uint32_t pixels to copy.
    m_width = width; // Store new width.
    m_height = height; // Store new height.
    m_pixels.assign(pixels, pixels + needed); // Copy pixel range into internal vector.
}

// Sample an ARGB8888 texel at (u, v) using nearest-neighbor wrapping or clamping.
uint32_t RgbaTexture::sample(float u, float v, bool wrap) const {
    if (m_width <= 0 || m_height <= 0 || m_pixels.empty()) return 0; // Return 0 if texture is empty.
    const bool pow2W = (m_width & (m_width - 1)) == 0; // Determine whether width is a power of two.
    const bool pow2H = (m_height & (m_height - 1)) == 0; // Determine whether height is a power of two.
    int x = wrap ? wrapCoord(u, m_width, pow2W, m_width - 1) : clampCoord(u, m_width); // Resolve texel X coordinate.
    int y = wrap ? wrapCoord(v, m_height, pow2H, m_height - 1) : clampCoord(v, m_height); // Resolve texel Y coordinate.
    return m_pixels[static_cast<size_t>(y) * static_cast<size_t>(m_width) + static_cast<size_t>(x)]; // Return fetched ARGB8888 texel.
}
