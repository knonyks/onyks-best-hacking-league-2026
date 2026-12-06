// gen_screens - renders the receiver screens (esp_remote_device/src/app.cpp) for the documentation.
// Runs the real UI code on a PC with the real map files and saves 1-bit PBM images
// (to_png.py turns them into the PNG figures used by the LaTeX documentation).
//
//   cd docs/figures
//   g++ -std=gnu++2a -O1 -I../../esp_libraries/map/tiles/src -I../../esp_libraries/map/cursor/src
//       -I../../esp_libraries/lora/bunker_lora/src -I../../esp_remote_device/src gen_screens.cpp
//       ../../esp_remote_device/src/app.cpp ../../esp_remote_device/src/tetris.cpp
//       ../../esp_libraries/lora/bunker_lora/src/bunker_proto.cpp
//       ../../esp_libraries/map/tiles/src/*.cpp ../../esp_libraries/map/cursor/src/*.cpp -o gen_screens
//   (one command line)
//   ./gen_screens ../../generate_nav_and_terrain/sdcard pbm && python3 to_png.py pbm .
#include <math.h>
#include <stdio.h>

#include <string>

#include "app.h"
#include "bunker_proto.h"

static bhlmap::MapImage image(296, 128);
static bhlmap::MapCursor gfx(image);
static std::string outDir;
static uint32_t now = 1000;

static void save(const char* name) {
  std::string path = outDir + "/" + name + ".pbm";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return;
  fprintf(f, "P4\n%d %d\n", image.width(), image.height());
  fwrite(image.buffer(), 1, image.bufferSize(), f);
  fclose(f);
  printf("%s (%dx%d)\n", path.c_str(), image.width(), image.height());
}

// draws the current screen (if anything changed) and saves it
static void shot(ui::App& app, const char* name) {
  app.tick(now);
  app.render();
  save(name);
}

static void key(ui::App& app, ui::Key k, int times = 1) {
  for (int i = 0; i < times; i++) {
    now += 100;
    app.onKey(k, now);
  }
  app.render();
}

// three bunkers around Plac Politechniki; RSSI as heard from (meLat, meLon)
static void fillLora(bunker::Tracker& t, double meLat, double meLon, int bunkers) {
  struct B {
    uint8_t id;
    double la, lo;
  } bs[] = {{1, 52.2190, 21.0110}, {2, 52.2165, 21.0150}, {3, 52.2200, 21.0160}};
  bunker::Incident inc1[] = {{bunker::INC_FIRE, 120, -35}, {bunker::INC_FLOOD, -40, 210}};
  bunker::Incident inc3[] = {{bunker::INC_GAS, -150, 60}};
  uint8_t buf[bunker::MAX_PAYLOAD];
  for (int rep = 0; rep < 5; rep++)
    for (int i = 0; i < bunkers; i++) {
      const B& b = bs[i];
      const bunker::Incident* inc = b.id == 1 ? inc1 : b.id == 3 ? inc3 : nullptr;
      uint8_t n = b.id == 1 ? 2 : b.id == 3 ? 1 : 0;
      size_t len = bunker::buildFrame(buf, b.id, (uint8_t)rep, (int32_t)llround(b.la * 1e7),
                                      (int32_t)llround(b.lo * 1e7), inc, n);
      double x, y;
      bunker::latLonToXY(meLat, meLon, b.la, b.lo, x, y);
      float rssi = (float)(t.model.rssiAt1m - 10 * t.model.pathLossN * log10(sqrt(x * x + y * y)));
      t.addPacket(buf, len, rssi, 1000000LL * rep);
    }
}

static ui::Config baseConfig(bool mapOk) {
  ui::Config c;
  c.homeLat = 52.217107;
  c.homeLon = 21.015304;
  c.hasTarget = true;
  c.targetLat = 52.2195;
  c.targetLon = 21.0110;
  c.sdOk = c.mapOk = mapOk;
  c.gpsOnAtStart = true;
  c.zooms[0] = 14;
  c.zoomCount = 1;
  return c;
}

static ui::GpsState gpsAt(double lat, double lon, float heading) {
  ui::GpsState g;
  g.enabled = true;
  g.fix = true;
  g.lat = lat;
  g.lon = lon;
  g.headingDeg = heading;
  g.satellites = 8;
  g.hdop = 1.2f;
  return g;
}

