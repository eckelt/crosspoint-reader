#pragma once

#include <array>
#include <string>
#include <vector>

#include "DeskleafPlan.h"
#include "activities/Activity.h"

// Read-only planner view for a booking backend's /plan API: a quarter of
// workload at a glance, and a week as a 07-20 h timeline on demand (two weeks
// per request, kept while the view is open). Fork-only feature.
//
// Deskleaf builds only. The Home tile (after "Heute") appears only when
// plan.json exists in the SD root or in /.crosspoint (the web file manager
// hides dot folders, so the root is the easy place):
//   {"url": "https://<host>", "clientId": "...", "clientSecret": "..."}
// clientId/clientSecret are a Cloudflare Access service token, sent as
// CF-Access-Client-Id / CF-Access-Client-Secret headers (starting origin only).
// It joins a saved network by itself (a button press cancels), switches the
// radio off after five minutes without a fetch and on exit, and never restarts.
// The token sits in plain text on the SD card, and like the other network
// features the TLS certificate is not verified (setInsecure).
//
// Endpoints (JSON):
//   GET /plan/api/auslastung?tage=N -> {"heute","tage":[{"d","w","f","g","b":[[from,to],...]}]}
//   GET /plan/api/tage?von=YYYY-MM-DD&n=14 -> {"tage":[{"d","termine":[{"von","bis","t","o","g","frei","k"}]}]}
class PlanActivity final : public Activity {
 public:
  // The config file in use, or nullptr when there is none.
  static const char* configPath();
  static bool isConfigured() { return configPath() != nullptr; }

  explicit PlanActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Plan", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::LOADING; }

  using Day = deskleaf::plan::Day;
  using Entry = deskleaf::plan::Entry;
  static constexpr int MAX_DAYS = deskleaf::plan::MAX_DAYS;

 private:
  enum class State { LOADING, OVERVIEW, WEEK, FAILED };
  enum class Pending { NONE, OVERVIEW, WEEK };

  State state = State::LOADING;
  State shownState = State::LOADING;  // what is on the panel, for the refresh mode
  Pending pending = Pending::NONE;
  Pending lastJob = Pending::NONE;  // for "Nochmal"
  std::string error;

  std::string baseUrl;
  std::string clientId;
  std::string clientSecret;
  bool configOk = false;
  unsigned long lastFetchMs = 0;

  std::array<Day, MAX_DAYS> days{};
  int dayCount = 0;
  std::string today;
  int firstCell = 0;  // grid cell of days[0]; cell 0 is the Monday on or before it
  int selected = 0;   // day the Woche button opens: today, or the day last looked at

  // Week view. Fetched weeks stay cached (oldest dropped first).
  struct Week {
    std::string monday;
    std::array<std::vector<Entry>, 7> days;
  };
  static constexpr int MAX_WEEKS = 8;
  std::vector<Week> weeks;
  std::string weekMonday;
  int weekDay = 0;        // 0 = Monday
  int weekEntry = -1;     // index into that day's entries, -1 = none
  std::string fetchFrom;  // first day of the pending two-week fetch

  bool loadConfig();
  bool ensureOnline();
  bool fetch(const std::string& path, std::string& body);
  void loadOverview();
  void loadWeek();
  const Week* findWeek(const std::string& monday) const;
  const Day* overviewDay(const std::string& date) const;
  void openWeek(const std::string& monday, int day, bool backward);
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
