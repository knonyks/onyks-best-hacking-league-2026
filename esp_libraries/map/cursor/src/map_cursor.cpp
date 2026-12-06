#include "map_cursor.h"

#include <math.h>

namespace bhlmap {

namespace {
const float DEG2RAD = 3.14159265f / 180.0f;
inline int16_t roundi(float v) { return (int16_t)floorf(v + 0.5f); }
}  // namespace

// ---------------------------------------------------------------- primitives
void MapCursor::fillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool black) {
  for (int16_t j = y; j < y + h; j++)
    for (int16_t i = x; i < x + w; i++) img_.setPixel(i, j, black);
}

void MapCursor::fillCircle(int16_t cx, int16_t cy, int16_t r, bool black) {
  for (int16_t dy = -r; dy <= r; dy++)
    for (int16_t dx = -r; dx <= r; dx++)
      if (dx * dx + dy * dy <= r * r + r) img_.setPixel(cx + dx, cy + dy, black);
}

void MapCursor::circle(int16_t cx, int16_t cy, int16_t r, bool black) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    const int pts[8][2] = {{x, y}, {y, x}, {-y, x}, {-x, y}, {-x, -y}, {-y, -x}, {y, -x}, {x, -y}};
    for (auto& p : pts) img_.setPixel((int16_t)(cx + p[0]), (int16_t)(cy + p[1]), black);
    y++;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      x--;
      err += 2 * (y - x) + 1;
    }
  }
}

