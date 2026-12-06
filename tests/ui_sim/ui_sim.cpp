// ui_sim - runs the device screens (esp_remote_device/src/app.cpp) on a PC and saves them as .pbm images.
//
//   g++ -std=c++17 -O1 -I../../esp_libraries/map/tiles/src -I../../esp_libraries/map/cursor/src
//       -I../../esp_remote_device/src ui_sim.cpp ../../esp_remote_device/src/app.cpp
//       ../../esp_remote_device/src/tetris.cpp ../../esp_libraries/map/tiles/src/*.cpp
//       ../../esp_libraries/map/cursor/src/*.cpp -o ui_sim
//   ./ui_sim <folder with terrain_z14.bin and roads_z14.bin> <output folder>
#include <stdio.h>
#include <string>

#include "app.h"
#include "bunker_proto.h"
#include <math.h>

static bhlmap::MapImage image(296, 128);
static bhlmap::MapCursor gfx(image);

static std::string outDir;
static int shot = 0;

static void save(const char* name, ui::Refresh r) {
  char path[512];
  snprintf(path, sizeof(path), "%s/%02d_%s.pbm", outDir.c_str(), shot++, name);
  FILE* f = fopen(path, "wb");
  if (!f) return;
  fprintf(f, "P4\n%d %d\n", image.width(), image.height());
  fwrite(image.buffer(), 1, image.bufferSize(), f);
  fclose(f);
  printf("%-40s refresh %s\n", path, r == ui::Refresh::Full ? "FULL" : r == ui::Refresh::Partial ? "partial" : "none");
}

static uint32_t now = 1000;

static void step(ui::App& app, const char* name) {
  app.tick(now);
  ui::Refresh r = app.render();
  if (r != ui::Refresh::None) save(name, r);
}

static void key(ui::App& app, ui::Key k, const char* name) {
  now += 100;
  app.onKey(k, now);
  step(app, name);
}

