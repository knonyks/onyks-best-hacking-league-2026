#include "map_tiles.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "map_inflate.h"

namespace bhlmap {

namespace {
const uint32_t HEADER_SIZE = 32;
const size_t PACKED_CAP = TILE_BYTES + 512;   // a zlib tile is never much larger than raw

uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
int32_t floorToInt(double v) { return (int32_t)floor(v); }
}  // namespace

const char* statusText(Status s) {
  switch (s) {
    case Status::Ok: return "ok";
    case Status::Empty: return "empty tile";
    case Status::OutOfRange: return "outside the map area";
    case Status::NotOpen: return "not open";
    case Status::IoError: return "file missing or SD read error";
    case Status::BadFormat: return "not a BHLM map file";
    case Status::NoMemory: return "out of memory";
    case Status::DecompressError: return "corrupted tile";
  }
  return "?";
}

// ---------------------------------------------------------------- Layer
Layer::~Layer() {
  close();
}

#ifdef ARDUINO
Status Layer::open(fs::FS& fs, const char* path) {
  close();
  if (!own_.open(fs, path)) return Status::IoError;
  ownOpen_ = true;
  Status st = open(own_);
  if (st != Status::Ok) close();
  return st;
}
#endif

Status Layer::open(Source& src) {
  uint8_t h[HEADER_SIZE];
  if (!src.seek(0) || src.read(h, HEADER_SIZE) != HEADER_SIZE) return Status::IoError;
  if (memcmp(h, "BHLM", 4) != 0 || rd16(h + 4) != 1 || rd16(h + 8) != TILE_SIZE) return Status::BadFormat;
  zoom_ = h[6];
  flags_ = h[7];
  x0_ = rd32(h + 12);
  y0_ = rd32(h + 16);
  nx_ = rd32(h + 20);
  ny_ = rd32(h + 24);
  if (compressed() && !packed_) {
    packed_ = (uint8_t*)malloc(PACKED_CAP);
    if (!packed_) return Status::NoMemory;
  }
  src_ = &src;
  return Status::Ok;
}

void Layer::close() {
  src_ = nullptr;
#ifdef ARDUINO
  if (ownOpen_) {
    own_.close();
    ownOpen_ = false;
  }
#endif
  free(packed_);
  packed_ = nullptr;
}

bool Layer::contains(int32_t tx, int32_t ty) const {
  return tx >= (int64_t)x0_ && ty >= (int64_t)y0_ && tx < (int64_t)x0_ + nx_ && ty < (int64_t)y0_ + ny_;
}

Status Layer::readTile(int32_t tx, int32_t ty, uint8_t* out) {
  if (!src_) return Status::NotOpen;
  if (!contains(tx, ty)) return Status::OutOfRange;
  uint32_t idx = (uint32_t)(ty - (int32_t)y0_) * nx_ + (uint32_t)(tx - (int32_t)x0_);
  uint8_t e[8];
  if (!src_->seek(HEADER_SIZE + idx * 8) || src_->read(e, 8) != 8) return Status::IoError;
  uint32_t off = rd32(e), len = rd32(e + 4);
  if (len == 0) return Status::Empty;
  if (!src_->seek(off)) return Status::IoError;
  if (!compressed()) {
    if (len != TILE_BYTES) return Status::BadFormat;
    return src_->read(out, TILE_BYTES) == TILE_BYTES ? Status::Ok : Status::IoError;
  }
  if (len > PACKED_CAP) return Status::BadFormat;
  if (src_->read(packed_, len) != len) return Status::IoError;
  size_t got = 0;
  if (!inflateZlib(packed_, len, out, TILE_BYTES, &got) || got != TILE_BYTES) return Status::DecompressError;
  return Status::Ok;
}

// ---------------------------------------------------------------- geo
namespace geo {
static const double DEG = M_PI / 180.0;

void toPixel(double lat, double lon, uint8_t zoom, double& px, double& py) {
  double n = 256.0 * (double)(1UL << zoom);
  double r = lat * DEG;
  px = (lon + 180.0) / 360.0 * n;
  py = (1.0 - log(tan(r) + 1.0 / cos(r)) / M_PI) / 2.0 * n;
}

void fromPixel(double px, double py, uint8_t zoom, double& lat, double& lon) {
  double n = 256.0 * (double)(1UL << zoom);
  lon = px / n * 360.0 - 180.0;
  lat = atan(sinh(M_PI * (1.0 - 2.0 * py / n))) / DEG;
}

double distance(double lat1, double lon1, double lat2, double lon2) {
  double dlat = (lat2 - lat1) * DEG, dlon = (lon2 - lon1) * DEG;
  double a = sin(dlat / 2) * sin(dlat / 2) + cos(lat1 * DEG) * cos(lat2 * DEG) * sin(dlon / 2) * sin(dlon / 2);
  return 6371000.0 * 2.0 * atan2(sqrt(a), sqrt(1.0 - a));
}

double bearing(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * DEG, p2 = lat2 * DEG, dl = (lon2 - lon1) * DEG;
  double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) / DEG;
  return b < 0 ? b + 360.0 : b;
}

double metersPerPixel(double lat, uint8_t zoom) {
  return 156543.03392 * cos(lat * DEG) / (double)(1UL << zoom);
}
}  // namespace geo

