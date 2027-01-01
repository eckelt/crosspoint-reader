// Host tests for lib/DeskleafCalendar/DeskleafPlan: the availability views'
// days and entries, built from stored calendar events.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "DeskleafCalendar.h"
#include "DeskleafPlan.h"

using namespace deskleaf::plan;

namespace {
int failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                 \
    }                                                             \
  } while (0)

void symbols() {
  CHECK(withoutSymbols("\xF0\x9F\x8E\x84\xF0\x9F\x8E\x81 Advent") == "Advent");                    // 🎄🎁
  CHECK(withoutSymbols("Team \xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x92\xBB Sync") == "Team Sync");  // 👩‍💻
  CHECK(withoutSymbols("\xE2\x9C\x85 Erledigt \xE2\x9D\xA4\xEF\xB8\x8F") == "Erledigt");           // ✅ ❤️
  CHECK(withoutSymbols("Café – Übergabe „Q1“ 5 € …") == "Café – Übergabe „Q1“ 5 € …");
  CHECK(withoutSymbols("") == "");
  CHECK(withoutSymbols("\xF0\x9F") == "\xF0\x9F");  // truncated sequence: kept as is
}

void dates() {
  CHECK(isoWeek("2026-12-14") == 51);
  CHECK(isoWeek("2027-01-03") == 53);  // Sunday of 2026's week 53
  CHECK(isoWeek("2027-01-04") == 1);
  CHECK(isoWeek("2027-01-18") == 3);
  CHECK(isoWeek("2024-12-30") == 1);  // belongs to 2025
  CHECK(isoWeek("nope") == 0);
  CHECK(addDays("2026-12-31", 1) == "2027-01-01");
  CHECK(addDays("2027-03-01", -1) == "2027-02-28");
  CHECK(addDays("2028-03-01", -1) == "2028-02-29");
  CHECK(weekdayOf("2026-12-12") == 6);  // Saturday
  CHECK(weekdayOf("2027-01-11") == 1);
  CHECK(mondayOf("2026-12-12") == "2026-12-07");
  CHECK(mondayOf("2027-01-17") == "2027-01-11");
  CHECK(mondayOf("2027-01-11") == "2027-01-11");
  CHECK(!validDate("2027-1-11"));
}

void blockClusters() {
  std::vector<Entry> es(5);
  es[0] = Entry{540, 780, false, false, false, "Option", ""};
  es[1] = Entry{600, 660, false, false, false, "Community", ""};
  es[2] = Entry{840, 900, false, false, true, "Belegt", ""};
  es[3] = Entry{0, 1440, true, false, false, "Messe", ""};
  es[4] = Entry{780, 900, false, false, false, "Pipelines", ""};  // touches, does not overlap
  const auto bs = blocks(es);
  CHECK(bs.size() == 3);
  CHECK(bs.size() == 3 && bs[0].other && bs[0].items.size() == 1 && bs[0].items[0] == 2);
  CHECK(bs.size() == 3 && !bs[1].other && bs[1].from == 540 && bs[1].to == 780 && bs[1].items.size() == 2);
  CHECK(bs.size() == 3 && bs[2].from == 780 && bs[2].items[0] == 4);
}
}  // namespace

deskleaf::CalEvent ev(const char* start, const char* end, const char* calendar, const char* subject = "T",
                      bool allDay = false) {
  deskleaf::CalEvent e;
  e.start = start;
  e.end = end;
  e.calendar = calendar;
  e.subject = subject;
  e.isAllDay = allDay;
  return e;
}

void holidays() {
  CHECK(std::string(hamburgHoliday("2027-03-26")) == "Karfreitag");  // Easter 2027: 28 March
  CHECK(std::string(hamburgHoliday("2027-03-29")) == "Ostermontag");
  CHECK(std::string(hamburgHoliday("2027-05-06")) == "Christi Himmelfahrt");
  CHECK(std::string(hamburgHoliday("2027-05-17")) == "Pfingstmontag");
  CHECK(std::string(hamburgHoliday("2026-10-31")) == "Reformationstag");
  CHECK(hamburgHoliday("2026-12-24") == nullptr);
  CHECK(hamburgHoliday("2026-06-04") == nullptr);  // Fronleichnam is no holiday in Hamburg
  CHECK(hamburgHoliday("kein Datum") == nullptr);
}

