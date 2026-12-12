#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace deskleaf {
struct CalEvent;
}

// Data model and JSON parsing for PlanActivity, kept free of Arduino headers (lib/DeskleafCalendar)
// so host tests can cover it.
namespace deskleaf::plan {

constexpr int MAX_DAYS = 100;
constexpr int REQUEST_DAYS = 91;  // 13 whole weeks, Monday to Sunday
static_assert(REQUEST_DAYS <= MAX_DAYS, "overview request must fit the day buffer");
constexpr int MAX_RANGES = 8;
constexpr int MAX_ENTRIES = 24;

struct Day {
  char date[11] = {};   // YYYY-MM-DD
  uint8_t weekday = 0;  // 0 = Sunday
  bool holiday = false;
  bool allDay = false;
  uint8_t rangeCount = 0;
  std::array<std::array<uint16_t, 2>, MAX_RANGES> ranges{};  // minutes since local midnight
  // The partner calendar (family, Kita): shown, but it does not block.
  bool otherAllDay = false;
  uint8_t otherRangeCount = 0;
  std::array<std::array<uint16_t, 2>, MAX_RANGES> otherRanges{};
};

struct Entry {
  uint16_t from = 0;
  uint16_t to = 0;
  bool allDay = false;
  bool free = false;
  bool other = false;  // from the partner calendar, shown as "Belegt"
  std::string title;
  std::string place;
};

// GET /plan/api/auslastung. Fills up to maxDays and sets today; returns the
// day count, or -1 when the body is not the expected JSON. Days whose date is
// not a valid YYYY-MM-DD are skipped.
int parseOverview(const std::string& json, Day* out, int maxDays, std::string& today);

// One day of GET /plan/api/tage.
struct DayList {
  std::string date;  // YYYY-MM-DD
  std::vector<Entry> entries;
};

// GET /plan/api/tage?von=&n=. Returns the day count (at most maxDays; each day
// at most MAX_ENTRIES entries), or -1. Days with an invalid date are skipped.
int parseDays(const std::string& json, std::vector<DayList>& out, int maxDays);

// Drops emoji and other pictographs the reader fonts cannot draw (titles and
// places pass through it while parsing), then tidies the spaces left behind.
std::string withoutSymbols(const std::string& text);

// Calendar arithmetic on "YYYY-MM-DD" (proleptic Gregorian, no time zone).
bool validDate(const char* date);
std::string addDays(const std::string& date, int days);
int weekdayOf(const std::string& date);  // 0 = Sunday
std::string mondayOf(const std::string& date);
int isoWeek(const std::string& date);  // ISO 8601 calendar week, 0 for an invalid date

// Overlapping timed entries of one kind (own or partner) merged into one block,
// as the week view draws them. `items` index into the day's entries, by start.
struct Block {
  uint16_t from = 0;
  uint16_t to = 0;
  bool other = false;
  std::vector<int> items;
};
std::vector<Block> blocks(const std::vector<Entry>& entries);

// ── From the stored calendar (no network) ──────────────────────────────────
// Own time comes from OWN_CALENDAR, the partner's (family, Kita) from
// PARTNER_CALENDAR; other calendars are left out, as in /plan of book.ecke.lt.
// Cancelled entries and entries marked free do not block.
constexpr const char* OWN_CALENDAR = "Nils";
constexpr const char* PARTNER_CALENDAR = "Ohana";

// Public holiday in Hamburg on that date: its name, or nullptr.
const char* hamburgHoliday(const std::string& date);

// Fills out[0..n) with the days from `first`: weekday, holiday, all-day and the
// merged busy ranges, own and partner apart. Events may be any superset.
void fillDays(const std::vector<CalEvent>& events, const std::string& first, int n, Day* out);

// That day's entries: all-day first, then by start; duplicates once.
std::vector<Entry> entriesOn(const std::vector<CalEvent>& events, const std::string& date);

}  // namespace deskleaf::plan
