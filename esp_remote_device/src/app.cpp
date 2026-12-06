#include "app.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ui {

namespace {
const int TILE_COUNT = 5;
const char* const TILE_TITLE[TILE_COUNT] = {"NAWIGACJA", "TEREN", "TETRIS", "GPS", "EKRAN"};

// difference of two angles in degrees, 0..180
float angleDiff(float a, float b) {
  float d = fabsf(fmodf(a - b, 360.0f));
  return d > 180.0f ? 360.0f - d : d;
}
}  // namespace

const char* keyName(Key k) {
  switch (k) {
    case Key::Left: return "LEFT";
    case Key::Right: return "RIGHT";
    case Key::Press: return "PRESS";
    case Key::Hold: return "HOLD";
    case Key::Back: return "BACK (B1)";
    case Key::Action: return "ACTION (B2)";
  }
  return "?";
}

App::App(bhlmap::MapImage& image, bhlmap::MapCursor& gfx, const Config& cfg)
    : img_(image), gfx_(gfx), cfg_(cfg), orient_(cfg.orientation & 3) {
  gpsOn_ = cfg.gpsOnAtStart;
  // our position: always the navigation arrow ("ptaszek"), big enough to see on the map
  gfx_.setStyle(bhlmap::CursorStyle::Arrow);
  gfx_.setSize(cfg.cursorSize);
  lastLat_ = viewLat_ = cfg.homeLat;
  lastLon_ = viewLon_ = cfg.homeLon;
}

void App::begin(uint32_t nowMs, uint32_t seed) {
  (void)nowMs;
  seed_ = seed;
  applyOrientation();
  open(Screen::Menu);
}

void App::applyOrientation() {
  if (portrait()) img_.setSize(128, 296);
  else img_.setSize(296, 128);
}

void App::request(Refresh r) {
  if ((uint8_t)r > (uint8_t)pending_) pending_ = r;
}

double App::gpsLoraDiffM() const {
  if (!(gpsOn_ && gps_.fix && loraPos_.valid)) return -1;
  return bhlmap::geo::distance(gps_.lat, gps_.lon, loraPos_.lat, loraPos_.lon);
}

bool App::gpsSuspect() const {
  if (!(gpsOn_ && gps_.fix)) return false;
  if (jumpUntilMs_ && (int32_t)(nowMs_ - jumpUntilMs_) < 0) return true;   // recent impossible jump
  double d = gpsLoraDiffM();
  return d >= 0 && d > cfg_.gpsLoraMaxDiffM;   // GPS and the bunkers disagree
}

PosSource App::positionSource() const {
  if (gpsUsable()) return PosSource::Gps;
  if (loraPos_.valid) return PosSource::Lora;
  return PosSource::Last;
}

void App::myPosition(double& lat, double& lon) const {
  switch (positionSource()) {
    case PosSource::Gps:   // 1) GPS (fix, not suspected of jamming / spoofing)
      lat = gps_.lat;
      lon = gps_.lon;
      break;
    case PosSource::Lora:   // 2) LoRa bunkers (RSSI trilateration)
      lat = loraPos_.lat;
      lon = loraPos_.lon;
      break;
    case PosSource::Last:   // 3) last trusted / start position
      lat = lastLat_;
      lon = lastLon_;
      break;
  }
}

void App::noteSuspect() {
  bool s = gpsSuspect();
  if (s == lastSuspect_) return;
  lastSuspect_ = s;
  if (screen_ == Screen::Menu || isMap()) request(Refresh::Partial);   // status text / position source changed
}

void App::centreOnMe() { myPosition(viewLat_, viewLon_); }

void App::pan(int dx, int dy) {
  uint8_t z = img_.zoom();
  if (!z) return;
  double px, py;
  bhlmap::geo::toPixel(viewLat_, viewLon_, z, px, py);
  bhlmap::geo::fromPixel(px + dx, py + dy, z, viewLat_, viewLon_);
}

const char* App::encModeName(EncMode m) {
  switch (m) {
    case EncMode::Horizontal: return "POZIOMO";
    case EncMode::Vertical: return "PIONOWO";
    case EncMode::Zoom: return "ZOOM";
  }
  return "?";
}

void App::zoomStep(int dir) {
  uint8_t cur = wantZoom_ ? wantZoom_ : img_.zoom();
  int idx = -1;
  for (int i = 0; i < cfg_.zoomCount; i++)
    if (cfg_.zooms[i] == cur) idx = i;
  if (idx < 0) return;
  idx += dir;
  if (idx < 0 || idx >= cfg_.zoomCount) return;   // already the closest / furthest level
  wantZoom_ = cfg_.zooms[idx];
}