void fromCalendar() {
  std::vector<deskleaf::CalEvent> events = {
      ev("2026-12-14T09:00:00", "2026-12-14T12:00:00", "Nils", "Suiteify"),
      ev("2026-12-14T11:00:00", "2026-12-14T13:00:00", "Nils", "Call"),
      ev("2026-12-14T15:00:00", "2026-12-14T16:00:00", "Ohana", "Kita"),
      ev("2026-12-14T14:00:00", "2026-12-14T15:00:00", "doodle", "Vorschlag"),  // other calendar: left out
      ev("2026-12-15T00:00:00", "2026-12-16T00:00:00", "Ohana", "Kita zu", true),
      ev("2026-12-16T10:00:00", "2026-12-18T12:00:00", "Nils", "Workshop"),  // three days, timed
      ev("2026-12-14T17:00:00", "2026-12-14T18:00:00", "Nils", "Fokus"),
  };
  events.back().isFree = true;  // marked free: shown, not busy
  std::array<Day, 5> days{};
  fillDays(events, "2026-12-14", 5, days.data());
  CHECK(std::string(days[0].date) == "2026-12-14" && days[0].weekday == 1);
  CHECK(days[0].rangeCount == 1 && days[0].ranges[0][0] == 540 && days[0].ranges[0][1] == 780);  // merged
  CHECK(days[0].otherRangeCount == 1 && days[0].otherRanges[0][0] == 900);
  CHECK(!days[1].allDay && days[1].otherAllDay && days[1].rangeCount == 0);
  CHECK(days[2].rangeCount == 1 && days[2].ranges[0][0] == 600 && days[2].ranges[0][1] == 1440);
  CHECK(days[3].allDay && days[3].rangeCount == 0);  // the middle day of the workshop
  CHECK(days[4].rangeCount == 1 && days[4].ranges[0][0] == 0 && days[4].ranges[0][1] == 720);

  const auto mon = entriesOn(events, "2026-12-14");
  CHECK(mon.size() == 4);  // Suiteify, Call, Kita, Fokus; not the doodle one
  CHECK(mon[0].title == "Suiteify" && mon[2].other && mon[2].title == "Kita");
  CHECK(mon[0].source == 0 && mon[2].source == 2 && mon[3].source == 6);  // back to the calendar event
  CHECK(mon[3].free && mon[3].title == "Fokus");
  const auto tue = entriesOn(events, "2026-12-15");
  CHECK(tue.size() == 1 && tue[0].allDay && tue[0].other);
  const auto thu = entriesOn(events, "2026-12-17");
  CHECK(thu.size() == 1 && thu[0].allDay);
  // A week lists a multi-day event once per stored week; it shows once.
  events.push_back(events[0]);
  CHECK(entriesOn(events, "2026-12-14").size() == 4);
  events.back().isCancelled = true;
  events[0].isCancelled = true;
  CHECK(entriesOn(events, "2026-12-14").size() == 3);
}

// ── Overview strip ─────────────────────────────────────────────────────────
// The bars are painted into characters, one per pixel, as the device does:
// 'o' own, 'p' partner, ' ' gap, '.' untouched. Corners are left square.
constexpr int FROM = 7 * 60, TO = 20 * 60;

struct Canvas {
  Rect strip;
  std::vector<std::string> rows;  // the strip plus one pixel around it
  std::vector<Bar> bars;

  Canvas(const Day& day, const Rect& s) : strip(s), rows(s.h + 2, std::string(s.w + 2, '.')) {
    overviewBars(day, FROM, TO, s, bars);
    for (const Bar& b : bars) {
      const char c = b.kind == Bar::Kind::Own ? 'o' : b.kind == Bar::Kind::Partner ? 'p' : ' ';
      for (int y = b.area.y; y < b.area.y + b.area.h; ++y) {
        for (int x = b.area.x; x < b.area.x + b.area.w; ++x) rows.at(y - s.y + 1).at(x - s.x + 1) = c;
      }
    }
  }
  std::string row(const int minute) const { return at((minute - FROM) * strip.h / (TO - FROM)); }
  std::string at(const int y) const { return rows.at(y + 1).substr(1, strip.w); }
  int count(const char c) const {
    int n = 0;
    for (const auto& r : rows) n += static_cast<int>(std::count(r.begin(), r.end(), c));
    return n;
  }
  // Own and partner pixels never touch side by side.
  bool apart() const {
    for (const auto& r : rows) {
      if (r.find("op") != std::string::npos || r.find("po") != std::string::npos) return false;
    }
    return true;
  }
};