// ---------------------------------------------------------------- MapImage
MapImage::MapImage(uint16_t width, uint16_t height) : w_(width), h_(height), stride_((width + 7) / 8) {}

MapImage::~MapImage() {
  free(frame_);
  free(tile_);
}

bool MapImage::allocate() {
  if (!frame_) frame_ = (uint8_t*)malloc(bufferSize());
  if (!tile_) tile_ = (uint8_t*)malloc(TILE_BYTES);
  if (!frame_ || !tile_) return false;
  clear();
  return true;
}

#ifdef ARDUINO
Status MapImage::begin(fs::FS& fs, const char* terrainPath, const char* roadsPath) {
  if (!allocate()) return Status::NoMemory;
  layerStatus_[0] = terrainPath ? layer_[0].open(fs, terrainPath) : Status::NotOpen;
  layerStatus_[1] = roadsPath ? layer_[1].open(fs, roadsPath) : Status::NotOpen;
  return begin(nullptr, nullptr);   // checks the result (sources already open)
}
#endif

Status MapImage::begin(Source* terrain, Source* roads) {
  if (!allocate()) return Status::NoMemory;
  Source* src[2] = {terrain, roads};
  for (int i = 0; i < 2; i++)
    if (src[i]) layerStatus_[i] = layer_[i].open(*src[i]);

  bool any = false;
  zoom_ = 0;
  for (int i = 0; i < 2; i++) {
    if (!layer_[i].isOpen()) continue;
    if (any && layer_[i].zoom() != zoom_) {   // both layers must have the same zoom
      layer_[i].close();
      layerStatus_[i] = Status::BadFormat;
      continue;
    }
    zoom_ = layer_[i].zoom();
    any = true;
  }
  if (any) return Status::Ok;
  return isError(layerStatus_[0]) ? layerStatus_[0] : layerStatus_[1];
}

bool MapImage::hasLayer(uint8_t layer) const {
  return layer_[index(layer)].isOpen();
}

Status MapImage::layerStatus(uint8_t layer) const {
  return layerStatus_[index(layer)];
}

Status MapImage::load(double lat, double lon) {
  return loadAt(lat, lon, w_ / 2, h_ / 2);
}