void App::newGame(uint32_t nowMs) {
  seed_ = seed_ * 1664525u + 1013904223u + nowMs;
  game_.reset(seed_, nowMs);
  gameStarted_ = true;
}

void App::open(Screen s) {
  screen_ = s;
  panAt_ = 0;
  overlay_ = false;
  if (isMap()) {
    centreOnMe();
    follow_ = tracking();   // with GPS / LoRa the map follows us until it is moved by hand
  }
  if (s == Screen::Tetris && (!gameStarted_ || game_.over())) newGame(0);
  request(Refresh::Full);   // new screen: full refresh, no ghosting from the previous one
}

// ---------------------------------------------------------------- option tiles
int App::items(Item* out) const {
  int n = 0;
  if (isMap()) {
    out[n++] = Item::Resume;
    if (tracking()) out[n++] = Item::MyPosition;
    out[n++] = Item::EncoderMode;
    out[n++] = Item::Exit;
  } else if (screen_ == Screen::Tetris) {
    if (!game_.over()) out[n++] = Item::Resume;
    out[n++] = Item::NewGame;
    out[n++] = Item::Exit;
  }
  return n;
}

void App::openOptions() {
  overlay_ = true;
  overlayIndex_ = 0;
  panAt_ = 0;
  request(Refresh::Partial);
}

void App::closeOptions(uint32_t nowMs) {
  overlay_ = false;
  if (screen_ == Screen::Tetris) game_.resumeAt(nowMs);   // no instant drop after the pause
  request(Refresh::Partial);
}

void App::choose(Item it, uint32_t nowMs) {
  switch (it) {
    case Item::Resume: closeOptions(nowMs); break;
    case Item::MyPosition:
      centreOnMe();
      follow_ = true;
      closeOptions(nowMs);
      break;
    case Item::EncoderMode:   // POZIOMO -> PIONOWO -> ZOOM (only with more zoom levels) -> POZIOMO
      if (encMode_ == EncMode::Horizontal) encMode_ = EncMode::Vertical;
      else if (encMode_ == EncMode::Vertical && cfg_.zoomCount > 1) encMode_ = EncMode::Zoom;
      else encMode_ = EncMode::Horizontal;
      closeOptions(nowMs);
      break;
    case Item::Exit: open(Screen::Menu); break;
    case Item::NewGame:
      newGame(nowMs);
      overlay_ = false;
      request(Refresh::Full);
      break;
  }
}

void App::optionsKey(Key k, uint32_t nowMs) {
  Item list[MAX_ITEMS];
  int n = items(list);
  if (overlayIndex_ >= n) overlayIndex_ = 0;
  switch (k) {
    case Key::Left:
    case Key::Right:
      overlayIndex_ = (overlayIndex_ + (k == Key::Right ? 1 : n - 1)) % n;
      request(Refresh::Partial);
      break;
    case Key::Press:
    case Key::Action: choose(list[overlayIndex_], nowMs); break;
    case Key::Hold:   // close = back to the screen (after game over there is nothing to go back to)
      if (!(screen_ == Screen::Tetris && game_.over())) closeOptions(nowMs);
      break;
    case Key::Back: open(Screen::Menu); break;
  }
}

