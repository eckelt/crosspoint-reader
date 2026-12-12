#include "DeskleafPlan.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "DeskleafCalendar.h"

namespace deskleaf::plan {

namespace {
// Days since 1970-01-01 for a civil date (H. Hinnant's algorithm).
long daysFromCivil(int y, const int m, const int d) {
  y -= m <= 2;
  const long era = (y >= 0 ? y : y - 399) / 400;
  const long yoe = y - era * 400;
  const long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void civilFromDays(long z, int& y, int& m, int& d) {
  z += 719468;
  const long era = (z >= 0 ? z : z - 146096) / 146097;
  const long doe = z - era * 146097;
  const long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const long mp = (5 * doy + 2) / 153;
  d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
  y = static_cast<int>(yoe + era * 400 + (m <= 2));
}

long toDays(const std::string& date) {
  return daysFromCivil(std::atoi(date.substr(0, 4).c_str()), std::atoi(date.substr(5, 2).c_str()),
                       std::atoi(date.substr(8, 2).c_str()));
}

// Decodes one UTF-8 sequence at s[i]; returns its length (1 for a stray byte).
size_t utf8At(const std::string& s, const size_t i, uint32_t& cp) {
  const auto b = static_cast<unsigned char>(s[i]);
  size_t n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 1;
  if (i + n > s.size()) n = 1;
  cp = n == 1 ? b : b & (0xFF >> (n + 1));
  for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  return n;
}

// Pictographs the reader fonts lack (they would show as boxes), plus the
// invisible joiners and selectors that build emoji sequences.
bool isSymbol(const uint32_t cp) {
  return (cp >= 0x2190 && cp <= 0x2BFF) ||    // arrows, technical, shapes, dingbats
         (cp >= 0x1F000 && cp <= 0x1FAFF) ||  // emoji, flags
         (cp >= 0xFE00 && cp <= 0xFE0F) ||    // variation selectors
         (cp >= 0xE0000 && cp <= 0xE007F) ||  // tag characters
         cp == 0x200D || cp == 0x20E3 || cp == 0x3030 || cp == 0x303D;
}

Entry readEntry(JsonObjectConst t) {
  Entry e;
  e.from = static_cast<uint16_t>(std::clamp(static_cast<int>(t["von"] | 0), 0, 1440));
  e.to = static_cast<uint16_t>(std::clamp(static_cast<int>(t["bis"] | 0), 0, 1440));
  // A timed entry spanning the whole day (the middle of a multi-day event)
  // counts as all-day, or it would swallow the day's timeline.
  e.allDay = (t["g"] | 0) != 0 || (e.from == 0 && e.to >= 1440);
  e.free = (t["frei"] | 0) != 0;
  e.other = (t["k"] | 0) != 0;
  e.title = withoutSymbols(t["t"] | "");
  e.place = withoutSymbols(t["o"] | "");
  return e;
}
}  // namespace

std::string withoutSymbols(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size();) {
    uint32_t cp = 0;
    const size_t n = utf8At(text, i, cp);
    if (!isSymbol(cp)) {
      // No doubled or leading spaces where a symbol stood between words.
      if (!(cp == ' ' && (out.empty() || out.back() == ' '))) out.append(text, i, n);
    }
    i += n;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

bool validDate(const char* d) {
  if (strlen(d) != 10 || d[4] != '-' || d[7] != '-') return false;
  for (const int i : {0, 1, 2, 3, 5, 6, 8, 9}) {
    if (d[i] < '0' || d[i] > '9') return false;
  }
  const int month = (d[5] - '0') * 10 + (d[6] - '0');
  const int day = (d[8] - '0') * 10 + (d[9] - '0');
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

std::string addDays(const std::string& date, const int days) {
  if (!validDate(date.c_str())) return date;
  int y, m, d;
  civilFromDays(toDays(date) + days, y, m, d);
  char buf[16];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
  return buf;
}

int weekdayOf(const std::string& date) {
  if (!validDate(date.c_str())) return 0;
  const long z = toDays(date);  // 1970-01-01 was a Thursday
  return static_cast<int>(((z % 7) + 7 + 4) % 7);
}

std::string mondayOf(const std::string& date) { return addDays(date, -((weekdayOf(date) + 6) % 7)); }

int isoWeek(const std::string& date) {
  if (!validDate(date.c_str())) return 0;
  // ISO 8601: the week belongs to the year of its Thursday.
  const std::string thursday = addDays(mondayOf(date), 3);
  const int year = std::atoi(thursday.substr(0, 4).c_str());
  return static_cast<int>((toDays(thursday) - daysFromCivil(year, 1, 1)) / 7 + 1);
}

std::vector<Block> blocks(const std::vector<Entry>& entries) {
  std::vector<int> order;
  for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
    if (!entries[i].allDay && entries[i].to > entries[i].from) order.push_back(i);
  }
  std::stable_sort(order.begin(), order.end(), [&](const int a, const int b) {
    return entries[a].from < entries[b].from || (entries[a].from == entries[b].from && entries[a].to < entries[b].to);
  });
  std::vector<Block> out;
  for (const bool other : {true, false}) {
    Block* open = nullptr;
    for (const int i : order) {
      const Entry& e = entries[i];
      if (e.other != other) continue;
      if (open && e.from < open->to) {
        open->to = std::max(open->to, e.to);
        open->items.push_back(i);
        continue;
      }
      out.push_back(Block{e.from, e.to, other, {i}});
      open = &out.back();
    }
  }
  return out;
}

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
    day.otherAllDay = (t["go"] | 0) != 0;
    const auto readRanges = [](JsonArrayConst list, std::array<std::array<uint16_t, 2>, MAX_RANGES>& ranges,
                               uint8_t& count) {
      for (JsonArrayConst r : list) {
        if (count >= MAX_RANGES) break;
        const int a = std::clamp(static_cast<int>(r[0] | 0), 0, 1440);
        const int b = std::clamp(static_cast<int>(r[1] | 0), 0, 1440);
        if (b <= a) continue;
        ranges[count++] = {static_cast<uint16_t>(a), static_cast<uint16_t>(b)};
      }
    };
    readRanges(t["b"].as<JsonArrayConst>(), day.ranges, day.rangeCount);
    readRanges(t["o"].as<JsonArrayConst>(), day.otherRanges, day.otherRangeCount);
    ++n;
  }
  return n;
}

int parseDays(const std::string& json, std::vector<DayList>& out, const int maxDays) {
  out.clear();
  JsonDocument doc;
  if (deserializeJson(doc, json) != DeserializationError::Ok) return -1;
  JsonArrayConst list = doc["tage"].as<JsonArrayConst>();
  if (list.isNull()) return -1;
  for (JsonObjectConst t : list) {
    if (static_cast<int>(out.size()) >= maxDays) break;
    const char* d = t["d"] | "";
    if (!validDate(d)) continue;
    DayList day;
    day.date = d;
    for (JsonObjectConst e : t["termine"].as<JsonArrayConst>()) {
      if (static_cast<int>(day.entries.size()) >= MAX_ENTRIES) break;
      day.entries.push_back(readEntry(e));
    }
    out.push_back(std::move(day));
  }
  return static_cast<int>(out.size());
}

// ── From the stored calendar ───────────────────────────────────────────────

namespace {
// Easter Sunday (anonymous Gregorian algorithm, Meeus/Jones/Butcher).
std::string easterSunday(const int year) {
  const int a = year % 19, b = year / 100, c = year % 100, d = b / 4, e = b % 4;
  const int f = (b + 8) / 25, g = (b - f + 1) / 3, h = (19 * a + b - d - g + 15) % 30;
  const int i = c / 4, k = c % 4, l = (32 + 2 * e + 2 * i - h - k) % 7, m = (a + 11 * h + 22 * l) / 451;
  const int month = (h + l - 7 * m + 114) / 31, day = (h + l - 7 * m + 114) % 31 + 1;
  char buf[11];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
  return buf;
}

enum class Kind { Own, Partner, None };
Kind kindOf(const CalEvent& e) {
  if (e.calendar == OWN_CALENDAR) return Kind::Own;
  if (e.calendar == PARTNER_CALENDAR) return Kind::Partner;
  return Kind::None;
}

// All-day, or timed but covering the whole date (the middle of a multi-day event).
bool allDayOn(const CalEvent& e, const std::string& date) {
  if (!e.coversDate(date)) return false;
  return e.isAllDay || (e.startMinutesOn(date) <= 0 && e.endMinutesOn(date) >= 1440);
}

void addMerged(std::array<std::array<uint16_t, 2>, MAX_RANGES>& out, uint8_t& count,
               std::vector<std::array<uint16_t, 2>>& ranges) {
  std::sort(ranges.begin(), ranges.end());
  std::vector<std::array<uint16_t, 2>> merged;
  for (const auto& r : ranges) {
    if (!merged.empty() && r[0] <= merged.back()[1]) {
      merged.back()[1] = std::max(merged.back()[1], r[1]);
    } else {
      merged.push_back(r);
    }
  }
  count = 0;
  for (const auto& r : merged) {
    if (count == MAX_RANGES) {  // more than fit: the last one runs to the end of the rest
      out[MAX_RANGES - 1][1] = std::max(out[MAX_RANGES - 1][1], r[1]);
      continue;
    }
    out[count++] = r;
  }
}
}  // namespace

const char* hamburgHoliday(const std::string& date) {
  if (!validDate(date.c_str())) return nullptr;
  const std::string md = date.substr(5);
  if (md == "01-01") return "Neujahr";
  if (md == "05-01") return "Tag der Arbeit";
  if (md == "10-03") return "Tag der Deutschen Einheit";
  if (md == "10-31") return "Reformationstag";
  if (md == "12-25") return "1. Weihnachtstag";
  if (md == "12-26") return "2. Weihnachtstag";
  const std::string easter = easterSunday(std::atoi(date.substr(0, 4).c_str()));
  if (date == addDays(easter, -2)) return "Karfreitag";
  if (date == addDays(easter, 1)) return "Ostermontag";
  if (date == addDays(easter, 39)) return "Christi Himmelfahrt";
  if (date == addDays(easter, 50)) return "Pfingstmontag";
  return nullptr;
}

void fillDays(const std::vector<CalEvent>& events, const std::string& first, const int n, Day* out) {
  for (int i = 0; i < n; ++i) {
    const std::string date = addDays(first, i);
    Day& day = out[i];
    day = Day{};
    std::snprintf(day.date, sizeof(day.date), "%s", date.c_str());
    day.weekday = static_cast<uint8_t>(weekdayOf(date));
    day.holiday = hamburgHoliday(date) != nullptr;
    std::vector<std::array<uint16_t, 2>> own, partner;
    for (const CalEvent& e : events) {
      const Kind kind = kindOf(e);
      if (kind == Kind::None || e.isFree || e.isCancelled || !e.coversDate(date)) continue;
      if (allDayOn(e, date)) {
        (kind == Kind::Own ? day.allDay : day.otherAllDay) = true;
        continue;
      }
      const int a = std::clamp(e.startMinutesOn(date), 0, 1440);
      const int b = std::clamp(e.endMinutesOn(date), 0, 1440);
      if (b <= a) continue;
      (kind == Kind::Own ? own : partner).push_back({static_cast<uint16_t>(a), static_cast<uint16_t>(b)});
    }
    addMerged(day.ranges, day.rangeCount, own);
    addMerged(day.otherRanges, day.otherRangeCount, partner);
  }
}

std::vector<Entry> entriesOn(const std::vector<CalEvent>& events, const std::string& date) {
  std::vector<Entry> out;
  for (const CalEvent& e : events) {
    const Kind kind = kindOf(e);
    if (kind == Kind::None || e.isCancelled || !e.coversDate(date)) continue;
    Entry entry;
    entry.allDay = allDayOn(e, date);
    entry.from = entry.allDay ? 0 : static_cast<uint16_t>(std::clamp(e.startMinutesOn(date), 0, 1440));
    entry.to = entry.allDay ? 1440 : static_cast<uint16_t>(std::clamp(e.endMinutesOn(date), 0, 1440));
    entry.free = e.isFree;
    entry.other = kind == Kind::Partner;
    entry.title = withoutSymbols(e.subject);
    entry.place = withoutSymbols(e.displayLocation());
    const bool seen = std::any_of(out.begin(), out.end(), [&](const Entry& o) {
      return o.from == entry.from && o.to == entry.to && o.other == entry.other && o.title == entry.title &&
             o.place == entry.place;
    });
    if (!seen && static_cast<int>(out.size()) < MAX_ENTRIES) out.push_back(std::move(entry));
  }
  std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
    if (a.allDay != b.allDay) return a.allDay;
    if (a.from != b.from) return a.from < b.from;
    return a.to < b.to;
  });
  return out;
}

}  // namespace deskleaf::plan