void MapCursor::line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, bool black, uint8_t thickness) {
  int16_t dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int16_t dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int16_t err = dx + dy;
  int16_t half = thickness / 2;
  for (;;) {
    if (thickness <= 1)
      img_.setPixel(x0, y0, black);
    else
      fillRect(x0 - half, y0 - half, thickness, thickness, black);
    if (x0 == x1 && y0 == y1) break;
    int16_t e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void MapCursor::fillTriangle(float x0, float y0, float x1, float y1, float x2, float y2, bool black) {
  int16_t ymin = (int16_t)floorf(fminf(y0, fminf(y1, y2)));
  int16_t ymax = (int16_t)ceilf(fmaxf(y0, fmaxf(y1, y2)));
  const float xs[3] = {x0, x1, x2}, ys[3] = {y0, y1, y2};
  for (int16_t y = ymin; y <= ymax; y++) {
    float yc = y + 0.5f, xa = 1e9f, xb = -1e9f;
    for (int e = 0; e < 3; e++) {   // intersect the scanline with each edge
      float ax = xs[e], ay = ys[e], bx = xs[(e + 1) % 3], by = ys[(e + 1) % 3];
      if ((yc < ay) == (yc < by)) continue;
      float x = ax + (yc - ay) * (bx - ax) / (by - ay);
      xa = fminf(xa, x);
      xb = fmaxf(xb, x);
    }
    if (xa > xb) continue;                       // scanline misses the triangle
    xa = fmaxf(xa, -1.0f);
    xb = fminf(xb, (float)img_.width() + 1.0f);  // clip before converting to int16
    for (int16_t x = roundi(xa); x < roundi(xb); x++) img_.setPixel(x, y, black);
  }
}

// ---------------------------------------------------------------- shapes
// Navigation arrow ("paper plane"): tip in the heading direction, notch at the back.
void MapCursor::arrowShape(float cx, float cy, float r, float angleDeg, bool black) {
  float s = sinf(angleDeg * DEG2RAD), c = cosf(angleDeg * DEG2RAD);
  auto X = [&](float x, float y) { return cx + x * c - y * s; };
  auto Y = [&](float x, float y) { return cy + x * s + y * c; };
  float tip = -r * 1.3f, back = r, wing = r * 0.9f, notch = r * 0.35f;
  fillTriangle(X(0, tip), Y(0, tip), X(-wing, back), Y(-wing, back), X(0, notch), Y(0, notch), black);
  fillTriangle(X(0, tip), Y(0, tip), X(wing, back), Y(wing, back), X(0, notch), Y(0, notch), black);
}

void MapCursor::drawDirectionArrow(int16_t cx, int16_t cy, uint8_t radius, float bearingDeg) {
  fillCircle(cx, cy, radius + 3, false);
  circle(cx, cy, radius + 3, true);
  arrowShape(cx, cy, radius * 0.75f, bearingDeg, true);
}

bool MapCursor::edgeIndicator(double x, double y) {
  if (!edge_) return false;
  double cx = img_.width() / 2.0, cy = img_.height() / 2.0;
  double dx = x - cx, dy = y - cy;
  if (dx == 0 && dy == 0) return false;
  const double inset = size_ + 4;
  double tx = dx != 0 ? (cx - inset) / fabs(dx) : 1e9;
  double ty = dy != 0 ? (cy - inset) / fabs(dy) : 1e9;
  double t = tx < ty ? tx : ty;
  float ex = (float)(cx + dx * t), ey = (float)(cy + dy * t);
  float ang = (float)(atan2(dx, -dy) / DEG2RAD);
  float r = size_ * 0.8f;
  arrowShape(ex, ey, r + 2, ang, false);   // white outline
  arrowShape(ex, ey, r, ang, true);
  return false;
}

// ---------------------------------------------------------------- public
bool MapCursor::draw(double lat, double lon, float headingDeg) {
  if (!img_.isLoaded()) return false;
  double fx, fy;
  img_.toScreenF(lat, lon, fx, fy);
  bool visible = fx >= 0 && fy >= 0 && fx < img_.width() && fy < img_.height();
  if (!visible) return edgeIndicator(fx, fy);

  int16_t x = (int16_t)floor(fx), y = (int16_t)floor(fy);
  int16_t r = size_;
  CursorStyle st = style_;
  if (st == CursorStyle::Auto) st = headingDeg >= 0 ? CursorStyle::Arrow : CursorStyle::Dot;
  if (st == CursorStyle::Arrow && headingDeg < 0) headingDeg = 0;

  switch (st) {
    case CursorStyle::Dot:
      fillCircle(x, y, r + 2, false);   // white halo
      circle(x, y, r, true);
      circle(x, y, r - 1, true);
      fillCircle(x, y, r / 2, true);
      break;
    case CursorStyle::Crosshair:
      line(x - r - 3, y, x + r + 3, y, false, 3);
      line(x, y - r - 3, x, y + r + 3, false, 3);
      circle(x, y, r, false);
      circle(x, y, r + 1, false);
      line(x - r - 2, y, x + r + 2, y, true);
      line(x, y - r - 2, x, y + r + 2, true);
      circle(x, y, r - 1, true);
      break;
    case CursorStyle::Arrow:
    default:
      arrowShape(x + 0.5f, y + 0.5f, r + 2.5f, headingDeg, false);   // white halo
      arrowShape(x + 0.5f, y + 0.5f, r, headingDeg, true);
      break;
  }
  return true;
}

bool MapCursor::drawMarker(double lat, double lon, MarkerStyle style) {
  if (!img_.isLoaded()) return false;
  double fx, fy;
  img_.toScreenF(lat, lon, fx, fy);
  if (!(fx >= 0 && fy >= 0 && fx < img_.width() && fy < img_.height())) return edgeIndicator(fx, fy);
  int16_t x = (int16_t)floor(fx), y = (int16_t)floor(fy);
  int16_t r = size_ - 1;
  switch (style) {
    case MarkerStyle::Square:
      fillRect(x - r - 3, y - r - 3, 2 * r + 7, 2 * r + 7, false);
      fillRect(x - r - 1, y - r - 1, 2 * r + 3, 2 * r + 3, true);
      fillRect(x - r + 1, y - r + 1, 2 * r - 1, 2 * r - 1, false);
      fillRect(x - r / 2, y - r / 2, r + 1, r + 1, true);
      break;
    case MarkerStyle::Cross:
      line(x - r, y - r, x + r, y + r, false, 5);
      line(x - r, y + r, x + r, y - r, false, 5);
      line(x - r, y - r, x + r, y + r, true, 2);
      line(x - r, y + r, x + r, y - r, true, 2);
      break;
    case MarkerStyle::Flag:
      fillRect(x - 2, y - 2 * r - 6, 2 * r + 6, 2 * r + 8, false);
      line(x, y, x, y - 2 * r - 4, true, 2);
      fillTriangle(x + 1, y - 2 * r - 4, x + 1, y - r - 1, x + 2 * r + 2, y - 1.5f * r - 2.5f, true);
      fillCircle(x, y, 2, true);
      break;
  }
  return true;
}

// ---------------------------------------------------------------- text (5x7 font)
namespace {
const char FONT_CHARS[] = "0123456789.-:/mkABCDEFGHIJKLMNOPQRSTUVWXYZ";
const uint8_t FONT[][7] = {
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // 2
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // 9
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},  // .
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},  // -
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},  // :
    {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10},  // /
    {0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11},  // m
    {0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12},  // k
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // A
    {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},  // B
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},  // C
    {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},  // D
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},  // E
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},  // F
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},  // G
    {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},  // H
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},  // I
    {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},  // J
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},  // K
    {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},  // L
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},  // M
    {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11},  // N
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // O
    {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},  // P
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},  // Q
    {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},  // R
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},  // S
    {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},  // T
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // U
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},  // V
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},  // W
    {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},  // X
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},  // Y
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},  // Z
};

const uint8_t* glyph(char ch) {
  if (ch >= 'a' && ch <= 'z' && ch != 'm' && ch != 'k') ch = (char)(ch - 'a' + 'A');
  for (size_t i = 0; FONT_CHARS[i]; i++)
    if (FONT_CHARS[i] == ch) return FONT[i];
  return nullptr;   // space and unknown characters are blank
}
}  // namespace

int16_t MapCursor::textWidth(const char* str, uint8_t scale) {
  int16_t n = 0;
  for (const char* p = str; *p; p++) n++;
  return n ? (int16_t)(n * 6 * scale - scale) : 0;
}

int16_t MapCursor::text(int16_t x, int16_t y, const char* str, uint8_t scale, bool inverse) {
  if (scale < 1) scale = 1;
  int16_t w = textWidth(str, scale);
  fillRect(x - 2, y - 2, w + 4, 7 * scale + 4, inverse);   // box behind the text
  for (const char* p = str; *p; p++, x += 6 * scale) {
    const uint8_t* g = glyph(*p);
    if (!g) continue;
    for (int r = 0; r < 7; r++)
      for (int c = 0; c < 5; c++)
        if (g[r] & (0x10 >> c)) fillRect(x + c * scale, y + r * scale, scale, scale, !inverse);
  }
  return w;
}

}  // namespace bhlmap