// ---------------------------------------------------------------- input
void App::onKey(Key k, uint32_t nowMs) {
  if (overlay_) {
    optionsKey(k, nowMs);
    return;
  }
  switch (screen_) {
    case Screen::Menu:
      if (k == Key::Left || k == Key::Right) {
        menuIndex_ = (menuIndex_ + (k == Key::Right ? 1 : TILE_COUNT - 1)) % TILE_COUNT;
        request(Refresh::Partial);
      } else if (k == Key::Press || k == Key::Action) {
        switch (menuIndex_) {
          case 0: open(Screen::Navigation); break;
          case 1: open(Screen::Terrain); break;
          case 2: open(Screen::Tetris); break;
          case 3:
            gpsOn_ = !gpsOn_;
            gps_ = GpsState();   // new session: no fix, no jump history
            everFix_ = hasPrevFix_ = false;
            jumpUntilMs_ = 0;
            lastSuspect_ = false;
            request(Refresh::Partial);
            break;
          case 4:
            orient_ = (uint8_t)((orient_ + 1) & 3);   // POZIOMO -> PIONOWO -> POZIOMO 180 -> PIONOWO 180
            applyOrientation();                       // the caller sets the panel (and saves the setting)
            request(Refresh::Full);
            break;
        }
      }
      break;

    case Screen::Navigation:
    case Screen::Terrain:
      if (k == Key::Left || k == Key::Right) {
        int dir = k == Key::Right ? 1 : -1;
        if (encMode_ == EncMode::Zoom) {
          zoomStep(dir);   // right = closer (more detail), left = further
        } else {
          if (encMode_ == EncMode::Vertical) pan(0, dir * cfg_.panPixels);
          else pan(dir * cfg_.panPixels, 0);
          follow_ = false;
        }
        panAt_ = nowMs ? nowMs : 1;   // redraw once the encoder stops (see tick)
      } else if (k == Key::Press) {
        openOptions();
      } else if (k == Key::Hold) {   // shortcut: change the encoder mode without the options menu
        if (encMode_ == EncMode::Horizontal) encMode_ = EncMode::Vertical;
        else if (encMode_ == EncMode::Vertical && cfg_.zoomCount > 1) encMode_ = EncMode::Zoom;
        else encMode_ = EncMode::Horizontal;
        request(Refresh::Partial);   // the status line shows ENK: POZIOMO / PIONOWO / ZOOM
      } else if (k == Key::Action && tracking()) {
        centreOnMe();
        follow_ = true;
        panAt_ = 0;
        request(Refresh::Partial);
      } else if (k == Key::Back) {
        open(Screen::Menu);
      }
      break;

    case Screen::Tetris: {
      if (k == Key::Back) {
        open(Screen::Menu);   // the game waits paused until we come back
        break;
      }
      if (k == Key::Hold) {
        openOptions();        // pause
        break;
      }
      bool changed = false;
      if (k == Key::Left) changed = game_.left();
      else if (k == Key::Right) changed = game_.right();
      else if (k == Key::Press) changed = game_.rotate();
      else if (k == Key::Action) changed = game_.hardDrop();
      if (changed && game_.over()) openOptions();   // game over: NOWA GRA | MENU
      else if (changed) request(Refresh::Partial);
      break;
    }
  }
}

void App::tick(uint32_t nowMs) {
  nowMs_ = nowMs;
  noteSuspect();   // the jump hold time may have run out
  if (isMap() && panAt_ && nowMs - panAt_ >= cfg_.panSettleMs) {
    panAt_ = 0;
    request(Refresh::Partial);
  }
  if (screen_ == Screen::Tetris && gameStarted_ && !overlay_ && game_.tick(nowMs)) {
    if (game_.over()) openOptions();
    else request(Refresh::Partial);
  }
}

void App::setGps(const GpsState& gps, uint32_t nowMs) {
  nowMs_ = nowMs;
  if (!gpsOn_) return;   // ignore data after the GPS was switched off
  bool hadFix = gps_.fix;
  if (gps.fix) {
    // jump check: a person (or a car) cannot move faster than gpsMaxSpeedMs - a sudden jump of the
    // GPS position is a sign of spoofing (or of a module recovering from jamming)
    if (hasPrevFix_) {
      double dt = (nowMs - prevFixMs_) / 1000.0;
      double d = bhlmap::geo::distance(gps.lat, gps.lon, prevFixLat_, prevFixLon_);
      if (d > 50.0 && d > cfg_.gpsMaxSpeedMs * (dt > 1.0 ? dt : 1.0)) {
        jumpUntilMs_ = nowMs + cfg_.gpsSuspectHoldMs;
        if (!jumpUntilMs_) jumpUntilMs_ = 1;
      }
    }
    hasPrevFix_ = true;
    prevFixLat_ = gps.lat;
    prevFixLon_ = gps.lon;
    prevFixMs_ = nowMs;
    everFix_ = true;
  }
  gps_ = gps;
  if (gpsUsable()) {
    lastLat_ = gps.lat;
    lastLon_ = gps.lon;
  }
  noteSuspect();

  if (screen_ == Screen::Menu) {
    if (gps.fix != hadFix) request(Refresh::Partial);   // GPS tile shows the fix state
    return;
  }
  if (!isMap() || !cfg_.mapOk || panAt_) return;

  bool fix = gpsUsable();   // same meaning as drawnFix_ (a suspected fix is not drawn)
  float heading = fix && gps.headingDeg >= 0 ? gps.headingDeg : -1.0f;
  bool redraw = fix != drawnFix_ || (heading < 0) != (drawnHeadingDeg_ < 0) ||
                (heading >= 0 && angleDiff(heading, drawnHeadingDeg_) > 30.0f);
  if (fix) {
    double mpp = bhlmap::geo::metersPerPixel(gps.lat, img_.zoom());
    double movedPx = bhlmap::geo::distance(gps.lat, gps.lon, drawnMeLat_, drawnMeLon_) / mpp;
    if (movedPx >= cfg_.gpsRedrawPx) redraw = true;
  }
  if (redraw) request(Refresh::Partial);
}

