#pragma once

#include <array>
#include <string>
#include <vector>

#include "DeskleafPlan.h"
#include "activities/Activity.h"

// Read-only planner view for a booking backend's /plan API: a quarter of
// workload at a glance, and one day's entries on demand. Fork-only feature.
//
// Deskleaf builds only. The Home tile (after "Heute") appears only when
// plan.json exists in the SD root or in /.crosspoint (the web file manager
// hides dot folders, so the root is the easy place):
//   {"url": "https://<host>", "clientId": "...", "clientSecret": "..."}
// clientId/clientSecret are a Cloudflare Access service token, sent as
// CF-Access-Client-Id / CF-Access-Client-Secret headers (starting origin only).
// It joins a saved network by itself (a button press cancels), switches the
// radio off after a minute without a fetch and on exit, and never restarts.
// The token sits in plain text on the SD card, and like the other network
// features the TLS certificate is not verified (setInsecure).
//
// Endpoints (JSON):
//   GET /plan/api/auslastung?tage=N -> {"heute","tage":[{"d","w","f","g","b":[[from,to],...]}]}
//   GET /plan/api/tag?d=YYYY-MM-DD  -> {"d","termine":[{"von","bis","t","o","g","frei"}]}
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
  enum class State { LOADING, OVERVIEW, DAY, FAILED };
  enum class Pending { NONE, OVERVIEW, DAY };

  State state = State::LOADING;
  Pending pending = Pending::NONE;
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
  int selected = 0;   // index into days

  std::vector<Entry> entries;

  bool loadConfig();
  bool ensureOnline();
  bool fetch(const std::string& path, std::string& body);
  void loadOverview();
  void loadDay();
  void moveSelection(int delta);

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

  void renderOverview();
  void renderDay();
};
