#include "bunker_proto.h"

#include <math.h>
#include <string.h>

namespace bunker {

namespace {
const double M_PER_DEG = 111320.0;   // metres per degree of latitude
const double DEG2RAD = 3.14159265358979323846 / 180.0;

void putU16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF);
  p[1] = (uint8_t)(v >> 8);
}
void putI32(uint8_t* p, int32_t v) {
  uint32_t u = (uint32_t)v;
  for (int i = 0; i < 4; i++) p[i] = (uint8_t)((u >> (8 * i)) & 0xFF);
}
int16_t getI16(const uint8_t* p) { return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8)); }
int32_t getI32(const uint8_t* p) {
  return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}
}  // namespace

const char* incidentName(uint8_t t) {
  switch (t) {
    case INC_TUNNEL_COLLAPSE: return "zawalony tunel";
    case INC_FLOOD: return "zalanie";
    case INC_FIRE: return "pozar";
    case INC_GAS: return "gaz";
    default: return "nieznany";
  }
}

const char* incidentShort(uint8_t t) {
  switch (t) {
    case INC_TUNNEL_COLLAPSE: return "TUNEL";
    case INC_FLOOD: return "WODA";
    case INC_FIRE: return "OGIEN";
    case INC_GAS: return "GAZ";
    default: return "?";
  }
}

const char* parseResultText(ParseResult r) {
  switch (r) {
    case ParseResult::Ok: return "ok";
    case ParseResult::TooShort: return "frame too short";
    case ParseResult::BadVersion: return "unknown protocol version";
    case ParseResult::BadLength: return "wrong frame length";
    case ParseResult::TooManyBeacons: return "too many beacons";
  }
  return "?";
}

size_t buildFrame(uint8_t* buf, uint8_t bunkerId, uint8_t seq, int32_t latE7, int32_t lonE7, const Incident* inc,
                  uint8_t count) {
  if (count > MAX_INCIDENTS) count = (uint8_t)MAX_INCIDENTS;
  size_t i = 0;
  buf[i++] = PROTO_VERSION;
  buf[i++] = bunkerId;
  buf[i++] = seq;
  putI32(&buf[i], latE7);
  i += 4;
  putI32(&buf[i], lonE7);
  i += 4;
  buf[i++] = count;
  for (uint8_t k = 0; k < count; k++) {
    buf[i++] = inc[k].type;
    putU16(&buf[i], (uint16_t)inc[k].dx_m);
    i += 2;
    putU16(&buf[i], (uint16_t)inc[k].dy_m);
    i += 2;
  }
  return i;
}

void latLonToXY(double lat, double lon, double lat0, double lon0, double& x, double& y) {
  x = (lon - lon0) * cos(lat0 * DEG2RAD) * M_PER_DEG;
  y = (lat - lat0) * M_PER_DEG;
}

void xyToLatLon(double x, double y, double lat0, double lon0, double& lat, double& lon) {
  lat = lat0 + y / M_PER_DEG;
  lon = lon0 + x / (M_PER_DEG * cos(lat0 * DEG2RAD));
}

double Model::distance(double rssi) const { return pow(10.0, (rssiAt1m - rssi) / (10.0 * pathLossN)); }

float Beacon::medianRssi() const {
  float tmp[RSSI_WINDOW];
  uint8_t n = count;
  if (n == 0) return -200.0f;
  memcpy(tmp, rssi, n * sizeof(float));
  for (uint8_t i = 1; i < n; i++) {   // insertion sort
    float v = tmp[i];
    int j = i - 1;
    while (j >= 0 && tmp[j] > v) {
      tmp[j + 1] = tmp[j];
      j--;
    }
    tmp[j + 1] = v;
  }
  return (n % 2) ? tmp[n / 2] : 0.5f * (tmp[n / 2 - 1] + tmp[n / 2]);
}

void Beacon::incidentLatLon(int k, double& la, double& lo) const {
  xyToLatLon(inc[k].dx_m, inc[k].dy_m, lat(), lon(), la, lo);
}

Beacon* Tracker::find(uint8_t id, int64_t nowUs) {
  for (Beacon& b : beacons_)
    if (b.used && b.id == id) return &b;
  Beacon* slot = nullptr;
  for (Beacon& b : beacons_)
    if (!b.used) {
      slot = &b;
      break;
    }
  if (!slot)   // all used: take the beacon not heard for the longest time, if it is stale
    for (Beacon& b : beacons_)
      if (nowUs - b.lastSeenUs > BEACON_TIMEOUT_US && (!slot || b.lastSeenUs < slot->lastSeenUs)) slot = &b;
  if (!slot) return nullptr;
  *slot = Beacon();
  slot->used = true;
  slot->id = id;
  return slot;
}

