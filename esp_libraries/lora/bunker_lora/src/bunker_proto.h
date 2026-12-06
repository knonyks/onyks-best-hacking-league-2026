// bunker_proto - "Bunkier LoRa" protocol and position from beacons (RSSI trilateration).
// No ESP-IDF / RadioLib dependency: testable on a PC. The radio part is in bunker_radio.h.
//
// Frame (little-endian):
//   byte   field
//   0      protocol version (PROTO_VERSION)
//   1      bunker (beacon) id
//   2      sequence number
//   3-6    latitude  x 1e7   (int32)
//   7-10   longitude x 1e7   (int32)
//   11     number of incidents N
//   12+5k  incident k type           (uint8, IncidentType)
//   13+5k  dx [m] to the east         (int16)
//   15+5k  dy [m] to the north        (int16)
//
// Beacon:    size_t n = bunker::buildFrame(buf, id, seq, latE7, lonE7, incidents, count);
// Receiver:  bunker::Tracker t;
//            t.addPacket(buf, len, rssi, nowUs);        // every received packet
//            bunker::Position p; t.position(nowUs, p);  // trilateration (>= 3 beacons)
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace bunker {

static const uint8_t PROTO_VERSION = 1;
static const size_t HEADER_SIZE = 12;
static const size_t INCIDENT_SIZE = 5;
static const size_t MAX_PAYLOAD = 255;
static const size_t MAX_INCIDENTS = (MAX_PAYLOAD - HEADER_SIZE) / INCIDENT_SIZE;   // 48

enum IncidentType : uint8_t {
  INC_TUNNEL_COLLAPSE = 0x01,   // zawalony tunel
  INC_FLOOD = 0x02,             // zalanie
  INC_FIRE = 0x03,              // pozar
  INC_GAS = 0x04,               // gaz
};

struct Incident {
  uint8_t type;
  int16_t dx_m;   // metres to the east of the bunker
  int16_t dy_m;   // metres to the north of the bunker
};

const char* incidentName(uint8_t type);    // "zawalony tunel", "zalanie", ...
const char* incidentShort(uint8_t type);   // for the screen: "TUNEL", "WODA", "OGIEN", "GAZ"

// Builds a beacon frame into buf (at least MAX_PAYLOAD bytes); returns its length.
size_t buildFrame(uint8_t* buf, uint8_t bunkerId, uint8_t seq, int32_t latE7, int32_t lonE7, const Incident* inc,
                  uint8_t count);

// Flat x/y [m] around a reference point (fine for a few km).
void latLonToXY(double lat, double lon, double lat0, double lon0, double& x, double& y);
void xyToLatLon(double x, double y, double lat0, double lon0, double& lat, double& lon);

// Model for RSSI -> distance (log-distance). CALIBRATE: rssiAt1m and pathLossN.
struct Model {
  double rssiAt1m = -40.0;    // A: RSSI at 1 m [dBm]
  double pathLossN = 2.7;     // n: path loss exponent (2 = open space, 3-4 = buildings / underground)
  double distance(double rssi) const;
};

static const int RSSI_WINDOW = 7;          // last measurements per beacon (median)
static const int MIN_SAMPLES = 3;          // measurements needed before a beacon is used
static const int MAX_BEACONS = 8;
static const int64_t BEACON_TIMEOUT_US = 30LL * 1000000LL;   // beacon is stale after 30 s

struct Beacon {
  bool used = false;
  uint8_t id = 0;
  int32_t latE7 = 0, lonE7 = 0;
  float rssi[RSSI_WINDOW] = {};
  uint8_t count = 0, head = 0;
  int64_t lastSeenUs = 0;
  uint8_t lastSeq = 0;
  uint32_t lost = 0;               // packets missed (from the sequence numbers)
  uint8_t nInc = 0;
  Incident inc[MAX_INCIDENTS] = {};

  double lat() const { return latE7 / 1e7; }
  double lon() const { return lonE7 / 1e7; }
  float medianRssi() const;
  bool active(int64_t nowUs) const { return used && count >= MIN_SAMPLES && nowUs - lastSeenUs <= BEACON_TIMEOUT_US; }
  // Incident position (lat/lon) from its offset to the bunker.
  void incidentLatLon(int k, double& lat, double& lon) const;
};

enum class ParseResult : uint8_t { Ok, TooShort, BadVersion, BadLength, TooManyBeacons };
const char* parseResultText(ParseResult r);

struct Position {
  bool valid = false;
  double lat = 0, lon = 0;
  int beacons = 0;                 // active beacons used
};

class Tracker {
 public:
  Model model;

  // Adds a received packet; returns the beacon (nullptr on error, reason in result).
  const Beacon* addPacket(const uint8_t* buf, size_t len, float rssi, int64_t nowUs, ParseResult* result = nullptr);
  // Trilateration from the active beacons (needs >= 3 not in one line).
  bool position(int64_t nowUs, Position& out) const;
  // Estimated distance to a beacon from its median RSSI [m].
  double distance(const Beacon& b) const { return model.distance(b.medianRssi()); }
  int activeCount(int64_t nowUs) const;

  const Beacon* beacons() const { return beacons_; }
  static int capacity() { return MAX_BEACONS; }

 private:
  // Slot of beacon id; a new one takes a free slot, or the oldest stale one when all are used.
  Beacon* find(uint8_t id, int64_t nowUs);
  Beacon beacons_[MAX_BEACONS];
};

// Least squares trilateration (used by Tracker::position; public for tests).
struct Anchor {
  double x, y, d;
};
bool trilaterate(const Anchor* a, int count, double& x, double& y);

}  // namespace bunker