int main(int argc, char** argv) {
  std::string dir = argc > 1 ? argv[1] : ".";
  outDir = argc > 2 ? argv[2] : ".";
  bool mapOk = image.begin((dir + "/terrain_z14.bin").c_str(), (dir + "/roads_z14.bin").c_str()) ==
               bhlmap::Status::Ok;
  printf("map files: %s\n", mapOk ? "OK" : "MISSING");
  const int64_t loraNow = 5000000;

  // ---------------------------------------------------------------- landscape: GPS + LoRa + barometer
  {
    static bunker::Tracker lora;
    fillLora(lora, 52.2180, 21.0130, 3);
    ui::Config cfg = baseConfig(mapOk);
    cfg.lora = &lora;
    ui::App app(image, gfx, cfg);
    app.begin(now, 7);
    app.setGps(gpsAt(52.2180, 21.0130, 300), now);
    bunker::Position p;
    lora.position(loraNow, p);
    app.setLora(p, loraNow);
    ui::BaroState b;
    b.valid = true;
    b.hPa = 1004.6f;
    b.tempC = 6.5f;
    b.altM = 72;
    b.hasTrend = true;
    b.change3h = -3.4f;
    app.setBaro(b);
    shot(app, "menu");
    key(app, ui::Key::Press);   // NAWIGACJA
    shot(app, "nav");
    key(app, ui::Key::Press);   // option tiles
    shot(app, "nav_options");
    key(app, ui::Key::Back);    // menu
    key(app, ui::Key::Right);   // TEREN
    key(app, ui::Key::Press);
    shot(app, "terrain");
    key(app, ui::Key::Back);
    key(app, ui::Key::Right);   // TETRIS
    key(app, ui::Key::Press);
    for (int i = 0; i < 4; i++) {
      key(app, ui::Key::Left, i);
      key(app, ui::Key::Action);
    }
    key(app, ui::Key::Right, 2);
    shot(app, "tetris");
    key(app, ui::Key::Hold);
    shot(app, "tetris_pause");
  }

  // ---------------------------------------------------------------- GPS spoofed: 2 km off the LoRa position
  {
    static bunker::Tracker lora;
    fillLora(lora, 52.2180, 21.0130, 3);
    ui::Config cfg = baseConfig(mapOk);
    cfg.lora = &lora;
    ui::App app(image, gfx, cfg);
    app.begin(now, 7);
    bunker::Position p;
    lora.position(loraNow, p);
    app.setLora(p, loraNow);
    app.setGps(gpsAt(52.2350, 21.0400, 90), now);
    key(app, ui::Key::Press);
    shot(app, "nav_gps_suspect");
    printf("  gps suspect = %d, GPS<->LoRa %.0f m\n", app.gpsSuspect(), app.gpsLoraDiffM());
  }

  // ---------------------------------------------------------------- no GPS, 2 bunkers: distance circles
  {
    static bunker::Tracker lora;
    fillLora(lora, 52.2180, 21.0130, 2);
    ui::Config cfg = baseConfig(mapOk);
    cfg.lora = &lora;
    cfg.gpsOnAtStart = false;
    ui::App app(image, gfx, cfg);
    app.begin(now, 7);
    bunker::Position p;
    lora.position(loraNow, p);
    app.setLora(p, loraNow);
    key(app, ui::Key::Press);
    shot(app, "nav_two_bunkers");
  }

  // ---------------------------------------------------------------- portrait
  {
    static bunker::Tracker lora;
    fillLora(lora, 52.2180, 21.0130, 3);
    ui::Config cfg = baseConfig(mapOk);
    cfg.lora = &lora;
    cfg.orientation = ui::ORIENT_PORTRAIT;
    ui::App app(image, gfx, cfg);
    app.begin(now, 7);
    app.setGps(gpsAt(52.2180, 21.0130, 300), now);
    bunker::Position p;
    lora.position(loraNow, p);
    app.setLora(p, loraNow);
    shot(app, "portrait_menu");
    key(app, ui::Key::Press);
    shot(app, "portrait_nav");
  }
  return 0;
}
