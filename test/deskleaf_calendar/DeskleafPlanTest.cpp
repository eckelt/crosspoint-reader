// Host tests for lib/DeskleafCalendar/DeskleafPlan: the /plan API's overview
// and day lists as the Plan view reads them.
#include <array>
#include <cstdio>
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

void overview() {
  const std::string json = R"({"von":"2026-12-16","heute":"2026-12-16","tage":[)"
                           R"({"d":"2026-12-16","w":3,"f":"","g":0,"b":[[540,780],[840,900]]},)"
                           R"({"d":"2026-12-17","w":4,"f":"","g":1,"b":[],"go":1,"o":[[840,960]]},)"
                           R"({"d":"2026-12-25","w":5,"f":"1. Weihnachtstag","g":0,"b":[[100,50]]}]})";
  std::array<Day, 4> days{};
  std::string today;
  CHECK(parseOverview(json, days.data(), 4, today) == 3);
  CHECK(today == "2026-12-16");
  CHECK(std::strcmp(days[0].date, "2026-12-16") == 0);
  CHECK(days[0].weekday == 3);
  CHECK(days[0].rangeCount == 2);
  CHECK(days[0].ranges[0][0] == 540);
  CHECK(days[0].ranges[1][1] == 900);
  CHECK(days[1].allDay);
  CHECK(days[1].otherAllDay && days[1].otherRangeCount == 1 && days[1].otherRanges[0][1] == 960);
  CHECK(!days[0].otherAllDay && days[0].otherRangeCount == 0);
  CHECK(days[2].holiday);
  CHECK(days[2].rangeCount == 0);  // an empty range is dropped
}

void limits() {
  std::string json = R"({"heute":"x","tage":[)";
  for (int i = 0; i < 5; ++i)
    json += std::string(i ? "," : "") + R"({"d":"2026-12-1)" + std::to_string(i) + R"(","b":[)" +
            R"([1,2],[3,4],[5,6],[7,8],[9,10],[11,12],[13,14],[15,16],[17,18],[19,20]]})";
  json += "]}";
  std::array<Day, 3> days{};
  std::string today;
  CHECK(parseOverview(json, days.data(), 3, today) == 3);
  CHECK(days[0].rangeCount == MAX_RANGES);
}

void badInput() {
  std::array<Day, 4> days{};
  std::string today = "kept";
  CHECK(parseOverview("<html>", days.data(), 2, today) == -1);
  CHECK(parseOverview(R"({"heute":"2026-01-01"})", days.data(), 2, today) == -1);
  CHECK(today == "kept");  // a rejected answer leaves the old overview alone
  const int n = parseOverview(R"({"heute":"2026-12-14","tage":[{"d":"2026--1-05","w":1},{"d":"2026- 1-05","w":1},)"
                              R"({"d":"2026-13-01","w":2},{"d":"2026-12-14","w":1}]})",
                              days.data(), 4, today);
  CHECK(n == 1);
  CHECK(std::strcmp(days[0].date, "2026-12-14") == 0);
}

void dayList() {
  const std::string json = R"({"von":"2026-12-16","tage":[{"d":"2026-12-16","termine":[)"
                           R"({"von":0,"bis":1440,"t":"Messe","o":"","g":1,"frei":0},)"
                           R"({"von":840,"bis":900,"t":"Kunde","o":"Hamburg","g":0,"frei":1}]}]})";
  std::vector<DayList> days;
  CHECK(parseDays(json, days, 7) == 1);
  const std::vector<Entry>& entries = days[0].entries;
  CHECK(entries.size() == 2 && entries[0].allDay);
  CHECK(entries.size() == 2 && entries[1].title == "Kunde" && entries[1].place == "Hamburg");
  CHECK(entries.size() == 2 && entries[1].from == 840 && entries[1].free);
}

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

void weekDays() {
  const std::string json =
      R"({"von":"2027-01-11","tage":[)"
      R"({"d":"2027-01-11","termine":[{"von":540,"bis":780,"t":"Option","o":"","g":0,"frei":0,"k":0}]},)"
      R"({"d":"bad","termine":[]},)"
      R"({"d":"2027-01-12","termine":[{"von":840,"bis":900,"t":"Belegt","o":"","g":0,"frei":0,"k":1}]}]})";
  std::vector<DayList> out;
  CHECK(parseDays(json, out, 14) == 2);
  CHECK(out.size() == 2 && out[1].date == "2027-01-12");
  CHECK(out.size() == 2 && out[1].entries.size() == 1 && out[1].entries[0].other);
  CHECK(out.size() == 2 && !out[0].entries[0].other);
  CHECK(parseDays(R"({"tage":5})", out, 14) == -1);
  // The middle of a multi-day event comes as 00:00-24:00 without "g".
  CHECK(parseDays(R"({"tage":[{"d":"2026-12-15","termine":[{"von":0,"bis":1440,"t":"Geblockt","g":0}]}]})", out, 14) ==
        1);
  CHECK(out.size() == 1 && out[0].entries.size() == 1 && out[0].entries[0].allDay);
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

int runPlanTests() {
  overview();
  limits();
  badInput();
  dayList();
  symbols();
  dates();
  weekDays();
  blockClusters();
  holidays();
  fromCalendar();
  return failures;
}