int App::loraIncidents() const {
  if (!cfg_.lora) return 0;
  int n = 0;
  const bunker::Beacon* b = cfg_.lora->beacons();
  for (int i = 0; i < bunker::Tracker::capacity(); i++)
    if (b[i].used && loraNowUs_ - b[i].lastSeenUs <= bunker::BEACON_TIMEOUT_US) n += b[i].nInc;
  return n;
}

void App::setLora(const bunker::Position& pos, int64_t nowUs) {
  bunker::Position old = loraPos_;
  loraPos_ = pos;
  loraNowUs_ = nowUs;
  if (pos.valid && !gpsUsable()) {   // LoRa is our position source now
    lastLat_ = pos.lat;
    lastLon_ = pos.lon;
  }
  noteSuspect();   // GPS vs LoRa comparison may have changed
  if (!isMap() || !cfg_.mapOk || panAt_ || overlay_) return;
  int beacons = cfg_.lora ? cfg_.lora->activeCount(nowUs) : 0;
  bool redraw = beacons != drawnLoraBeacons_ || loraIncidents() != drawnLoraIncidents_ || pos.valid != drawnLoraValid_;
  if (pos.valid && old.valid && !gpsUsable()) {   // our LoRa position moved enough
    double mpp = bhlmap::geo::metersPerPixel(pos.lat, img_.zoom());
    if (bhlmap::geo::distance(pos.lat, pos.lon, drawnMeLat_, drawnMeLon_) / mpp >= cfg_.gpsRedrawPx) redraw = true;
  }
  if (redraw) request(Refresh::Partial);
}

void App::setBaro(const BaroState& baro) {
  baro_ = baro;
  if (!isMap() || !cfg_.mapOk || panAt_ || overlay_) return;
  // e-paper: redraw only for a visible change (1 hPa ~ 8 m of altitude), not for sensor noise
  int bucket = baro.hasTrend ? (int)lroundf(baro.change3h * 2.0f) : 0;
  if (baro.valid != drawnBaroValid_ || baro.hasTrend != drawnTrend_ || bucket != drawnTrendBucket_ ||
      (baro.valid && fabsf(baro.hPa - drawnHPa_) >= 1.0f))
    request(Refresh::Partial);
}

// Bunkers (square + number), their incidents (cross + name) and - with fewer than 3 bunkers,
// when there is no position yet - a circle at the estimated distance around each bunker.
void App::drawLora() {
  if (!cfg_.lora) return;
  const bunker::Beacon* all = cfg_.lora->beacons();
  int active = cfg_.lora->activeCount(loraNowUs_);
  gfx_.setEdgeIndicator(false);   // no edge arrows for these (would clutter the screen edges)
  double mpp = bhlmap::geo::metersPerPixel(viewLat_, img_.zoom());
  for (int i = 0; i < bunker::Tracker::capacity(); i++) {
    const bunker::Beacon& b = all[i];
    if (!b.used || loraNowUs_ - b.lastSeenUs > bunker::BEACON_TIMEOUT_US) continue;
    char label[16];
    int16_t x, y;
    for (int k = 0; k < b.nInc; k++) {   // incidents
      double la, lo;
      b.incidentLatLon(k, la, lo);
      if (gfx_.drawMarker(la, lo, bhlmap::MarkerStyle::Cross) && img_.toScreen(la, lo, x, y))
        gfx_.text(x + 8, y - 3, bunker::incidentShort(b.inc[k].type));
    }
    if (active < 3 && !loraPos_.valid && b.active(loraNowUs_)) {   // distance circle
      double r = cfg_.lora->distance(b) / mpp;
      if (r > 3 && r < 600) {   // the bunker itself may be off-screen
        double fx, fy;
        img_.toScreenF(b.lat(), b.lon(), fx, fy);
        gfx_.circle((int16_t)fx, (int16_t)fy, (int16_t)r, true);
      }
    }
    if (gfx_.drawMarker(b.lat(), b.lon(), bhlmap::MarkerStyle::Square) && img_.toScreen(b.lat(), b.lon(), x, y)) {
      snprintf(label, sizeof(label), "B%u", b.id);
      gfx_.text(x + 9, y - 3, label);
    }
  }
  gfx_.setEdgeIndicator(true);
  drawnLoraBeacons_ = active;
  drawnLoraIncidents_ = loraIncidents();
  drawnLoraValid_ = loraPos_.valid;
}

