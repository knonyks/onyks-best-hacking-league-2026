#include "tetris.h"

#include <string.h>

namespace tetris {

namespace {
// 7 pieces x 4 rotations as 4x4 masks: bit 15 = row 0 / column 0, row by row.
const uint16_t SHAPES[7][4] = {
    {0x0F00, 0x2222, 0x00F0, 0x4444},   // I
    {0x8E00, 0x6440, 0x0E20, 0x44C0},   // J
    {0x2E00, 0x4460, 0x0E80, 0xC440},   // L
    {0x6600, 0x6600, 0x6600, 0x6600},   // O
    {0x6C00, 0x4620, 0x06C0, 0x8C40},   // S
    {0x4E00, 0x4640, 0x0E40, 0x4C40},   // T
    {0xC600, 0x2640, 0x0C60, 0x4C80},   // Z
};

inline bool cellOf(int type, int rot, int r, int c) { return SHAPES[type][rot & 3] & (0x8000 >> (r * 4 + c)); }

void drawCell(bhlmap::MapCursor& gfx, int16_t x, int16_t y, int cell, bool ghost) {
  if (ghost) {   // hollow square = where the piece will land
    gfx.fillRect(x, y, cell - 1, 1, true);
    gfx.fillRect(x, y + cell - 2, cell - 1, 1, true);
    gfx.fillRect(x, y, 1, cell - 1, true);
    gfx.fillRect(x + cell - 2, y, 1, cell - 1, true);
  } else {
    gfx.fillRect(x, y, cell - 1, cell - 1, true);
  }
}
}  // namespace

void Game::reset(uint32_t seed, uint32_t nowMs) {
  memset(board_, 0, sizeof(board_));
  rng_ = seed ? seed : 0x1234567u;
  bagPos_ = 7;
  score_ = lines_ = 0;
  over_ = false;
  next_ = nextFromBag();
  spawn();
  lastFall_ = nowMs;
}

uint32_t Game::random() {   // xorshift32
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return rng_;
}

int Game::nextFromBag() {   // "7-bag": every piece once per 7, in random order
  if (bagPos_ >= 7) {
    for (int i = 0; i < 7; i++) bag_[i] = (uint8_t)i;
    for (int i = 6; i > 0; i--) {
      int j = (int)(random() % (uint32_t)(i + 1));
      uint8_t t = bag_[i];
      bag_[i] = bag_[j];
      bag_[j] = t;
    }
    bagPos_ = 0;
  }
  return bag_[bagPos_++];
}

bool Game::fits(int type, int rot, int x, int y) const {
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 4; c++) {
      if (!cellOf(type, rot, r, c)) continue;
      int bx = x + c, by = y + r;
      if (bx < 0 || bx >= COLS || by >= ROWS) return false;
      if (by >= 0 && board_[by][bx]) return false;
    }
  return true;
}

void Game::spawn() {
  type_ = next_;
  next_ = nextFromBag();
  rot_ = 0;
  x_ = 3;
  y_ = 0;
  if (!fits(type_, rot_, x_, y_)) over_ = true;
}

bool Game::move(int dx, int dy) {
  if (over_ || !fits(type_, rot_, x_ + dx, y_ + dy)) return false;
  x_ += dx;
  y_ += dy;
  return true;
}

bool Game::rotate() {
  if (over_) return false;
  static const int kicks[] = {0, -1, 1, -2, 2};   // simple wall kicks
  int rot = (rot_ + 1) & 3;
  for (int k : kicks)
    if (fits(type_, rot, x_ + k, y_)) {
      rot_ = rot;
      x_ += k;
      return true;
    }
  return false;
}

void Game::lock() {
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 4; c++)
      if (cellOf(type_, rot_, r, c) && y_ + r >= 0) board_[y_ + r][x_ + c] = 1;
  static const uint16_t points[] = {0, 100, 300, 500, 800};
  int n = clearLines();
  score_ += points[n] * (level() + 1);
  lines_ += n;
  spawn();
}

int Game::clearLines() {
  int n = 0;
  for (int r = ROWS - 1; r >= 0; r--) {
    bool full = true;
    for (int c = 0; c < COLS; c++) full = full && board_[r][c];
    if (!full) continue;
    memmove(&board_[1][0], &board_[0][0], (size_t)r * COLS);   // rows 0..r-1 one down
    memset(board_[0], 0, COLS);
    n++;
    r++;   // check the same row again
  }
  return n;
}

bool Game::softDrop() {
  if (over_) return false;
  if (!move(0, 1)) lock();
  return true;
}

bool Game::hardDrop() {
  if (over_) return false;
  int rows = 0;
  while (move(0, 1)) rows++;
  score_ += 2 * rows;
  lock();
  return true;
}

uint32_t Game::gravityMs() const {
  uint32_t lvl = level();
  return lvl >= 10 ? 300 : 1200 - lvl * 90;   // slower than usual: an e-paper refresh takes ~0.5 s
}

bool Game::tick(uint32_t nowMs) {
  if (over_) return false;
  if (nowMs - lastFall_ < gravityMs()) return false;
  lastFall_ = nowMs;
  return softDrop();
}

void Game::drawBoard(bhlmap::MapCursor& gfx, int16_t x, int16_t y, int cell) const {
  const int16_t w = COLS * cell, h = ROWS * cell;
  gfx.fillRect(x - 2, y - 2, w + 4, h + 4, true);   // 1 px frame with a 1 px gap
  gfx.fillRect(x - 1, y - 1, w + 2, h + 2, false);
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++)
      if (board_[r][c]) drawCell(gfx, x + c * cell, y + r * cell, cell, false);
  if (over_) return;
  int gy = y_;   // ghost piece
  while (fits(type_, rot_, x_, gy + 1)) gy++;
  for (int pass = 0; pass < 2; pass++)
    for (int r = 0; r < 4; r++)
      for (int c = 0; c < 4; c++) {
        if (!cellOf(type_, rot_, r, c)) continue;
        int by = (pass == 0 ? gy : y_) + r;
        if (by < 0) continue;
        drawCell(gfx, x + (x_ + c) * cell, y + by * cell, cell, pass == 0);
      }
}

void Game::drawNext(bhlmap::MapCursor& gfx, int16_t x, int16_t y, int cell) const {
  for (int r = 0; r < 4; r++)
    for (int c = 0; c < 4; c++)
      if (cellOf(next_, 0, r, c)) drawCell(gfx, x + c * cell, y + r * cell, cell, false);
}

}  // namespace tetris
