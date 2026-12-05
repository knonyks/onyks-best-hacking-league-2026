// Inflate based on the structure of zlib's "puff" reference decoder.
#include "map_inflate.h"

#include <string.h>

namespace bhlmap {
namespace {

const int MAXBITS = 15;

struct Huffman {
  int16_t count[MAXBITS + 1];
  int16_t symbol[288];
};

struct State {
  const uint8_t* src;
  size_t srcLen;
  size_t pos;
  uint32_t bitBuf;
  int bitCnt;
  uint8_t* dst;
  size_t dstCap;
  size_t out;
  bool err;
};

const uint16_t LEN_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                               31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
const uint8_t LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                               2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const uint16_t DIST_BASE[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const uint8_t DIST_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

int bits(State& s, int need) {
  uint32_t val = s.bitBuf;
  while (s.bitCnt < need) {
    if (s.pos >= s.srcLen) {
      s.err = true;
      return 0;
    }
    val |= (uint32_t)s.src[s.pos++] << s.bitCnt;
    s.bitCnt += 8;
  }
  s.bitBuf = val >> need;
  s.bitCnt -= need;
  return (int)(val & ((1UL << need) - 1));
}

int decode(State& s, const Huffman& h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= MAXBITS; len++) {
    code |= bits(s, 1);
    if (s.err) return -1;
    int count = h.count[len];
    if (code - count < first) return h.symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  s.err = true;
  return -1;
}

// Builds the decoding table; returns false for an invalid (over-subscribed) set of lengths.
bool build(Huffman& h, const uint8_t* length, int n) {
  int16_t offs[MAXBITS + 1];
  memset(h.count, 0, sizeof(h.count));
  for (int i = 0; i < n; i++) h.count[length[i]]++;
  if (h.count[0] == n) return true;  // no codes - allowed (e.g. no distance codes)
  int left = 1;
  for (int len = 1; len <= MAXBITS; len++) {
    left <<= 1;
    left -= h.count[len];
    if (left < 0) return false;
  }
  offs[1] = 0;
  for (int len = 1; len < MAXBITS; len++) offs[len + 1] = offs[len] + h.count[len];
  for (int i = 0; i < n; i++)
    if (length[i] != 0) h.symbol[offs[length[i]]++] = (int16_t)i;
  return true;
}

bool stored(State& s) {
  s.bitBuf = 0;
  s.bitCnt = 0;  // skip to the byte boundary
  if (s.pos + 4 > s.srcLen) return false;
  unsigned len = s.src[s.pos] | (s.src[s.pos + 1] << 8);
  unsigned nlen = s.src[s.pos + 2] | (s.src[s.pos + 3] << 8);
  s.pos += 4;
  if (len != (~nlen & 0xffff)) return false;
  if (s.pos + len > s.srcLen || s.out + len > s.dstCap) return false;
  memcpy(s.dst + s.out, s.src + s.pos, len);
  s.pos += len;
  s.out += len;
  return true;
}

bool codes(State& s, const Huffman& lit, const Huffman& dist) {
  for (;;) {
    int sym = decode(s, lit);
    if (sym < 0) return false;
    if (sym < 256) {
      if (s.out >= s.dstCap) return false;
      s.dst[s.out++] = (uint8_t)sym;
    } else if (sym == 256) {
      return true;
    } else {
      sym -= 257;
      if (sym >= 29) return false;
      int len = LEN_BASE[sym] + bits(s, LEN_EXTRA[sym]);
      int dsym = decode(s, dist);
      if (dsym < 0 || dsym >= 30) return false;
      size_t d = DIST_BASE[dsym] + bits(s, DIST_EXTRA[dsym]);
      if (s.err || d > s.out || s.out + len > s.dstCap) return false;
      while (len--) {
        s.dst[s.out] = s.dst[s.out - d];
        s.out++;
      }
    }
  }
}

bool fixedBlock(State& s) {
  Huffman lit, dist;
  uint8_t lengths[288];
  int i = 0;
  for (; i < 144; i++) lengths[i] = 8;
  for (; i < 256; i++) lengths[i] = 9;
  for (; i < 280; i++) lengths[i] = 7;
  for (; i < 288; i++) lengths[i] = 8;
  build(lit, lengths, 288);
  for (i = 0; i < 30; i++) lengths[i] = 5;
  build(dist, lengths, 30);
  return codes(s, lit, dist);
}

bool dynamicBlock(State& s) {
  static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  Huffman lencode, lit, dist;
  uint8_t lengths[320];
  int nlen = bits(s, 5) + 257;
  int ndist = bits(s, 5) + 1;
  int ncode = bits(s, 4) + 4;
  if (s.err || nlen > 286 || ndist > 30) return false;
  int i;
  for (i = 0; i < ncode; i++) lengths[ORDER[i]] = (uint8_t)bits(s, 3);
  for (; i < 19; i++) lengths[ORDER[i]] = 0;
  if (s.err || !build(lencode, lengths, 19)) return false;

  i = 0;
  while (i < nlen + ndist) {
    int sym = decode(s, lencode);
    if (sym < 0) return false;
    if (sym < 16) {
      lengths[i++] = (uint8_t)sym;
    } else {
      uint8_t len = 0;
      int rep;
      if (sym == 16) {
        if (i == 0) return false;
        len = lengths[i - 1];
        rep = 3 + bits(s, 2);
      } else if (sym == 17) {
        rep = 3 + bits(s, 3);
      } else {
        rep = 11 + bits(s, 7);
      }
      if (s.err || i + rep > nlen + ndist) return false;
      while (rep--) lengths[i++] = len;
    }
  }
  if (lengths[256] == 0) return false;  // no end-of-block code
  if (!build(lit, lengths, nlen) || !build(dist, lengths + nlen, ndist)) return false;
  return codes(s, lit, dist);
}

uint32_t adler32(const uint8_t* p, size_t n) {
  uint32_t a = 1, b = 0;
  while (n) {
    size_t k = n < 3800 ? n : 3800;
    n -= k;
    while (k--) {
      a += *p++;
      b += a;
    }
    a %= 65521;
    b %= 65521;
  }
  return (b << 16) | a;
}

}  // namespace

bool inflateZlib(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstCap, size_t* outLen) {
  if (outLen) *outLen = 0;
  if (srcLen < 6) return false;
  uint8_t cmf = src[0], flg = src[1];
  if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20)) return false;

  State s = {src, srcLen, 2, 0, 0, dst, dstCap, 0, false};
  int last;
  do {
    last = bits(s, 1);
    int type = bits(s, 2);
    if (s.err) return false;
    bool ok = type == 0 ? stored(s) : type == 1 ? fixedBlock(s) : type == 2 ? dynamicBlock(s) : false;
    if (!ok || s.err) return false;
  } while (!last);

  // Adler-32 check at the end of the stream (after the byte boundary)
  size_t p = s.pos;
  if (p + 4 > srcLen) return false;
  uint32_t want = ((uint32_t)src[p] << 24) | ((uint32_t)src[p + 1] << 16) | ((uint32_t)src[p + 2] << 8) | src[p + 3];
  if (adler32(dst, s.out) != want) return false;
  if (outLen) *outLen = s.out;
  return true;
}

}  // namespace bhlmap