// ---------------------------------------------------------------- drawing
Refresh App::render() {
  if (pending_ == Refresh::None) return Refresh::None;
  switch (screen_) {
    case Screen::Menu: drawMenu(); break;
    case Screen::Navigation:
    case Screen::Terrain: drawMap(); break;
    case Screen::Tetris: drawTetris(); break;
  }
  if (overlay_) drawOptions();
  Refresh r = pending_;
  pending_ = Refresh::None;
  if (r == Refresh::Partial && ++partials_ > cfg_.maxPartials) r = Refresh::Full;
  if (r == Refresh::Full) partials_ = 0;
  return r;
}

void App::gpsStatusText(char* out, int size) const {
  if (!gpsOn_) snprintf(out, size, "GPS WYL");
  else if (gps_.fix && gpsSuspect()) snprintf(out, size, "GPS ZAKLOCONY");
  else if (gps_.fix) snprintf(out, size, "GPS %d SAT", gps_.satellites);
  else if (everFix_) snprintf(out, size, "GPS UTRACONY");
  else snprintf(out, size, "SZUKAM GPS");
}

// Tile: frame (or black when selected), title and a smaller line under it.
void App::drawCard(int16_t x, int16_t y, int16_t w, int16_t h, const char* title, uint8_t titleScale,
                   const char* sub, bool sel) {
  gfx_.fillRect(x, y, w, h, true);
  if (!sel) gfx_.fillRect(x + 1, y + 1, w - 2, h - 2, false);   // 1 px frame
  int16_t th = 7 * titleScale, gap = titleScale > 1 ? 8 : 5;
  int16_t total = sub && *sub ? th + gap + 7 : th;
  int16_t ty = y + (h - total) / 2;
  gfx_.text(x + (w - bhlmap::MapCursor::textWidth(title, titleScale)) / 2, ty, title, titleScale, sel);
  if (sub && *sub) gfx_.text(x + (w - bhlmap::MapCursor::textWidth(sub)) / 2, ty + th + gap, sub, 1, sel);
}

// Landscape: row 1 NAWIGACJA | TEREN, row 2 TETRIS | GPS | EKRAN. Portrait: one column.
void App::drawMenu() {
  static const char* const ORIENT_NAME[4] = {"POZIOMO", "PIONOWO", "POZIOMO 180", "PIONOWO 180"};
  img_.clear();
  const int16_t gap = 4;
  for (int i = 0; i < TILE_COUNT; i++) {
    int16_t x, y, w, h;
    if (portrait()) {
      w = img_.width() - 2 * gap;
      h = (img_.height() - (TILE_COUNT + 1) * gap) / TILE_COUNT;
      x = gap;
      y = gap + i * (h + gap);
    } else {
      int row = i < 2 ? 0 : 1, col = i < 2 ? i : i - 2, cols = row == 0 ? 2 : 3;
      w = (img_.width() - (cols + 1) * gap) / cols;
      h = (img_.height() - 3 * gap) / 2;
      x = gap + col * (w + gap);
      y = gap + row * (h + gap);
    }
    char title[16], sub[24];
    snprintf(title, sizeof(title), "%s", TILE_TITLE[i]);
    switch (i) {
      case 0: snprintf(sub, sizeof(sub), "DROGI I CEL"); break;
      case 1: snprintf(sub, sizeof(sub), "MAPA POZIOMIC"); break;
      case 2: snprintf(sub, sizeof(sub), "GRA"); break;
      case 3:
        snprintf(title, sizeof(title), "GPS %s", gpsOn_ ? "ON" : "OFF");
        if (!gpsOn_) snprintf(sub, sizeof(sub), "WYLACZONY");
        else if (gps_.fix && gpsSuspect()) snprintf(sub, sizeof(sub), "ZAKLOCONY");
        else if (gps_.fix) snprintf(sub, sizeof(sub), "FIX - %d SAT", gps_.satellites);
        else if (everFix_) snprintf(sub, sizeof(sub), "UTRACONY");
        else snprintf(sub, sizeof(sub), "SZUKAM");
        break;
      default: snprintf(sub, sizeof(sub), "%s", ORIENT_NAME[orient_ & 3]); break;
    }
    drawCard(x, y, w, h, title, 2, sub, i == menuIndex_);
  }
}