using Ranges = std::vector<std::array<uint16_t, 2>>;
Day stripDay(const Ranges& own, const Ranges& partner, bool ownAllDay = false, bool partnerAllDay = false) {
  Day d;
  d.allDay = ownAllDay;
  d.otherAllDay = partnerAllDay;
  for (const auto& r : own) d.ranges[d.rangeCount++] = r;
  for (const auto& r : partner) d.otherRanges[d.otherRangeCount++] = r;
  return d;
}
constexpr uint16_t at(const int h, const int m = 0) { return static_cast<uint16_t>(h * 60 + m); }

void overviewStrip() {
  const Rect strip{5, 9, 30, 52};  // 4 rows an hour
  const std::string own(30, 'o'), partner(30, 'p'), none(30, '.');
  const std::string both = std::string(19, 'o') + "  " + std::string(9, 'p');
  const std::string notch = std::string(19, 'o') + std::string(11, ' ');

  {  // nothing planned
    CHECK(Canvas(stripDay({}, {}), strip).bars.empty());
  }
  {  // apart, and back to back: each alone in the full width
    const Canvas c(stripDay({{at(9), at(11)}}, {{at(11), at(12)}, {at(15), at(16)}}), strip);
    CHECK(c.row(at(9)) == own && c.row(at(10, 45)) == own);
    CHECK(c.row(at(11)) == partner && c.row(at(15)) == partner && c.row(at(13)) == none);
    CHECK(c.bars.size() == 3 && c.count(' ') == 0);
  }
  {  // partly: full, shared, full
    const Canvas c(stripDay({{at(9), at(12)}}, {{at(11), at(14)}}), strip);
    CHECK(c.row(at(9)) == own && c.row(at(10, 30)) == own);
    CHECK(c.row(at(10, 45)) == notch);  // a row of white above the partner's third
    CHECK(c.row(at(11)) == both && c.row(at(11, 45)) == both);
    CHECK(c.row(at(12)) == partner && c.row(at(13, 45)) == partner && c.row(at(14)) == none);
    CHECK(c.apart());
  }
  {  // partner time inside own time
    const Canvas c(stripDay({{at(9), at(17)}}, {{at(12), at(13)}}), strip);
    CHECK(c.row(at(11, 30)) == own && c.row(at(11, 45)) == notch && c.row(at(12)) == both);
    CHECK(c.row(at(12, 45)) == both && c.row(at(13)) == notch && c.row(at(13, 15)) == own);
  }
  {  // own time inside partner time
    const Canvas c(stripDay({{at(12), at(13)}}, {{at(9), at(17)}}), strip);
    CHECK(c.row(at(11, 45)) == partner && c.row(at(12)) == both && c.row(at(12, 45)) == both);
    CHECK(c.row(at(13)) == partner && c.count('o') == 4 * 19);
  }
  {  // the same time: side by side, the own bar with its own width (round corners)
    const Canvas c(stripDay({{at(9), at(11)}}, {{at(9), at(11)}}), strip);
    CHECK(c.row(at(9)) == both && c.row(at(10, 45)) == both && c.row(at(11)) == none);
    CHECK(c.bars.size() == 4 && c.bars[1].kind == Bar::Kind::Own && c.bars[1].area.w == 19);
  }
  {  // all-day alone
    CHECK(Canvas(stripDay({}, {}, true), strip).count('o') == 30 * 52);
    CHECK(Canvas(stripDay({}, {}, false, true), strip).count('p') == 30 * 52);
  }
  {  // all-day own, timed partner; own ranges add nothing to an all-day bar
    const Canvas c(stripDay({{at(8), at(9)}}, {{at(15), at(17)}}, true), strip);
    CHECK(c.at(0) == own && c.row(at(15)) == both && c.row(at(16, 45)) == both && c.at(51) == own);
  }
  {  // all-day partner, timed own
    const Canvas c(stripDay({{at(9), at(12)}}, {}, false, true), strip);
    CHECK(c.at(0) == partner && c.row(at(9)) == both && c.row(at(11, 45)) == both && c.row(at(12)) == partner);
  }
  {  // both all-day
    const Canvas c(stripDay({}, {}, true, true), strip);
    CHECK(c.at(0) == both && c.at(51) == both && c.count('o') == 19 * 52 && c.count('p') == 9 * 52);
  }
  {  // several pieces: one partner entry across two own ones, a second one inside
    const Canvas c(stripDay({{at(8), at(10)}, {at(12), at(18)}}, {{at(9), at(13)}, {at(15), at(16)}}), strip);
    CHECK(c.row(at(8)) == own && c.row(at(9)) == both && c.row(at(10)) == partner && c.row(at(11, 45)) == partner);
    CHECK(c.row(at(12)) == both && c.row(at(13)) == notch && c.row(at(14)) == own);
    CHECK(c.row(at(15)) == both && c.row(at(17)) == own && c.apart());
  }
  {  // a short own entry right before a long partner one: drawn taller, still full width
    const Canvas c(stripDay({{at(12), at(12, 5)}}, {{at(12, 5), at(14)}}), strip);
    CHECK(c.row(at(12)) == own && c.row(at(13)) == partner && c.bars.size() == 2);
  }
  {  // time outside 07-20 h is cut off and shares nothing
    const Canvas c(stripDay({{at(5), at(8)}, {at(19), at(23)}}, {{at(5), at(7)}, {at(21), at(22)}}), strip);
    CHECK(c.at(0) == own && c.at(51) == own && c.count('p') == 0);
  }
  // Light gray shows dots on even columns only: counted up to the first one, the
  // white between the two is the same in every cell, wherever it starts.
  for (int x = 0; x < 8; ++x) {
    for (int w = 20; w <= 50; ++w) {
      const Canvas c(stripDay({}, {}, true, true), {x, 0, w, 42});
      const std::string row = c.at(20);
      const int ownEnd = x + static_cast<int>(row.find_last_of('o')) + 1;
      int dot = x + static_cast<int>(row.find('p'));
      dot += dot % 2;
      CHECK(dot - ownEnd == 2 && row.find_last_of('p') == row.size() - 1);
      CHECK(std::abs(ownEnd - x - w * 2 / 3) <= 1);
    }
  }
  // Short ones in the narrowest strips (weekend, and beside a month name):
  // wherever they fall, both stay visible and apart.
  for (const int w : {20, 25, 32, 37, 50}) {
    for (int m = FROM; m < TO; m += 5) {
      const uint16_t a = static_cast<uint16_t>(m), b = static_cast<uint16_t>(m + 5);
      const int left = w * 2 / 3 / 2 * 2, third = w - left - 2;
      const Rect s{0, 0, w, 42};
      for (const Canvas& c : {Canvas(stripDay({{FROM, TO}}, {{a, b}}), s), Canvas(stripDay({}, {{a, b}}, true), s)}) {
        CHECK(c.count('p') == 3 * third && c.apart());
      }
      const Canvas shortOwn(stripDay({{a, b}}, {{FROM, TO}}), s);
      CHECK(shortOwn.count('o') == 2 * left && shortOwn.apart());
      const Canvas same(stripDay({{a, b}}, {{a, b}}), s);
      CHECK(same.count('o') == 2 * left && same.count('p') >= 3 * third && same.apart());
      // Back to back, drawn taller than they last: the partner's is not hidden.
      if (b + 5 <= TO) {
        const Canvas next(stripDay({{a, b}}, {{b, static_cast<uint16_t>(b + 5)}}), s);
        CHECK(next.count('p') >= 2 * third && next.count('o') >= 2 * left && next.apart());
      }
    }
  }
}

int runPlanTests() {
  symbols();
  dates();
  blockClusters();
  holidays();
  fromCalendar();
  overviewStrip();
  return failures;
}
