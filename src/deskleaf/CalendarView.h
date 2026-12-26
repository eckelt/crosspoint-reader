#pragma once
// Drawing of the Deskleaf calendar views into the CrossPoint framebuffer
// (portrait 480x800, black/white with dithered grays). No panel refresh here.
#include <DeskleafCalendar.h>
#include <DeskleafKnowledge.h>

#include <cstddef>
#include <cstdint>
#include <vector>

class GfxRenderer;

namespace deskleaf::view {

struct Status {
  int64_t lastSyncEpoch = 0;
  const char* statusText = nullptr;  // e.g. "Synchronisiere…"; nullptr = none
  uint8_t via = 0;                   // how the shown data arrived: 0 unknown, 1 Bluetooth, 2 Wi-Fi
  uint8_t active = 0;                // a sync running now over: 0 none, 1 Bluetooth, 2 Wi-Fi
  int64_t lastAttemptEpoch = 0;      // a later failed attempt is shown below the sync time
  int16_t wifiResult = 0;            // that attempt's Wi-Fi (CalendarState::lastWifiResult)
  bool showNowLine = false;          // interactive view only; the sleep screen would go stale
  bool peekNextDay = false;          // day view: a narrow column with the next day on the right
  const char* notice = nullptr;      // second header line when nothing more urgent: "Aktualisiert auf 2.0.67"
};

// Tap target of a drawn event (day view), for the detail screen.
struct HitBox {
  int x, y, w, h;
  const CalEvent* event;  // nullptr: the peek column of the next day
};

// The day the day view peeks at: the next day (Friday shows Saturday).
Date peekDay(Date day);

// Header band shared by all views. Returns the y below it.
int drawHeader(const GfxRenderer& r, const char* title, const char* subtitle, const Status& status);

// Timeline of one day between `top` and `bottom`.
void drawDay(const GfxRenderer& r, const std::vector<CalEvent>& events, Date day, Date today, const Status& status,
             int top, int bottom, std::vector<HitBox>* hits = nullptr);

// Saturday and Sunday side by side on a shared hour axis; drawDay uses it for
// any weekend day.
void drawWeekend(const GfxRenderer& r, const std::vector<CalEvent>& events, Date anyWeekendDay, Date today,
                 const Status& status, int top, int bottom, std::vector<HitBox>* hits = nullptr);

bool isWeekend(Date d);

// Faint fill of ordinary events (12.5 % dots on white). Plan reuses it.
void fillFaint(const GfxRenderer& r, int x, int y, int w, int h);

// Free area of a day without timed events, filling [top, bottom): today's photo
// (DeskleafDayPhoto.h) when includesToday, one is stored and feed::artShown
// allows it (all-day boxes or a holiday); else the built-in motif. caption may
// be nullptr.
void drawFreeDay(const GfxRenderer& r, const char* caption, bool includesToday, Date today, bool hasBars, int top,
                 int bottom);

// Header texts for a day ("Freitag" / "6. November 2026 · KW 45"), or for the
// weekend it belongs to ("Wochenende" / "7.–8. November · KW 45").
void dayTitle(Date day, char* title, size_t titleSize, char* subtitle, size_t subtitleSize, bool withYear);

// Full details of one event between `top` and `bottom`.
// Fades what is on screen: every other dot white.
void fadeScreen(const GfxRenderer& r);

// The popup for one event over the (faded) view drawn before: when and
// calendar, title, icon chips, place, organizer and a notes preview; as tall
// as its content. Returns the card's rectangle for tap tests.
HitBox drawPopup(const GfxRenderer& r, const CalEvent& event, int top, int bottom);

// A tappable name on the detail page: index into the Brain entry's links.
struct LinkBox {
  int x, y, w, h;
  int link;
};

// The full detail page with its own header (calendar · date, title, time).
// Long notes continue on further pages: the first page passes
// firstNoteBlock -1, later pages the value the page before returned.
// Returns the first note block of the next page, or -1 on the last page.
// With `hirn`, the Brain's termin note follows the calendar notes and page 1
// lists the notes it links as chips, whose rectangles go to `links`.
int drawDetail(const GfxRenderer& r, const CalEvent& event, int bottom, int firstNoteBlock,
               const knowledge::Entry* hirn = nullptr, std::vector<LinkBox>* links = nullptr);

// A note linked from an event (a person, a customer): type and title in the
// header band, its text below, paged like drawDetail.
int drawNoteCard(const GfxRenderer& r, const knowledge::Entry& note, int bottom, int firstNoteBlock);

// Complete sleep screen: header, today's timeline and a footer with the sync time.
void drawSleepScreen(const GfxRenderer& r, const std::vector<CalEvent>& events, Date today, const Status& status);

}  // namespace deskleaf::view