void App::drawOptions() {
  Item list[MAX_ITEMS];
  int n = items(list);
  if (overlayIndex_ >= n) overlayIndex_ = 0;

  const char* title = isMap() ? "OPCJE" : game_.over() ? "KONIEC GRY" : "PAUZA";
  char score[24] = "";
  if (screen_ == Screen::Tetris && game_.over()) snprintf(score, sizeof(score), "WYNIK %lu", (unsigned long)game_.score());

  // landscape: tiles in a row; portrait (narrow): tiles in a column
  bool column = portrait();
  const int16_t gap = 5;
  int16_t tw = column ? img_.width() - 24 : 66, th = column ? 34 : 40;
  int16_t head = score[0] ? 32 : 22;
  int16_t pw = column ? tw + 12 : n * tw + (n - 1) * gap + 12;
  int16_t ph = column ? head + n * th + (n - 1) * gap + 8 : head + th + 12;
  int16_t px = (img_.width() - pw) / 2, py = (img_.height() - ph) / 2 - (column ? 12 : 0);
  gfx_.fillRect(px - 2, py - 2, pw + 4, ph + 4, false);   // white margin around the panel
  gfx_.fillRect(px, py, pw, ph, true);
  gfx_.fillRect(px + 2, py + 2, pw - 4, ph - 4, false);   // 2 px frame
  gfx_.text(px + (pw - bhlmap::MapCursor::textWidth(title)) / 2, py + 6, title);
  if (score[0]) gfx_.text(px + (pw - bhlmap::MapCursor::textWidth(score)) / 2, py + 17, score);

  for (int i = 0; i < n; i++) {
    const char* t = "";
    const char* s = "";
    switch (list[i]) {
      case Item::Resume:
        t = screen_ == Screen::Tetris ? "GRAJ" : "WROC";
        s = screen_ == Screen::Tetris ? "DALEJ" : "DO MAPY";
        break;
      case Item::MyPosition: t = "MOJA"; s = "POZYCJA"; break;
      case Item::EncoderMode: t = "ENKODER"; s = encModeName(encMode_); break;
      case Item::Exit: t = "MENU"; s = "WYJSCIE"; break;
      case Item::NewGame: t = "NOWA"; s = "GRA"; break;
    }
    int16_t x = column ? px + 6 : px + 6 + i * (tw + gap);
    int16_t y = column ? py + head + i * (th + gap) : py + head;
    drawCard(x, y, tw, th, t, 1, s, i == overlayIndex_);
  }
  bool over = screen_ == Screen::Tetris && game_.over();
  int16_t hy = py + ph + 6;
  if (column || over) {   // narrow: one hint per line
    gfx_.text((img_.width() - bhlmap::MapCursor::textWidth("KLIK: OK")) / 2, hy, "KLIK: OK");
    if (!over) gfx_.text((img_.width() - bhlmap::MapCursor::textWidth("TRZYMAJ: ZAMKNIJ")) / 2, hy + 11, "TRZYMAJ: ZAMKNIJ");
  } else {
    const char* hint = "KLIK: OK   PRZYTRZYMAJ: ZAMKNIJ";
    gfx_.text((img_.width() - bhlmap::MapCursor::textWidth(hint)) / 2, hy, hint);
  }
}

// Text broken into lines at spaces so it fits maxW; returns the y below the last line.
int16_t App::textWrapped(int16_t x, int16_t y, int16_t maxW, const char* str, bool center) {
  char line[48];
  const char* p = str;
  while (*p) {
    int maxChars = (maxW + 1) / 6, len = (int)strlen(p), take = len;
    if (take > maxChars) {   // break at the last space that fits
      take = maxChars;
      while (take > 0 && p[take] != ' ') take--;
      if (take == 0) take = maxChars;
    }
    if (take > (int)sizeof(line) - 1) take = sizeof(line) - 1;
    memcpy(line, p, take);
    line[take] = 0;
    int16_t w = bhlmap::MapCursor::textWidth(line);
    gfx_.text(center ? x + (maxW - w) / 2 : x, y, line);
    y += 11;
    p += take;
    while (*p == ' ') p++;
  }
  return y;
}

