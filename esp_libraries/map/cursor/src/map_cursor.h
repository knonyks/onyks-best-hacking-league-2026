// map_cursor - draws the position cursor (and other markers) on an image
// loaded by map_tiles, for a given latitude/longitude.
//
//   bhlmap::MapCursor cursor(map);           // map = bhlmap::MapImage
//   map.load(lat, lon);
//   cursor.draw(lat, lon);                   // dot
//   cursor.draw(lat, lon, gps.course.deg()); // arrow showing the direction of travel
//   cursor.drawMarker(aidLat, aidLon);       // e.g. aid point
//   display.drawBitmap(0, 0, map.buffer(), map.width(), map.height(), GxEPD_BLACK);
//
// Everything is drawn black with a white outline, so it stays visible on top of the map.
// A point outside the screen is shown as a small arrow at the edge, pointing towards it.
#pragma once
#include "map_tiles.h"

namespace bhlmap {

enum class CursorStyle : uint8_t {
  Auto,        // Arrow when the heading is known, otherwise Dot
  Dot,         // filled dot in a ring
  Crosshair,   // cross with a ring
  Arrow,       // navigation arrow pointing in the heading direction
};

enum class MarkerStyle : uint8_t {
  Square,      // filled square in a frame (e.g. aid point)
  Cross,       // X (e.g. danger / blocked road)
  Flag,        // flag on a pole (e.g. destination)
};

class MapCursor {
 public:
  explicit MapCursor(MapImage& image) : img_(image) {}

  void setStyle(CursorStyle style) { style_ = style; }
  void setSize(uint8_t radius) { size_ = radius < 3 ? 3 : radius; }   // default 6 px
  void setEdgeIndicator(bool on) { edge_ = on; }                     // default on

  // Draws the position cursor. headingDeg: 0 = north, clockwise; negative = unknown.
  // Returns true if the point is on the screen.
  bool draw(double lat, double lon, float headingDeg = -1);

  // Draws an extra marker (target, aid point, danger ...).
  bool drawMarker(double lat, double lon, MarkerStyle style = MarkerStyle::Square);

  // Arrow at screen position (cx, cy) pointing to the given direction (e.g. towards a target).
  void drawDirectionArrow(int16_t cx, int16_t cy, uint8_t radius, float bearingDeg);

  // Basic drawing on the map image (black = true / white = false).
  void line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, bool black, uint8_t thickness = 1);
  void circle(int16_t cx, int16_t cy, int16_t r, bool black);
  void fillCircle(int16_t cx, int16_t cy, int16_t r, bool black);
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool black);
  void fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, bool black);

  // Text with the built-in 5x7 font (digits, space . - : / m k and capital letters A-Z),
  // black on a white box (inverse = white on a black box). scale = 1, 2, ... Returns the width in pixels.
  int16_t text(int16_t x, int16_t y, const char* str, uint8_t scale = 1, bool inverse = false);
  static int16_t textWidth(const char* str, uint8_t scale = 1);

 private:
  void arrowShape(float cx, float cy, float r, float angleDeg, bool black);
  bool edgeIndicator(double x, double y);

  MapImage& img_;
  CursorStyle style_ = CursorStyle::Auto;
  uint8_t size_ = 6;
  bool edge_ = true;
};

}  // namespace bhlmap
