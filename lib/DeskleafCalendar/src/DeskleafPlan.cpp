#include "DeskleafPlan.h"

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

namespace {
constexpr int MIN_BAR_H = 2;     // the shortest entry still shows
constexpr int MIN_SHARED_H = 3;  // light gray dots sit on every other row: a third needs one more
constexpr int GAP_X = 2;         // between own and partner time side by side; even, see overviewBars
constexpr int GAP_Y = 1;         // above and below partner time inside own time

struct Span {
  int from, to;  // minutes
  int y0, y1;    // rows
};
// At least minH rows, moved up where they would leave the strip at the bottom.
Span withMinHeight(Span s, const int minH, const Rect& strip) {
  s.y1 = std::max(s.y1, s.y0 + minH);
  const int overrun = std::clamp(s.y1 - (strip.y + strip.h), 0, s.y0 - strip.y);
  s.y0 -= overrun;
  s.y1 -= overrun;
  return s;
}

struct Spans {
  std::array<Span, MAX_RANGES> items{};
  int count = 0;
  const Span* begin() const { return items.data(); }
  const Span* end() const { return items.data() + count; }
};

Spans spansOf(const bool allDay, const std::array<std::array<uint16_t, 2>, MAX_RANGES>& ranges, const int count,
              const int fromMin, const int toMin, const Rect& strip) {
  Spans out;
  if (allDay) {
    out.items[out.count++] = Span{fromMin, toMin, strip.y, strip.y + strip.h};
    return out;
  }
  for (int i = 0; i < count; ++i) {
    const int a = std::clamp<int>(ranges[i][0], fromMin, toMin);
    const int b = std::clamp<int>(ranges[i][1], fromMin, toMin);
    if (b <= a) continue;
    const int y0 = strip.y + (a - fromMin) * strip.h / (toMin - fromMin);
    const int y1 = strip.y + (b - fromMin) * strip.h / (toMin - fromMin);
    out.items[out.count++] = withMinHeight(Span{a, b, y0, y1}, MIN_BAR_H, strip);
  }
  return out;
}

int sharedRows(const Span& a, const Span& b) { return std::min(a.y1, b.y1) - std::max(a.y0, b.y0); }
}  // namespace

void overviewBars(const Day& day, const int fromMin, const int toMin, const Rect& strip, std::vector<Bar>& out) {
  out.clear();
  if (toMin <= fromMin || strip.w <= 0 || strip.h <= 0) return;
  const Spans own = spansOf(day.allDay, day.ranges, day.rangeCount, fromMin, toMin, strip);
  const Spans partner = spansOf(day.otherAllDay, day.otherRanges, day.otherRangeCount, fromMin, toMin, strip);
  for (const Span& p : partner) out.push_back({Bar::Kind::Partner, {strip.x, p.y0, strip.w, p.y1 - p.y0}});
  const size_t firstOwn = out.size();
  for (const Span& o : own) out.push_back({Bar::Kind::Own, {strip.x, o.y0, strip.w, o.y1 - o.y0}});

  // Light gray has its dots on even columns only. With the third starting on
  // one, the white between the two is GAP_X wide in every cell.
  const int ownRight = (strip.x + strip.w * 2 / 3) / 2 * 2;
  const int ownW = ownRight - strip.x;
  const int thirdX = ownRight + GAP_X;
  const int thirdW = strip.x + strip.w - thirdX;
  if (thirdW <= 0) return;
  std::array<Bar, MAX_RANGES> thirds{};
  int thirdCount = 0;
  for (const Span& p : partner) {
    // Short entries are drawn taller than they last, so neighbours can meet on a
    // row. They share the width only when that would hide the partner entry.
    int visible = p.y1 - p.y0;
    bool shares = false;
    for (const Span& o : own) {
      const int rows = sharedRows(o, p);
      if (rows <= 0) continue;
      visible -= rows;
      shares = shares || (o.from < p.to && p.from < o.to);
    }
    if (!shares && visible >= MIN_BAR_H) continue;
    if (visible == p.y1 - p.y0) continue;  // rounding put them on separate rows

    const Span third = withMinHeight(p, MIN_SHARED_H, strip);
    for (int i = 0; i < own.count; ++i) {
      const Span& o = own.items[i];
      if (sharedRows(o, third) <= 0) continue;
      const int y0 = std::max(o.y0, third.y0 - GAP_Y);
      const int y1 = std::min(o.y1, third.y1 + GAP_Y);
      // Side by side all along: a bar of its own width keeps its round corners.
      if (y0 == o.y0 && y1 == o.y1) out[firstOwn + i].area.w = ownW;
      out.push_back({Bar::Kind::Gap, {ownRight, y0, strip.w - ownW, y1 - y0}});
    }
    // The whole entry, not just the shared part: beside own time it is the
    // third, elsewhere it lies on the partner's own full-width area.
    thirds[thirdCount++] = {Bar::Kind::Partner, {thirdX, third.y0, thirdW, third.y1 - third.y0}};
  }
  out.insert(out.end(), thirds.begin(), thirds.begin() + thirdCount);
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

// A day bar on that date, as the calendar view draws it (CalEvent::barOn).
bool allDayOn(const CalEvent& e, const std::string& date) { return e.coversDate(date) && e.barOn(date); }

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
  for (size_t k = 0; k < events.size(); ++k) {
    const CalEvent& e = events[k];
    const Kind kind = kindOf(e);
    if (kind == Kind::None || e.isCancelled || !e.coversDate(date)) continue;
    Entry entry;
    entry.source = static_cast<int>(k);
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
