#pragma once

#include <array>
#include <string>
#include <vector>

#include "DeskleafCalendar.h"
#include "DeskleafPlan.h"
#include "activities/Activity.h"
#include "deskleaf/CalendarView.h"

// Read-only availability view ("Verfügbarkeit"): a quarter of workload at a
// glance, and a week as a 07-20 h timeline on demand. Fork-only feature.
//
// Deskleaf builds only. Works from the calendar weeks stored on the SD card
// (DeskleafCalendarService), so it is there offline: own time from the
// calendar "Nils", the partner's (family, Kita) from "Ohana", holidays in
// Hamburg computed on the device. Opening it syncs in the background (bridge,
// else Wi-Fi) when the last sync is older than an hour, and redraws with what
// the sync brought.
class PlanActivity final : public Activity {
 public:
  // The calendar's day view hands over here: the next PlanActivity opens the
  // week of that date ("YYYY-MM-DD") instead of the quarter.
  static void openWeekOf(const std::string& date) { startDate = date; }

  explicit PlanActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Plan", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // In the week a swipe up from the bottom edge opens this week instead of going home.
  bool handleHomeGesture() override;
  void goThisWeek();
  bool preventAutoSleep() override { return state == State::LOADING || syncing; }

  using Day = deskleaf::plan::Day;
  using Entry = deskleaf::plan::Entry;
  static constexpr int MAX_DAYS = deskleaf::plan::MAX_DAYS;

 private:
  enum class State { LOADING, OVERVIEW, WEEK, FAILED };
  static std::string startDate;
  void openDay(const std::string& date);                 // the calendar's day view for that date
  void openEventDetail();                                // the selected entry's full page in the calendar
  deskleaf::view::HitBox popupBox{0, 0, 0, 0, nullptr};  // the open card, for tap tests

  State state = State::LOADING;
  State shownState = State::LOADING;  // what is on the panel, for the refresh mode
  std::string error;
  bool syncWanted = false;  // start a background sync with the next loop pass
  bool syncing = false;

  std::array<Day, MAX_DAYS> days{};
  int dayCount = 0;
  std::string today;
  int firstCell = 0;  // grid cell of days[0]; cell 0 is the Monday on or before it
  int selected = 0;   // day the Woche button opens: today, or the day last looked at

  // Week view. Loaded weeks stay cached (oldest dropped first).
  struct Week {
    std::string monday;
    std::array<std::vector<Entry>, 7> days;
    std::vector<deskleaf::CalEvent> events;  // Entry::source points here
  };
  static constexpr int MAX_WEEKS = 3;  // with their events (notes included)
  std::vector<Week> weeks;
  std::string weekMonday;
  int weekDay = 0;     // 0 = Monday
  int weekEntry = -1;  // index into that day's entries, -1 = none

  void loadOverview();
  void loadWeek(const std::string& monday);
  void pollSync();
  const Week* findWeek(const std::string& monday) const;
  const Day* overviewDay(const std::string& date) const;
  void openWeek(const std::string& monday, int day);
  void stepDay(int delta);
  void tapWeek(int px, int py);
  void leaveWeek();

  struct Grid {
    int x, y, w, h;  // grid area
    int gutter;      // left column for month labels
    int rowH;        // per week
    int weekdayW, weekendW;
    int rows;
  };
  Grid gridLayout() const;
  bool cellRect(const Grid& g, int dayIndex, int& x, int& y, int& w, int& h) const;
  int dayAt(const Grid& g, int px, int py) const;
  bool startsMonth(int dayIndex) const;  // first day of a month, or the first shown day

  struct WeekLayout {
    int x, gutter, weekdayW, weekendW;
    int headY, headH, allDayY, allDayH, gridY, gridH;
    int detailY;  // lower edge of the grid
    // Columns 0-4 are Mo-Fr, column 5 holds Sa and So together, half as wide.
    static constexpr int COLUMNS = 6;
    static int colOf(int day) { return day < 5 ? day : 5; }
    int colX(int c) const { return x + gutter + c * weekdayW; }
    int colW(int c) const { return c < 5 ? weekdayW : weekendW; }
    int minuteY(int m) const;
  };
  WeekLayout weekLayout(const Week& week) const;

  void renderOverview();
  void renderWeek();
};
