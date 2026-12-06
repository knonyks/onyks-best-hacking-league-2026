// app - screens of the device (no ESP-IDF dependencies, testable on a PC).
//
//   MENU (tiles)   NAWIGACJA | TEREN
//                  TETRIS | GPS ON/OFF | EKRAN (orientation: POZIOMO / PIONOWO / POZIOMO 180 / PIONOWO 180)
//   In portrait (PIONOWO) the image is 128x296 and every screen uses a one-column layout.
//
// Everything can be done with the encoder alone; the two buttons are shortcuts.
//
//                  MENU                  NAWIGACJA / TEREN             TETRIS
//   turn           choose a tile         move the map / zoom           move the piece
//   click          open / toggle GPS     OPTIONS tiles                 rotate
//   hold (0.7 s)   -                     OPTIONS tiles                 PAUSE tiles
//   button 1       -                     back to the menu              back to the menu (game waits)
//   button 2       open / toggle GPS     my position (GPS on)          drop
//
// Option tiles (row of tiles over the screen; turn = choose, click = OK, hold = close, button 1 = menu):
//   map:    WROC | MOJA POZYCJA (GPS on) | ENKODER POZIOMO/PIONOWO/ZOOM | MENU
//   tetris: GRAJ DALEJ | NOWA GRA | MENU      (after game over: NOWA GRA | MENU)
//
// The app only draws into the MapImage buffer. The caller shows it on the display:
//   app.onKey(...); app.tick(now); app.setGps(...);
//   ui::Refresh r = app.render();          // None / Partial / Full
//   if (r != ui::Refresh::None) display.show(image) or display.showPartial(image);
#pragma once
#include <stdint.h>

#include "bunker_proto.h"
#include "map_cursor.h"
#include "map_tiles.h"
#include "tetris.h"

namespace ui {

// Left/Right = encoder turned, Press = encoder click, Hold = encoder held down,
// Back = button 1, Action = button 2
// Orientation (EKRAN tile): bit 0 = portrait, bit 1 = turned 180 degrees.
enum : uint8_t { ORIENT_LANDSCAPE = 0, ORIENT_PORTRAIT = 1, ORIENT_LANDSCAPE_180 = 2, ORIENT_PORTRAIT_180 = 3 };
inline bool isPortrait(uint8_t o) { return o & 1; }
inline bool isRotated180(uint8_t o) { return o & 2; }

enum class Key : uint8_t { Left, Right, Press, Hold, Back, Action };
enum class Refresh : uint8_t { None, Partial, Full };
enum class Screen : uint8_t { Menu, Navigation, Terrain, Tetris };

const char* keyName(Key k);

struct GpsState {
  bool enabled = false;      // GPS switched on in the menu (and the UART is running)
  bool fix = false;          // valid position
  double lat = 0, lon = 0;
  float headingDeg = -1;     // direction of travel, -1 = unknown / not moving
  int satellites = 0;
  float hdop = 0;            // 0 = unknown
};

// Barometer (BMP280): pressure, altitude and the 3 h trend (falling fast = storm coming).
struct BaroState {
  bool valid = false;
  float hPa = 0, tempC = 0, altM = 0;
  bool hasTrend = false;     // >= 1 h of history
  float change3h = 0;        // hPa per 3 h, negative = falling
};
static const float STORM_DROP_HPA = 3.0f;   // fall per 3 h that warns of a storm

// Where "my position" comes from (in order of preference).
enum class PosSource : uint8_t { Gps, Lora, Last };

struct Config {
  double homeLat = 0, homeLon = 0;       // our position until the first GPS fix
  bool hasTarget = false;                // navigation target (flag, compass, distance)
  double targetLat = 0, targetLon = 0;
  uint8_t navLayers = bhlmap::ROADS;     // layers of the "NAWIGACJA" screen
  uint8_t terrainLayers = bhlmap::TERRAIN;
  bool sdOk = false, mapOk = false;      // for the error message on the map screens
  int panPixels = 32;                    // map move per encoder step
  uint32_t panSettleMs = 300;            // redraw this long after the last encoder step
  int maxPartials = 8;                   // full refresh after this many partial ones (ghosting)
  bool gpsOnAtStart = false;             // GPS tile already ON after start-up (e.g. simulated GPS)
  int gpsRedrawPx = 12;                  // redraw the map when our position moved this many pixels
  uint8_t cursorSize = 11;               // size of our position arrow (px)
  // LoRa bunkers (beacons): drawn on the map with their incidents; their trilateration is our
  // position when the GPS has no fix. nullptr = no LoRa.
  const bunker::Tracker* lora = nullptr;
  // Called when the map cannot be read (SD error); true = storage is back, load the map again.
  bool (*recoverStorage)(void* ctx) = nullptr;
  void* recoverCtx = nullptr;
  // Zoom levels with map files on the card (ascending) and how to switch to one of them.
  uint8_t zooms[12] = {};
  int zoomCount = 0;
  bool (*setZoom)(void* ctx, uint8_t zoom) = nullptr;
  void* zoomCtx = nullptr;
  uint8_t orientation = 0;               // start orientation (ORIENT_*, e.g. saved in NVS)
  // GPS jamming / spoofing detection. A GPS fix is not trusted (position from the LoRa bunkers instead) when:
  //  - it differs from the LoRa trilateration by more than gpsLoraMaxDiffM (RSSI positions are rough:
  //    keep this well above their error), or
  //  - it jumped faster than gpsMaxSpeedMs between two fixes (then for gpsSuspectHoldMs).
  double gpsLoraMaxDiffM = 300.0;
  double gpsMaxSpeedMs = 70.0;
  uint32_t gpsSuspectHoldMs = 30000;
};

class App {
 public:
  App(bhlmap::MapImage& image, bhlmap::MapCursor& gfx, const Config& cfg);

