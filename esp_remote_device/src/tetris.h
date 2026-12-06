// tetris - game logic for the e-paper Tetris (no ESP-IDF dependencies, testable on a PC).
//
//   tetris::Game game;
//   game.reset(seed);
//   game.left(); game.right(); game.rotate(); game.hardDrop();   // true = something changed
//   if (game.tick(nowMs)) redraw();                              // gravity
//   game.draw(gfx, x, y);                                        // board with 6 px cells
#pragma once
#include <stdint.h>

#include "map_cursor.h"

namespace tetris {

static const int COLS = 10;
static const int ROWS = 20;
static const int CELL = 6;   // pixels per cell -> board 60 x 120 px

class Game {
 public:
  void reset(uint32_t seed, uint32_t nowMs = 0);

  bool left() { return move(-1, 0); }
  bool right() { return move(1, 0); }
  bool rotate();
  bool softDrop();               // one row down (locks the piece if it cannot move)
  bool hardDrop();               // straight to the bottom and lock
  bool tick(uint32_t nowMs);     // gravity; true = the board changed
  void resumeAt(uint32_t nowMs) { lastFall_ = nowMs; }   // after a pause: gravity starts again from now

  bool over() const { return over_; }
  uint32_t score() const { return score_; }
  uint32_t lines() const { return lines_; }
  uint32_t level() const { return lines_ / 10; }
  uint32_t gravityMs() const;

  // Board (with frame) at (x, y): COLS*cell x ROWS*cell pixels inside the frame.
  void drawBoard(bhlmap::MapCursor& gfx, int16_t x, int16_t y, int cell = CELL) const;
  // Next piece preview in a 4x4 cell box at (x, y).
  void drawNext(bhlmap::MapCursor& gfx, int16_t x, int16_t y, int cell = CELL) const;

 private:
  bool fits(int type, int rot, int x, int y) const;
  bool move(int dx, int dy);
  void lock();
  void spawn();
  int clearLines();
  int nextFromBag();
  uint32_t random();

  uint8_t board_[ROWS][COLS] = {};
  int type_ = 0, rot_ = 0, x_ = 0, y_ = 0;
  int next_ = 0;
  uint8_t bag_[7] = {};
  int bagPos_ = 7;
  uint32_t rng_ = 1;
  uint32_t score_ = 0, lines_ = 0;
  uint32_t lastFall_ = 0;
  bool over_ = false;
};

}  // namespace tetris
