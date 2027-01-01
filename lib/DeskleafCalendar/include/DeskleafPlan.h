#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace deskleaf {
struct CalEvent;
}

// Data model of PlanActivity (Verfügbarkeit), built from the stored calendar weeks; kept free of
// Arduino headers (lib/DeskleafCalendar) so host tests can cover it.
namespace deskleaf::plan {

constexpr int MAX_DAYS = 100;
constexpr int REQUEST_DAYS = 91;  // the quarter: 13 whole weeks, Monday to Sunday
static_assert(REQUEST_DAYS <= MAX_DAYS, "the quarter must fit the day buffer");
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
  bool other = false;  // from the partner calendar
  std::string title;
  std::string place;
  int source = -1;  // index of the calendar event it comes from (entriesOn), -1 = none
};

// Drops emoji and other pictographs the reader fonts cannot draw (titles and
// places pass through it), then tidies the spaces left behind.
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

// A day's strip in the overview as areas to paint in order; later ones cover
// earlier ones. Alone, own and partner time take the full width. Where they
// overlap, own time keeps the left two thirds and partner time the right third.
struct Rect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};
struct Bar {
  enum class Kind : uint8_t { Own, Partner, Gap };  // Gap: white, keeps the two apart
  Kind kind = Kind::Own;
  Rect area;
};
// `strip` spans the minutes fromMin..toMin; time outside is cut off. `out` is
// cleared first, so one vector can serve a whole grid.
void overviewBars(const Day& day, int fromMin, int toMin, const Rect& strip, std::vector<Bar>& out);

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