int main(int argc, char** argv) {
  std::string dir = argc > 1 ? argv[1] : ".";
  outDir = argc > 2 ? argv[2] : ".";
  bool mapOk = image.begin((dir + "/terrain_z14.bin").c_str(), (dir + "/roads_z14.bin").c_str()) == bhlmap::Status::Ok;
  printf("map files: %s\n", mapOk ? "OK" : "MISSING");

  ui::Config cfg;
  cfg.homeLat = 52.217107;
  cfg.homeLon = 21.015304;
  cfg.hasTarget = true;
  cfg.targetLat = 52.2195;
  cfg.targetLon = 21.0110;
  cfg.sdOk = cfg.mapOk = mapOk;
  // zoom levels: only z14 exists in sdcard/, so z13 and z15 test the "files missing" path
  static std::string mapDir = dir;
  cfg.zooms[0] = 13;
  cfg.zooms[1] = 14;
  cfg.zooms[2] = 15;
  cfg.zoomCount = 3;
  cfg.setZoom = [](void*, uint8_t z) {
    std::string t = mapDir + "/terrain_z" + std::to_string(z) + ".bin";
    std::string r = mapDir + "/roads_z" + std::to_string(z) + ".bin";
    bool ok = image.begin(t.c_str(), r.c_str()) == bhlmap::Status::Ok;
    printf("setZoom(%u) -> %s\n", z, ok ? "ok" : "FAILED");
    return ok;
  };

  // LoRa: 3 bunkers with incidents, RSSI as if we stood at 52.2180 21.0130
  static bunker::Tracker lora;
  {
    struct B { uint8_t id; double la, lo; } bs[] = {{1, 52.2190, 21.0110}, {2, 52.2165, 21.0150}, {3, 52.2200, 21.0160}};
    bunker::Incident inc[] = {{bunker::INC_TUNNEL_COLLAPSE, 120, -35}, {bunker::INC_FIRE, -40, 210}};
    uint8_t buf[bunker::MAX_PAYLOAD];
    for (int rep = 0; rep < 4; rep++)
      for (auto& b : bs) {
        size_t n = bunker::buildFrame(buf, b.id, (uint8_t)rep, (int32_t)llround(b.la * 1e7), (int32_t)llround(b.lo * 1e7),
                                      inc, b.id == 1 ? 2 : 0);
        double x, y;
        bunker::latLonToXY(52.2180, 21.0130, b.la, b.lo, x, y);
        float rssi = (float)(lora.model.rssiAt1m - 10 * lora.model.pathLossN * log10(sqrt(x * x + y * y)));
        lora.addPacket(buf, n, rssi, 1000000LL * rep);
      }
  }
  cfg.lora = &lora;
  ui::App app(image, gfx, cfg);
  app.begin(now, 42);
  step(app, "menu");
  key(app, ui::Key::Right, "menu_teren");
  key(app, ui::Key::Right, "menu_tetris");
  key(app, ui::Key::Right, "menu_gps");
  key(app, ui::Key::Press, "menu_gps_on");
  printf("gpsEnabled = %d\n", app.gpsEnabled());

  ui::GpsState g;
  g.enabled = true;
  g.fix = true;
  g.lat = 52.2190;
  g.lon = 21.0125;
  g.headingDeg = 300;
  g.satellites = 7;
  app.setGps(g, now);
  step(app, "menu_gps_fix");

  key(app, ui::Key::Right, "menu_ekran_sel");
  key(app, ui::Key::Right, "menu_nav_sel");
  key(app, ui::Key::Press, "nav_follow");
  key(app, ui::Key::Right, "nav_pan1");   // not drawn yet: waits for the encoder to stop
  key(app, ui::Key::Right, "nav_pan2");
  now += 400;
  step(app, "nav_panned");
  key(app, ui::Key::Press, "nav_options");      // click on the map = option tiles
  key(app, ui::Key::Right, "nav_opt_mypos");
  key(app, ui::Key::Right, "nav_opt_axis");
  key(app, ui::Key::Press, "nav_axis_vertical");
  key(app, ui::Key::Press, "nav_options_zoom");
  key(app, ui::Key::Right, "nav_opt_mypos2");
  key(app, ui::Key::Right, "nav_opt_encoder2");
  key(app, ui::Key::Press, "nav_encoder_zoom");
  key(app, ui::Key::Right, "nav_zoom_in");      // z15 is missing -> stays at 14
  now += 400;
  step(app, "nav_zoom_in_drawn");
  key(app, ui::Key::Hold, "nav_options_hold");
  key(app, ui::Key::Left, "nav_opt_exit");
  key(app, ui::Key::Press, "exit_to_menu");

  key(app, ui::Key::Right, "menu_teren_sel");
  key(app, ui::Key::Press, "terrain");
  key(app, ui::Key::Back, "back_menu2");

  key(app, ui::Key::Right, "menu_tetris_sel");
  key(app, ui::Key::Press, "tetris");
  for (int i = 0; i < 3; i++) {
    key(app, ui::Key::Left, "tetris_left");
    key(app, ui::Key::Action, "tetris_drop");
  }
  key(app, ui::Key::Hold, "tetris_pause");
  now += 60000;
  step(app, "tetris_paused_no_gravity");     // nothing may happen while paused
  key(app, ui::Key::Press, "tetris_resume");
  for (int frames = 0; frames < 2000 && !app.optionsOpen(); frames++) {   // gravity until game over
    now += 1300;
    app.tick(now);
    app.render();
  }
  step(app, "x");
  app.onKey(ui::Key::Right, now);
  app.onKey(ui::Key::Left, now);
  app.render();
  save("tetris_game_over", ui::Refresh::Full);
  key(app, ui::Key::Press, "tetris_new_game");
  key(app, ui::Key::Hold, "tetris_pause2");
  key(app, ui::Key::Left, "tetris_pause_exit_sel");
  key(app, ui::Key::Press, "tetris_exit");
  key(app, ui::Key::Right, "menu_gps_sel");
  key(app, ui::Key::Press, "gps_off");
  key(app, ui::Key::Right, "menu_ekran_sel2");
  key(app, ui::Key::Press, "portrait_menu");
  printf("orientation = %u\n", app.orientation());
  // portrait screens: GPS on again, navigation, options, tetris, game over
  key(app, ui::Key::Left, "portrait_gps_sel");
  key(app, ui::Key::Press, "portrait_gps_on");
  app.setGps(g, now);
  for (int i = 0; i < 2; i++) key(app, ui::Key::Right, "portrait_sel");
  key(app, ui::Key::Press, "portrait_nav");
  key(app, ui::Key::Press, "portrait_nav_options");
  key(app, ui::Key::Back, "portrait_menu2");
  key(app, ui::Key::Right, "portrait_teren_sel");
  key(app, ui::Key::Press, "portrait_terrain");
  key(app, ui::Key::Back, "portrait_menu3");
  key(app, ui::Key::Right, "portrait_tetris_sel");
  key(app, ui::Key::Press, "portrait_tetris");
  key(app, ui::Key::Action, "portrait_tetris_drop");
  key(app, ui::Key::Hold, "portrait_tetris_pause");
  key(app, ui::Key::Back, "portrait_menu4");
  for (int i = 0; i < 2; i++) key(app, ui::Key::Right, "portrait_sel2");
  key(app, ui::Key::Press, "landscape_180");
  printf("orientation = %u\n", app.orientation());
  // LoRa only (GPS off): position from the 3 bunkers, then only 2 bunkers (distance circles)
  {
    bunker::Position p;
    lora.position(4000000, p);
    printf("lora position valid=%d %.6f %.6f\n", p.valid, p.lat, p.lon);
    app.setLora(p, 4000000);
    for (int i = 0; i < 5 && app.screen() != ui::Screen::Menu; i++) key(app, ui::Key::Back, "to_menu");
    // the menu is still on the EKRAN tile (index 4) from "landscape_180": two more clicks = landscape
    key(app, ui::Key::Press, "orient_portrait180");
    key(app, ui::Key::Press, "orient_landscape");
    key(app, ui::Key::Right, "menu_nav_sel3");   // index 4 -> 0
    key(app, ui::Key::Press, "lora_nav");
    bunker::Position none;
    app.setLora(none, 4000000);
    key(app, ui::Key::Back, "x");
    key(app, ui::Key::Press, "lora_nav_no_position");
  }
  return 0;
}
