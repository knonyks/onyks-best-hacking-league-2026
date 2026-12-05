// BhlMapTiles - loads a map image (terrain and/or roads) for a given latitude/longitude
// from the files made by maps.py (terrain_z14.bin, roads_z14.bin) on an SD card.
//
//   bhlmap::MapImage map(296, 128);
//   map.begin(SD);                        // opens /terrain_z14.bin and /roads_z14.bin
//   map.setLayers(bhlmap::TERRAIN | bhlmap::ROADS);
//   map.load(52.2297, 21.0122);           // image with this point in the middle
//   display.drawBitmap(0, 0, map.buffer(), map.width(), map.height(), GxEPD_BLACK);
//
// Image format = Adafruit GFX drawBitmap(): row by row, MSB = leftmost pixel, bit 1 = black.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef ARDUINO
#include <FS.h>
#endif

namespace bhlmap {

static const uint16_t TILE_SIZE = 256;
static const uint16_t TILE_BYTES = TILE_SIZE * TILE_SIZE / 8;   // 8192

// Which layers to show (can be combined with |)
enum LayerMask : uint8_t {
  TERRAIN = 1,   // contour lines (terrain_z14.bin)
  ROADS = 2,     // navigation: roads, paths, railways, rivers (roads_z14.bin)
  ALL_LAYERS = TERRAIN | ROADS,
};

enum class Status : uint8_t {
  Ok,
  Empty,            // tile is white - not an error
  OutOfRange,       // outside the area of the file - not an error (drawn white)
  NotOpen,
  IoError,          // file missing / read error
  BadFormat,        // not a BHLM file, or layers with different zoom
  NoMemory,
  DecompressError,
};
const char* statusText(Status s);
inline bool isError(Status s) { return s > Status::OutOfRange; }

// Random-access data source. On Arduino a file from SD/LittleFS is used automatically;
// implement this for other storage (or for tests on a PC).
class Source {
 public:
  virtual ~Source() {}
  virtual bool seek(uint32_t pos) = 0;
  virtual size_t read(uint8_t* buf, size_t len) = 0;
};

#ifdef ARDUINO
class FileSource : public Source {
 public:
  bool open(fs::FS& fs, const char* path) {
    file_ = fs.open(path, "r");
    return (bool)file_;
  }
  void close() {
    if (file_) file_.close();
  }
  bool seek(uint32_t pos) override { return file_.seek(pos); }
  size_t read(uint8_t* buf, size_t len) override { return file_.read(buf, len); }

 private:
  fs::File file_;
};
#endif

// One .bin file. Used inside MapImage; use it directly only for custom rendering.
class Layer {
 public:
  ~Layer();
#ifdef ARDUINO
  Status open(fs::FS& fs, const char* path);
#endif
  Status open(Source& src);
  void close();

  bool isOpen() const { return src_ != nullptr; }
  uint8_t zoom() const { return zoom_; }
  bool compressed() const { return flags_ & 1; }
  bool contains(int32_t tx, int32_t ty) const;
  Status readTile(int32_t tx, int32_t ty, uint8_t* out);   // out = 8192 bytes

 private:
  Source* src_ = nullptr;
#ifdef ARDUINO
  FileSource own_;
  bool ownOpen_ = false;
#endif
  uint8_t zoom_ = 0, flags_ = 0;
  uint32_t x0_ = 0, y0_ = 0, nx_ = 0, ny_ = 0;
  uint8_t* packed_ = nullptr;
};

// Geographic helpers (Web Mercator, the same as maps.py).
namespace geo {
void toPixel(double lat, double lon, uint8_t zoom, double& px, double& py);   // global pixels
void fromPixel(double px, double py, uint8_t zoom, double& lat, double& lon);
double distance(double lat1, double lon1, double lat2, double lon2);            // meters
double bearing(double lat1, double lon1, double lat2, double lon2);             // degrees, 0 = north, clockwise
double metersPerPixel(double lat, uint8_t zoom);
}  // namespace geo

// The map image: a screen-sized 1-bit buffer filled from the map files.
class MapImage {
 public:
  MapImage(uint16_t width, uint16_t height);
  ~MapImage();

#ifdef ARDUINO
  // Opens the map files (a missing file just disables that layer).
  // Returns Ok if at least one layer was opened.
  Status begin(fs::FS& fs, const char* terrainPath = "/terrain_z14.bin",
               const char* roadsPath = "/roads_z14.bin");
#endif
  Status begin(Source* terrain, Source* roads);   // nullptr = no such layer

  void setLayers(uint8_t mask) { mask_ = mask; }  // TERRAIN, ROADS or TERRAIN | ROADS
  uint8_t layers() const { return mask_; }
  bool hasLayer(uint8_t layer) const;             // file for this layer is open
  Status layerStatus(uint8_t layer) const;        // why a layer is not available

  // Loads the image with (lat, lon) in the middle of the screen.
  Status load(double lat, double lon);
  // Loads the image with (lat, lon) at screen position (sx, sy).
  Status loadAt(double lat, double lon, int16_t sx, int16_t sy);
  bool isLoaded() const { return loaded_; }

  uint8_t* buffer() { return frame_; }
  const uint8_t* buffer() const { return frame_; }
  uint16_t width() const { return w_; }
  uint16_t height() const { return h_; }
  uint16_t bytesPerRow() const { return stride_; }
  size_t bufferSize() const { return (size_t)stride_ * h_; }
  uint8_t zoom() const { return zoom_; }

  // Map <-> screen for the loaded image.
  bool toScreen(double lat, double lon, int16_t& x, int16_t& y) const;   // true = visible
  void toScreenF(double lat, double lon, double& x, double& y) const;    // exact, may be off-screen
  void toLatLon(int16_t x, int16_t y, double& lat, double& lon) const;

  // Direct drawing into the image (used by BhlMapCursor).
  void clear();
  void setPixel(int16_t x, int16_t y, bool black);
  bool getPixel(int16_t x, int16_t y) const;

 private:
  bool allocate();
  void blit(const uint8_t* tile, int32_t tileX, int32_t tileY);
  static int index(uint8_t layer) { return layer == ROADS ? 1 : 0; }

  uint16_t w_, h_, stride_;
  uint8_t* frame_ = nullptr;
  uint8_t* tile_ = nullptr;
  Layer layer_[2];          // [0] terrain, [1] roads
  Status layerStatus_[2] = {Status::NotOpen, Status::NotOpen};
  uint8_t mask_ = ALL_LAYERS;
  uint8_t zoom_ = 0;
  int32_t left_ = 0, top_ = 0;   // global pixel of the top-left corner
  bool loaded_ = false;
};

}  // namespace bhlmap