void App::drawMessage(const char* line1, const char* line2) {
  img_.clear();
  uint8_t s = bhlmap::MapCursor::textWidth(line1, 2) <= img_.width() - 20 ? 2 : 1;
  gfx_.text(10, 30, line1, s);
  textWrapped(10, 60, img_.width() - 20, line2, false);
  gfx_.text(10, img_.height() - 14, "B1: MENU", 1);
}

void App::drawMap() {
  bool nav = screen_ == Screen::Navigation;
  if (!cfg_.mapOk) {
    if (cfg_.sdOk) drawMessage("BRAK MAPY", "WGRAJ PLIKI .BIN NA KARTE SD");
    else drawMessage("BRAK KARTY SD", "SPRAWDZ KARTE / FAT32");
    return;
  }

  double meLat, meLon;
  myPosition(meLat, meLon);
  if (follow_) centreOnMe();

  // zoom chosen with the encoder: open the files of that level (on failure stay at the old one)
  uint8_t prevZoom = img_.zoom();
  if (wantZoom_ && wantZoom_ != prevZoom && cfg_.setZoom && !cfg_.setZoom(cfg_.zoomCtx, wantZoom_)) {
    wantZoom_ = 0;
    if (prevZoom) cfg_.setZoom(cfg_.zoomCtx, prevZoom);   // back to the level that worked
  }
  if (wantZoom_ == img_.zoom()) wantZoom_ = 0;

  img_.setLayers(nav ? cfg_.navLayers : cfg_.terrainLayers);
  bhlmap::Status st = img_.load(viewLat_, viewLon_);
  // SD read error, or the files are closed after a failed recovery: mount the card again and retry
  bool storageError = st == bhlmap::Status::IoError || st == bhlmap::Status::NotOpen;
  if (storageError && cfg_.recoverStorage && cfg_.recoverStorage(cfg_.recoverCtx))
    st = img_.load(viewLat_, viewLon_);   // second try after the SD card was mounted again

  if (nav && cfg_.hasTarget) {
    gfx_.drawMarker(cfg_.targetLat, cfg_.targetLon, bhlmap::MarkerStyle::Flag);
    float brg = (float)bhlmap::geo::bearing(meLat, meLon, cfg_.targetLat, cfg_.targetLon);
    // compass: top-right; in portrait below the labels (the screen is too narrow for both)
    int16_t cy = portrait() ? 66 : 18;
    gfx_.drawDirectionArrow(img_.width() - 18, cy, 12, brg);
    gfx_.text(img_.width() - 18 - bhlmap::MapCursor::textWidth("CEL") / 2, cy + 18, "CEL");   // not our arrow
  }

  drawLora();

  // our position: arrow when the GPS knows the direction of travel, otherwise a dot
  bool fix = gpsUsable();   // a suspected GPS gives neither position nor direction
  float heading = fix && gps_.headingDeg >= 0 ? gps_.headingDeg : -1.0f;
  if (heading >= 0) lastHeading_ = heading;
  gfx_.draw(meLat, meLon, lastHeading_);   // arrow: direction of travel (north until it is known)
  drawnMeLat_ = meLat;
  drawnMeLon_ = meLon;
  drawnFix_ = fix;
  drawnHeadingDeg_ = heading;

  // labels
  char line[32];
  gfx_.text(3, 3, nav ? "NAWIGACJA" : "TEREN");
  gpsStatusText(line, sizeof(line));
  gfx_.text(3, 14, line);
  snprintf(line, sizeof(line), "ENK: %s Z%u", encModeName(encMode_), img_.zoom());
  gfx_.text(3, 25, line);
  gfx_.text(3, 36, "KLIK: OPCJE");
  if (cfg_.lora) {
    int n = cfg_.lora->activeCount(loraNowUs_);
    // (the font has no brackets or '?': they would be blank)
    if (loraPos_.valid && !fix) snprintf(line, sizeof(line), "LORA: POZYCJA Z %d", n);
    else snprintf(line, sizeof(line), "LORA: %d BUNKR%s", n, n == 1 ? "" : (n >= 2 && n <= 4) ? "Y" : "OW");
    gfx_.text(3, 47, line);
  }
  // barometer (the font has no '+': rising / falling in words). Short lines: in portrait the compass is on the right.
  drawnBaroValid_ = baro_.valid;
  drawnTrend_ = baro_.hasTrend;
  drawnTrendBucket_ = baro_.hasTrend ? (int)lroundf(baro_.change3h * 2.0f) : 0;
  if (baro_.valid) {
    drawnHPa_ = baro_.hPa;
    snprintf(line, sizeof(line), "%d HPA %d m", (int)lroundf(baro_.hPa), (int)lroundf(baro_.altM));
    gfx_.text(3, 58, line);
    if (baro_.hasTrend) {
      float c = baro_.change3h;
      if (fabsf(c) < 0.5f) snprintf(line, sizeof(line), "CISN. STALE");
      else snprintf(line, sizeof(line), "%s %.1f/3H", c < 0 ? "SPADA" : "ROSNIE", fabsf(c));
      gfx_.text(3, 69, line);
      if (c <= -STORM_DROP_HPA) gfx_.text(3, 80, "UWAGA: BURZA");
    }
  }

  int16_t by = img_.height() - 10;
  if (nav && cfg_.hasTarget) {
    double dist = bhlmap::geo::distance(meLat, meLon, cfg_.targetLat, cfg_.targetLon);
    if (dist < 1000) snprintf(line, sizeof(line), "CEL %d m", (int)dist);
    else snprintf(line, sizeof(line), "CEL %.1f km", dist / 1000.0);
    gfx_.text(3, by, line);
  }
  if (tracking()) {
    const char* hint = follow_ ? "SLEDZE POZYCJE" : "B2: MOJA POZYCJA";
    int16_t hy = portrait() ? by - 11 : by;   // portrait: own line above the distance
    gfx_.text(img_.width() - 3 - bhlmap::MapCursor::textWidth(hint), hy, hint);
  }
  if (bhlmap::isError(st)) {   // e.g. SD read error: say why (details in the serial log of map_tiles)
    int16_t cy = img_.height() / 2 - 14;
    gfx_.text((img_.width() - bhlmap::MapCursor::textWidth("BLAD MAPY")) / 2, cy, "BLAD MAPY", 1);
    textWrapped(4, cy + 14, img_.width() - 8, bhlmap::statusText(st), true);
  }
}