  void begin(uint32_t nowMs, uint32_t seed);
  void onKey(Key k, uint32_t nowMs);
  void tick(uint32_t nowMs);
  void setGps(const GpsState& gps, uint32_t nowMs);
  // After LoRa packets: the trilateration result (valid or not) and the time of cfg.lora (us).
  void setLora(const bunker::Position& pos, int64_t nowUs);
  void setBaro(const BaroState& baro);

  // GPS switch from the menu tile - the caller starts/stops the GPS UART accordingly.
  bool gpsEnabled() const { return gpsOn_; }
  Screen screen() const { return screen_; }
  bool optionsOpen() const { return overlay_; }
  // Display orientation from the EKRAN tile (ORIENT_*). The app resizes the image itself;
  // the caller sets the panel: display.setPortrait(isPortrait(o)), display.setRotate180(isRotated180(o)).
  uint8_t orientation() const { return orient_; }

  // GPS has a fix but it is not trusted (jump, or disagrees with the LoRa bunkers) - jamming / spoofing?
  bool gpsSuspect() const;
  // Distance GPS <-> LoRa position [m], -1 when one of them is missing.
  double gpsLoraDiffM() const;
  PosSource positionSource() const;

  // If something changed: draws the current screen into the image and says how to refresh it.
  Refresh render();

 private:
  enum class Item : uint8_t { Resume, MyPosition, EncoderMode, Exit, NewGame };
  enum class EncMode : uint8_t { Horizontal, Vertical, Zoom };   // what turning the encoder does on a map
  static const int MAX_ITEMS = 4;

  void open(Screen s);
  void request(Refresh r);
  bool isMap() const { return screen_ == Screen::Navigation || screen_ == Screen::Terrain; }
  void myPosition(double& lat, double& lon) const;
  void centreOnMe();
  void pan(int dx, int dy);
  bool tracking() const { return gpsOn_ || loraPos_.valid; }   // some source of our position
  bool gpsUsable() const { return gpsOn_ && gps_.fix && !gpsSuspect(); }
  void noteSuspect();   // redraw when the trust in the GPS changes
  void drawLora();
  int loraIncidents() const;
  void newGame(uint32_t nowMs);
  void zoomStep(int dir);
  static const char* encModeName(EncMode m);

  // option tiles
  int items(Item* out) const;
  void openOptions();
  void closeOptions(uint32_t nowMs);
  void optionsKey(Key k, uint32_t nowMs);
  void choose(Item it, uint32_t nowMs);

  void drawCard(int16_t x, int16_t y, int16_t w, int16_t h, const char* title, uint8_t titleScale,
                const char* sub, bool selected);
  void drawMenu();
  void drawMap();
  void drawTetris();
  void drawOptions();
  void drawMessage(const char* line1, const char* line2);
  int16_t textWrapped(int16_t x, int16_t y, int16_t maxW, const char* str, bool center);
  void gpsStatusText(char* out, int size) const;

  bhlmap::MapImage& img_;
  bhlmap::MapCursor& gfx_;
  Config cfg_;

  Screen screen_ = Screen::Menu;
  int menuIndex_ = 0;
  Refresh pending_ = Refresh::None;
  int partials_ = 0;

  // option tiles over the map / tetris
  bool overlay_ = false;
  int overlayIndex_ = 0;

  uint8_t orient_ = ORIENT_LANDSCAPE;
  bool portrait() const { return isPortrait(orient_); }
  void applyOrientation();

  // GPS
  bool gpsOn_ = false;
  GpsState gps_;
  double lastLat_ = 0, lastLon_ = 0;     // last known position (home until the first fix)
  bool everFix_ = false;                 // had a fix since GPS ON (no fix now = lost, not searching)
  bool hasPrevFix_ = false;              // previous fix, for the jump check
  double prevFixLat_ = 0, prevFixLon_ = 0;
  uint32_t prevFixMs_ = 0;
  uint32_t jumpUntilMs_ = 0;             // GPS distrusted until then after a jump (0 = no)
  uint32_t nowMs_ = 0;
  bool lastSuspect_ = false;

  // LoRa
  bunker::Position loraPos_;
  int64_t loraNowUs_ = 0;
  int drawnLoraBeacons_ = -1, drawnLoraIncidents_ = -1;
  bool drawnLoraValid_ = false;

  // barometer
  BaroState baro_;
  float drawnHPa_ = 0;
  bool drawnBaroValid_ = false, drawnTrend_ = false;
  int drawnTrendBucket_ = 0;   // trend in 0.5 hPa steps (redraw when it changes)

  // map view
  double viewLat_ = 0, viewLon_ = 0;
  bool follow_ = false;                  // view follows the GPS position
  EncMode encMode_ = EncMode::Horizontal;
  uint8_t wantZoom_ = 0;                 // zoom chosen with the encoder (0 = keep the loaded one)
  uint32_t panAt_ = 0;                   // time of the last encoder step (0 = nothing waiting)
  double drawnMeLat_ = 0, drawnMeLon_ = 0;
  bool drawnFix_ = false;
  float drawnHeadingDeg_ = -1;           // heading of the drawn arrow (-1 = not known yet)
  float lastHeading_ = 0;                // last known direction of travel (arrow keeps it when we stop)

  // tetris
  tetris::Game game_;
  bool gameStarted_ = false;
  uint32_t seed_ = 1;
};

}  // namespace ui
