#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Data model and JSON parsing for PlanActivity, kept free of Arduino headers (lib/DeskleafCalendar)
// so host tests can cover it.
namespace deskleaf::plan {

constexpr int MAX_DAYS = 100;
constexpr int REQUEST_DAYS = 92;  // about three months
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
};

struct Entry {
  uint16_t from = 0;
  uint16_t to = 0;
  bool allDay = false;
  bool free = false;
  std::string title;
  std::string place;
};

// GET /plan/api/auslastung. Fills up to maxDays and sets today; returns the
// day count, or -1 when the body is not the expected JSON. Days whose date is
// not a valid YYYY-MM-DD are skipped.
int parseOverview(const std::string& json, Day* out, int maxDays, std::string& today);

// GET /plan/api/tag. Returns the entry count (at most MAX_ENTRIES), or -1.
int parseDay(const std::string& json, std::vector<Entry>& out);

}  // namespace deskleaf::plan