void App::drawTetris() {
  img_.clear();
  char v[24];
  if (portrait()) {
    // 128x296: score and next piece on top, a bigger board below (11 px cells)
    const int cell = 11;
    const int16_t bw = tetris::COLS * cell, bx = (img_.width() - bw) / 2, byy = 70;
    gfx_.text(4, 4, "WYNIK");
    snprintf(v, sizeof(v), "%lu", (unsigned long)game_.score());
    gfx_.text(4, 14, v, 2);
    snprintf(v, sizeof(v), "LINIE %lu", (unsigned long)game_.lines());
    gfx_.text(4, 36, v);
    snprintf(v, sizeof(v), "POZIOM %lu", (unsigned long)game_.level());
    gfx_.text(4, 48, v);
    gfx_.text(92, 4, "NAST");
    game_.drawNext(gfx_, 92, 16, 7);
    game_.drawBoard(gfx_, bx, byy, cell);
    return;
  }

  const int16_t bw = tetris::COLS * tetris::CELL;
  const int16_t bx = (img_.width() - bw) / 2, byy = 4;
  game_.drawBoard(gfx_, bx, byy);

  // left: title and controls
  gfx_.text(8, 6, "TETRIS", 2);
  gfx_.text(8, 36, "ENK   RUCH");
  gfx_.text(8, 48, "KLIK  OBROT");
  gfx_.text(8, 60, "B2    ZRZUT");
  gfx_.text(8, 72, "TRZYMAJ");
  gfx_.text(8, 82, "ENK   PAUZA");
  gfx_.text(8, 96, "B1    MENU");

  // right: score, lines, level, next piece
  const int16_t rx = bx + bw + 12;
  gfx_.text(rx, 6, "WYNIK");
  snprintf(v, sizeof(v), "%lu", (unsigned long)game_.score());
  gfx_.text(rx, 16, v, 2);
  gfx_.text(rx, 38, "LINIE");
  snprintf(v, sizeof(v), "%lu", (unsigned long)game_.lines());
  gfx_.text(rx + 40, 38, v);
  gfx_.text(rx, 50, "POZIOM");
  snprintf(v, sizeof(v), "%lu", (unsigned long)game_.level());
  gfx_.text(rx + 40, 50, v);
  gfx_.text(rx, 68, "NASTEPNY");
  game_.drawNext(gfx_, rx, 82);
}

}  // namespace ui
