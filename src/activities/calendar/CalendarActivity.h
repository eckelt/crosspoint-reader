#pragma once
// Deskleaf calendar: the day view of the stored calendar weeks, with an event's
// popup, detail page and linked notes. Left/Right (or swipes) page days,
// Confirm (or a header tap on today) opens the cursor's week in PlanActivity,
// which holds the week and the quarter. A long press on Confirm or the screen
// syncs, Back goes home. The sync runs on a worker task, so the stored
// calendar stays usable meanwhile.
#include <DeskleafCalendar.h>

#include <string>
#include <vector>

#include "activities/Activity.h"
#include "deskleaf/CalendarView.h"
#include "deskleaf/DeskleafCalendarService.h"

class CalendarActivity final : public Activity {
 public:
  // The availability week hands over here: the next CalendarActivity opens
  // that date ("YYYY-MM-DD") instead of today.
  static void openDayOf(const std::string& date) { startDate = date; }
  // ... and with that event's full page open; Back from it returns to the week.
  static void openEventOf(const std::string& date, const deskleaf::CalEvent& event) {
    startDate = date;
    startEvent = event;
    startWithEvent = true;
  }

  CalendarActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Calendar", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return syncing; }
  // A last-frame sleep would skip the calendar sleep screen and its timer syncs.
  bool bypassesQuickResume() const override { return true; }
  // A swipe up from the bottom edge returns to today instead of going home.
  bool handleHomeGesture() override;
  void goToday();

 private:
  enum class View : uint8_t { Day, Popup, Detail, Note };
  static std::string startDate;
  static deskleaf::CalEvent startEvent;
  static bool startWithEvent;
  bool backToWeek = false;  // the detail page was opened from the week

  void step(int direction);
  void cycleView();
  void startSync();
  void finishSync();
  // Events are loaded for the cursor's week (plus the peeked next day).
  void rangeFor(deskleaf::Date& first, deskleaf::Date& last) const;
  void ensureLoaded(bool force);
  void show();  // ensureLoaded + requestUpdate after a view or cursor change
  void openDetailPage();
  void loadHirn();  // the opened event's Brain note, under the render lock
  void openNote(int link);
  int contentTop() const;

  std::vector<deskleaf::CalEvent> events;
  deskleaf::CalendarState state;
  View view = View::Day;
  deskleaf::Date today{2026, 1, 1};
  deskleaf::Date cursor{2026, 1, 1};  // shown day; week and month derive from it
  bool clockValid = false;
  bool loadedValid = false;
  deskleaf::Date loadedFirst{2026, 1, 1};
  deskleaf::Date loadedLast{2026, 1, 1};
  bool syncing = false;
  deskleaf::SyncPhase shownPhase = deskleaf::SyncPhase::Bluetooth;
  bool syncPending = false;

  int headerHeight = 0;
  // Day view tap targets (rebuilt on every day render) and the opened event.
  std::vector<deskleaf::view::HitBox> hits;
  int detailIndex = -1;  // index into `events`
  // The popup card's rectangle (set by render) for tap tests.
  deskleaf::view::HitBox popupBox{0, 0, 0, 0, nullptr};
  // Pages of the opened event: first note block of each page (-1 = page 1 with
  // the fields). detailNext is what the render of the current page reported.
  std::vector<int> detailPages{-1};
  int detailPage = 0;
  int detailNext = -1;
  // The Brain's termin note of the opened event and the chips of its links.
  bool hasHirn = false;
  deskleaf::knowledge::Entry hirnEntry;
  std::vector<deskleaf::view::LinkBox> linkBoxes;
  // A linked note opened from the detail page, paged the same way.
  deskleaf::knowledge::Entry noteEntry;
  std::vector<int> notePages{-1};
  int notePage = 0;
  int noteNext = -1;
};
