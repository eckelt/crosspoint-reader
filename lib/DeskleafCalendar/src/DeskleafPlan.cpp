#include "DeskleafPlan.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstring>

namespace deskleaf::plan {

namespace {
bool validDate(const char* d) {
  if (strlen(d) != 10 || d[4] != '-' || d[7] != '-') return false;
  for (const int i : {0, 1, 2, 3, 5, 6, 8, 9}) {
    if (d[i] < '0' || d[i] > '9') return false;
  }
  const int month = (d[5] - '0') * 10 + (d[6] - '0');
  const int day = (d[8] - '0') * 10 + (d[9] - '0');
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}
}  // namespace

int parseOverview(const std::string& json, Day* out, const int maxDays, std::string& today) {
  JsonDocument doc;
  if (deserializeJson(doc, json) != DeserializationError::Ok) return -1;
  JsonArrayConst list = doc["tage"].as<JsonArrayConst>();
  if (list.isNull()) return -1;
  today = doc["heute"] | "";
  int n = 0;
  for (JsonObjectConst t : list) {
    if (n >= maxDays) break;
    const char* d = t["d"] | "";
    if (!validDate(d)) continue;
    Day& day = out[n];
    day = Day{};
    memcpy(day.date, d, 10);
    day.weekday = static_cast<uint8_t>((t["w"] | 0) % 7);
    day.holiday = strlen(t["f"] | "") > 0;
    day.allDay = (t["g"] | 0) != 0;
    for (JsonArrayConst r : t["b"].as<JsonArrayConst>()) {
      if (day.rangeCount >= MAX_RANGES) break;
      const int a = std::clamp(static_cast<int>(r[0] | 0), 0, 1440);
      const int b = std::clamp(static_cast<int>(r[1] | 0), 0, 1440);
      if (b <= a) continue;
      day.ranges[day.rangeCount++] = {static_cast<uint16_t>(a), static_cast<uint16_t>(b)};
    }
    ++n;
  }
  return n;
}

int parseDay(const std::string& json, std::vector<Entry>& out) {
  out.clear();
  JsonDocument doc;
  if (deserializeJson(doc, json) != DeserializationError::Ok) return -1;
  JsonArrayConst list = doc["termine"].as<JsonArrayConst>();
  if (list.isNull()) return -1;
  for (JsonObjectConst t : list) {
    if (static_cast<int>(out.size()) >= MAX_ENTRIES) break;
    Entry e;
    e.from = static_cast<uint16_t>(std::clamp(static_cast<int>(t["von"] | 0), 0, 1440));
    e.to = static_cast<uint16_t>(std::clamp(static_cast<int>(t["bis"] | 0), 0, 1440));
    e.allDay = (t["g"] | 0) != 0;
    e.free = (t["frei"] | 0) != 0;
    e.title = t["t"] | "";
    e.place = t["o"] | "";
    out.push_back(std::move(e));
  }
  return static_cast<int>(out.size());
}

}  // namespace deskleaf::plan
