// map_tiles - loads a map image (terrain and/or roads) for a given latitude/longitude
// from the files made by maps.py (terrain_z14.bin, roads_z14.bin).
//
// Files are read with fopen(), so on ESP-IDF mount the SD card first (esp_vfs_fat_sdspi_mount)
// and pass full paths, e.g. "/sdcard/terrain_z14.bin". Needs long file names in FATFS
// (CONFIG_FATFS_LFN_HEAP=y).
//
//   bhlmap::MapImage mapImage(296, 128);
//   mapImage.begin("/sdcard/terrain_z14.bin", "/sdcard/roads_z14.bin");
//   mapImage.setLayers(bhlmap::TERRAIN | bhlmap::ROADS);
//   mapImage.load(52.2297, 21.0122);      // image with this point in the middle
//   // mapImage.buffer(): 1 bit per pixel, row by row, MSB = leftmost pixel, bit 1 = black
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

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

// Random-access data source (implement it for other storage than files).
class Source {
 public:
  virtual ~Source() {}
  virtual bool seek(uint32_t pos) = 0;
  virtual size_t read(uint8_t* buf, size_t len) = 0;
};

// File source (fopen/fseek/fread) - SD card via VFS on ESP-IDF, or a normal file on a PC.
class FileSource : public Source {
 public:
  ~FileSource() { close(); }
  bool open(const char* path) {
    close();
    f_ = fopen(path, "rb");
    return f_ != nullptr;
  }
  void close() {
    if (f_) fclose(f_);
    f_ = nullptr;
  }
  bool seek(uint32_t pos) override { return f_ && fseek(f_, (long)pos, SEEK_SET) == 0; }
  size_t read(uint8_t* buf, size_t len) override { return f_ ? fread(buf, 1, len, f_) : 0; }

 private:
  FILE* f_ = nullptr;
};

// One .bin file. Used inside MapImage; use it directly only for custom rendering.
class Layer {
 public:
  ~Layer();
  Status open(Source& src);
  void close();

  bool isOpen() const { return src_ != nullptr; }
  uint8_t zoom() const { return zoom_; }
  bool compressed() const { return flags_ & 1; }
  bool contains(int32_t tx, int32_t ty) const;
  Status readTile(int32_t tx, int32_t ty, uint8_t* out);   // out = 8192 bytes

 private:
  Source* src_ = nullptr;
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

  // Opens the map files (nullptr or a missing file just disables that layer).
  // Returns Ok if at least one layer was opened.
  Status begin(const char* terrainPath, const char* roadsPath);
  // The same with your own data sources (nullptr = no such layer).
  Status begin(Source* terrain, Source* roads);

  // Changes the image size (e.g. 296x128 landscape <-> 128x296 portrait). The map files stay open;
  // call load() again afterwards. Returns false if there is no memory for the new buffer.
  bool setSize(uint16_t width, uint16_t height);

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

  // Direct drawing into the image (used by map_cursor).
  void clear();
  void setPixel(int16_t x, int16_t y, bool black);
  bool getPixel(int16_t x, int16_t y) const;

 private:
  bool allocate();
  Status finishBegin();
  void blit(const uint8_t* tile, int32_t tileX, int32_t tileY);
  static int index(uint8_t layer) { return layer == ROADS ? 1 : 0; }

  uint16_t w_, h_, stride_;
  uint8_t* frame_ = nullptr;
  uint8_t* tile_ = nullptr;
  FileSource files_[2];
  Layer layer_[2];          // [0] terrain, [1] roads
  Status layerStatus_[2] = {Status::NotOpen, Status::NotOpen};
  uint8_t mask_ = ALL_LAYERS;
  uint8_t zoom_ = 0;
  int32_t left_ = 0, top_ = 0;   // global pixel of the top-left corner
  bool loaded_ = false;
};

}  // namespace bhlmap
