// map_inflate - small zlib (RFC 1950/1951) decoder, no dynamic memory, ~1.5 KB of stack.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace bhlmap {

// Decompresses a zlib stream from src into dst.
// Returns true on success; *outLen = number of bytes written.
bool inflateZlib(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstCap, size_t* outLen);

}  // namespace bhlmap