const Beacon* Tracker::addPacket(const uint8_t* buf, size_t len, float rssi, int64_t nowUs, ParseResult* result) {
  ParseResult r = ParseResult::Ok;
  Beacon* b = nullptr;
  uint8_t n = len > 11 ? buf[11] : 0;
  if (len < HEADER_SIZE) r = ParseResult::TooShort;
  else if (buf[0] != PROTO_VERSION) r = ParseResult::BadVersion;
  else if (n > MAX_INCIDENTS || len != HEADER_SIZE + n * INCIDENT_SIZE) r = ParseResult::BadLength;
  else if (!(b = find(buf[1], nowUs))) r = ParseResult::TooManyBeacons;
  if (result) *result = r;
  if (r != ParseResult::Ok) return nullptr;

  uint8_t seq = buf[2];
  if (b->count > 0) b->lost += (uint8_t)(seq - (uint8_t)(b->lastSeq + 1));   // missed packets
  b->lastSeq = seq;
  b->latE7 = getI32(&buf[3]);
  b->lonE7 = getI32(&buf[7]);
  b->nInc = n;
  for (uint8_t k = 0; k < n; k++) {
    const uint8_t* p = &buf[HEADER_SIZE + k * INCIDENT_SIZE];
    b->inc[k].type = p[0];
    b->inc[k].dx_m = getI16(&p[1]);
    b->inc[k].dy_m = getI16(&p[3]);
  }
  b->rssi[b->head] = rssi;   // circular buffer of the last RSSI values
  b->head = (uint8_t)((b->head + 1) % RSSI_WINDOW);
  if (b->count < RSSI_WINDOW) b->count++;
  b->lastSeenUs = nowUs;
  return b;
}

int Tracker::activeCount(int64_t nowUs) const {
  int n = 0;
  for (const Beacon& b : beacons_)
    if (b.active(nowUs)) n++;
  return n;
}

bool trilaterate(const Anchor* a, int m, double& x, double& y) {
  if (m < 3) return false;
  // Subtract the equation of anchor 0 from the others -> linear system A*p = c,
  // row i: [2(xi-x0)  2(yi-y0)] * [x y]^T = d0^2 - di^2 + xi^2 - x0^2 + yi^2 - y0^2
  // solved with A^T*A (2x2) and A^T*c.
  double saa = 0, sab = 0, sbb = 0, sac = 0, sbc = 0;
  for (int i = 1; i < m; i++) {
    double ai = 2.0 * (a[i].x - a[0].x);
    double bi = 2.0 * (a[i].y - a[0].y);
    double ci = a[0].d * a[0].d - a[i].d * a[i].d + a[i].x * a[i].x - a[0].x * a[0].x + a[i].y * a[i].y -
                a[0].y * a[0].y;
    saa += ai * ai;
    sab += ai * bi;
    sbb += bi * bi;
    sac += ai * ci;
    sbc += bi * ci;
  }
  double det = saa * sbb - sab * sab;
  if (fabs(det) < 1e-6) return false;   // beacons (almost) in one line
  x = (sbb * sac - sab * sbc) / det;
  y = (saa * sbc - sab * sac) / det;
  return true;
}

bool Tracker::position(int64_t nowUs, Position& out) const {
  out = Position();
  Anchor a[MAX_BEACONS];
  int m = 0;
  double lat0 = 0, lon0 = 0;
  for (const Beacon& b : beacons_) {
    if (!b.active(nowUs)) continue;
    if (m == 0) {   // reference point of the x/y plane: the first active beacon
      lat0 = b.lat();
      lon0 = b.lon();
    }
    latLonToXY(b.lat(), b.lon(), lat0, lon0, a[m].x, a[m].y);
    a[m].d = distance(b);
    m++;
  }
  out.beacons = m;
  if (m < 3) return false;
  int best = 0;   // closest beacon as the reference equation (most reliable measurement)
  for (int i = 1; i < m; i++)
    if (a[i].d < a[best].d) best = i;
  Anchor t = a[0];
  a[0] = a[best];
  a[best] = t;
  double x, y;
  if (!trilaterate(a, m, x, y)) return false;
  xyToLatLon(x, y, lat0, lon0, out.lat, out.lon);
  out.valid = true;
  return true;
}

}  // namespace bunker