Status MapImage::loadAt(double lat, double lon, int16_t sx, int16_t sy) {
  if (!frame_) return Status::NotOpen;
  clear();
  if (!layer_[0].isOpen() && !layer_[1].isOpen()) {
    loaded_ = false;
    return Status::NotOpen;
  }
  double gx, gy;
  geo::toPixel(lat, lon, zoom_, gx, gy);
  left_ = floorToInt(gx - sx);
  top_ = floorToInt(gy - sy);
  loaded_ = true;

  Status result = Status::Ok;
  int32_t tx0 = left_ >> 8, tx1 = (left_ + w_ - 1) >> 8;   // >> 8 = floor(/256)
  int32_t ty0 = top_ >> 8, ty1 = (top_ + h_ - 1) >> 8;
  const uint8_t bits[2] = {TERRAIN, ROADS};
  for (int i = 0; i < 2; i++) {
    if (!(mask_ & bits[i]) || !layer_[i].isOpen()) continue;
    for (int32_t ty = ty0; ty <= ty1; ty++)
      for (int32_t tx = tx0; tx <= tx1; tx++) {
        Status st = layer_[i].readTile(tx, ty, tile_);
        if (st == Status::Ok)
          blit(tile_, tx, ty);
        else if (isError(st) && result == Status::Ok)
          result = st;
      }
  }
  return result;
}

void MapImage::blit(const uint8_t* tile, int32_t tileX, int32_t tileY) {
  int32_t gx0 = tileX * TILE_SIZE, gy0 = tileY * TILE_SIZE;
  int32_t ya = gy0 > top_ ? gy0 : top_;
  int32_t yb = (gy0 + TILE_SIZE) < (top_ + h_) ? (gy0 + TILE_SIZE) : (top_ + h_);
  int32_t xa = gx0 > left_ ? gx0 : left_;
  int32_t xb = (gx0 + TILE_SIZE) < (left_ + w_) ? (gx0 + TILE_SIZE) : (left_ + w_);
  if (ya >= yb || xa >= xb) return;
  int32_t sx0 = xa - gx0, sx1 = xb - gx0;
  int32_t shift = gx0 - left_;
  for (int32_t gy = ya; gy < yb; gy++) {
    const uint8_t* src = tile + (gy - gy0) * (TILE_SIZE / 8);
    uint8_t* dst = frame_ + (gy - top_) * stride_;
    int32_t sx = sx0;
    while (sx < sx1) {
      uint8_t b = src[sx >> 3];
      if (b == 0) {            // skip 8 white pixels at once
        sx = (sx | 7) + 1;
        continue;
      }
      if (b & (0x80 >> (sx & 7))) {
        int32_t dx = sx + shift;
        dst[dx >> 3] |= 0x80 >> (dx & 7);
      }
      sx++;
    }
  }
}

void MapImage::toScreenF(double lat, double lon, double& x, double& y) const {
  double gx, gy;
  geo::toPixel(lat, lon, zoom_, gx, gy);
  x = gx - left_;
  y = gy - top_;
}

bool MapImage::toScreen(double lat, double lon, int16_t& x, int16_t& y) const {
  if (!loaded_) return false;
  double fx, fy;
  toScreenF(lat, lon, fx, fy);
  int32_t sx = floorToInt(fx), sy = floorToInt(fy);
  x = (int16_t)(sx < -32768 ? -32768 : sx > 32767 ? 32767 : sx);
  y = (int16_t)(sy < -32768 ? -32768 : sy > 32767 ? 32767 : sy);
  return sx >= 0 && sy >= 0 && sx < w_ && sy < h_;
}

void MapImage::toLatLon(int16_t x, int16_t y, double& lat, double& lon) const {
  geo::fromPixel(left_ + x + 0.5, top_ + y + 0.5, zoom_, lat, lon);
}

void MapImage::clear() {
  if (frame_) memset(frame_, 0, bufferSize());
}

void MapImage::setPixel(int16_t x, int16_t y, bool black) {
  if (!frame_ || x < 0 || y < 0 || x >= w_ || y >= h_) return;
  uint8_t& b = frame_[y * stride_ + (x >> 3)];
  uint8_t m = 0x80 >> (x & 7);
  b = black ? (b | m) : (b & ~m);
}

bool MapImage::getPixel(int16_t x, int16_t y) const {
  if (!frame_ || x < 0 || y < 0 || x >= w_ || y >= h_) return false;
  return frame_[y * stride_ + (x >> 3)] & (0x80 >> (x & 7));
}

}  // namespace bhlmap
