#include "PlanActivity.h"

#if DESKLEAF_CALENDAR

// clang-format off
// HttpDownloader.h pulls Arduino/SdFat, whose macros collide with lwip's
// ip4_addr.h unless seen first (see DeskleafWifiSync.cpp).
#include "network/HttpDownloader.h"
#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <Logging.h>
#include <WiFi.h>
// clang-format on

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "I18n.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "deskleaf/CalendarView.h"
#include "deskleaf/DeskleafWifiSync.h"
#include "fontIds.h"

namespace {
constexpr size_t MAX_CONFIG_SIZE = 1024;
constexpr size_t MAX_BODY_SIZE = 32 * 1024;
// Bar span in the overview: 07:00-20:00, with a tick at 13:00 (half-day split).
constexpr int BAR_FROM = 7 * 60;
constexpr int BAR_TO = 20 * 60;
constexpr int NOON = 13 * 60;
// Overview: strip before a month's first day holding its name, upright.
constexpr int MONTH_STRIP = 14;
// The radio goes off after this long without a fetch; the next one rejoins.
constexpr unsigned long WIFI_IDLE_MS = 5 * 60 * 1000;
// Days per week-view request: the week asked for plus the next (or previous).
constexpr int FETCH_DAYS = 14;

const char* const WEEKDAYS[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
const char* const MONTHS[] = {"Jan", "Feb", "Mär", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez"};

int monthOf(const char* date) { return (date[5] - '0') * 10 + (date[6] - '0'); }
int dayOf(const char* date) { return (date[8] - '0') * 10 + (date[9] - '0'); }

std::string clock(int minutes) {
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
  return buf;
}

// "Mi 16.12."
std::string shortDate(const char* date, const int weekday) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%s %d.%d.", WEEKDAYS[weekday % 7], dayOf(date), monthOf(date));
  return buf;
}

const char* const MONTHS_LONG[] = {"Januar", "Februar", "März",      "April",   "Mai",      "Juni",
                                   "Juli",   "August",  "September", "Oktober", "November", "Dezember"};

// "Januar", or "Dezember – Januar" for a week across two months.
std::string weekMonths(const std::string& monday) {
  const int m0 = monthOf(monday.c_str());
  const int m1 = monthOf(deskleaf::plan::addDays(monday, 6).c_str());
  std::string out = MONTHS_LONG[m0 - 1];
  if (m1 != m0) out = out + " – " + MONTHS_LONG[m1 - 1];
  return out;
}

// Frameless areas: own time light gray, partner time paler (faint dots),
// rounded like the calendar's boxes.
void fillArea(const GfxRenderer& r, const int x, const int y, const int w, const int h, const bool partner) {
  if (w <= 0 || h <= 0) return;
  const int radius = std::min(4, std::min(w, h) / 2);
  if (partner) {
    deskleaf::view::fillFaint(r, x, y, w, h);
    r.maskRoundedRectOutsideCorners(x, y, w, h, radius, Color::White);
  } else {
    r.fillRoundedRect(x, y, w, h, radius, Color::LightGray);
  }
}

// Hour rule as dots: dense for 13:00, sparse otherwise. A dithered 1 px row
// vanishes on every other line, so the dots are placed by hand.
void dottedRule(const GfxRenderer& r, const int x0, const int x1, const int y, const bool strong) {
  for (int x = x0; x < x1; x += strong ? 2 : 4) r.drawPixel(x, y);
}

// Sparse dots around a free day's strip: it marks 07-20 h without weight.
void dottedOutline(const GfxRenderer& r, const int x, const int y, const int w, const int h) {
  for (int i = 2; i < w - 2; i += 3) {
    r.drawPixel(x + i, y);
    r.drawPixel(x + i, y + h - 1);
  }
  for (int i = 2; i < h - 2; i += 3) {
    r.drawPixel(x, y + i);
    r.drawPixel(x + w - 1, y + i);
  }
}

std::string entryTitle(const deskleaf::plan::Entry& e) {
  if (e.title.empty()) return e.other ? "Belegt" : "(ohne Titel)";
  return e.title;
}
}  // namespace

// ── Config and network ─────────────────────────────────────────────────────

const char* PlanActivity::configPath() {
  for (const char* path : {"/plan.json", "/.crosspoint/plan.json"}) {
    if (Storage.exists(path)) return path;
  }
  return nullptr;
}

bool PlanActivity::loadConfig() {
  configOk = false;
  std::string raw;
  const char* path = configPath();
  if (!path || !Storage.readFileToString("PLAN", path, MAX_CONFIG_SIZE, raw)) return false;
  JsonDocument doc;
  if (deserializeJson(doc, raw) != DeserializationError::Ok) return false;
  baseUrl = doc["url"] | "";
  clientId = doc["clientId"] | "";
  clientSecret = doc["clientSecret"] | "";
  while (!baseUrl.empty() && baseUrl.back() == '/') baseUrl.pop_back();
  configOk = !baseUrl.empty() && !clientId.empty() && !clientSecret.empty();
  return configOk;
}

bool PlanActivity::fetch(const std::string& path, std::string& body) {
  // Shared network layer: the Access headers go to the starting origin only,
  // and the body is capped while it streams in.
  body.clear();
  bool tooLarge = false;
  int code = 0;
  HttpDownloader::FetchOptions opts;
  opts.accept = "application/json";
  opts.headers = {{"CF-Access-Client-Id", clientId}, {"CF-Access-Client-Secret", clientSecret}};
  opts.statusOut = &code;
  const bool ok = HttpDownloader::fetchUrl(
      baseUrl + path,
      [&](const uint8_t* data, const size_t len) {
        if (body.size() + len > MAX_BODY_SIZE) {
          tooLarge = true;
          return false;
        }
        body.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      opts);
  if (ok) return true;
  body.clear();
  body.shrink_to_fit();
  LOG_ERR("PLAN", "GET %s -> %d", path.c_str(), code);
  char buf[48];
  if (tooLarge) {
    snprintf(buf, sizeof(buf), "Antwort zu groß");
  } else if (code == 401 || code == 403) {
    snprintf(buf, sizeof(buf), "Kein Zugang (HTTP %d)", code);
  } else if (code <= 0) {
    snprintf(buf, sizeof(buf), "Keine Verbindung");
  } else {
    snprintf(buf, sizeof(buf), "Serverfehler (HTTP %d)", code);
  }
  error = buf;
  return false;
}

void PlanActivity::loadOverview() {
  std::string body;
  const bool ok = fetch("/plan/api/auslastung?tage=" + std::to_string(deskleaf::plan::REQUEST_DAYS), body);
  RenderLock lock(*this);
  if (!ok) {
    state = State::FAILED;
    return;
  }
  const int n = deskleaf::plan::parseOverview(body, days.data(), MAX_DAYS, today);
  if (n <= 0) {
    error = "Antwort unlesbar";
    state = State::FAILED;
    return;
  }
  dayCount = n;
  firstCell = (days[0].weekday + 6) % 7;
  selected = 0;
  for (int i = 0; i < dayCount; ++i) {
    if (today == days[i].date) {
      selected = i;
      break;
    }
  }
  state = State::OVERVIEW;
}

const PlanActivity::Week* PlanActivity::findWeek(const std::string& monday) const {
  for (const Week& w : weeks) {
    if (w.monday == monday) return &w;
  }
  return nullptr;
}

void PlanActivity::loadWeek() {
  std::string body;
  const bool ok = fetch("/plan/api/tage?von=" + fetchFrom + "&n=" + std::to_string(FETCH_DAYS), body);
  std::vector<deskleaf::plan::DayList> list;
  const int n = ok ? deskleaf::plan::parseDays(body, list, FETCH_DAYS) : -1;
  body.clear();
  body.shrink_to_fit();
  RenderLock lock(*this);
  if (!ok) {
    state = State::FAILED;
    return;
  }
  if (n <= 0) {
    error = n < 0 ? "Antwort unlesbar" : "Keine Tage in der Antwort";
    state = State::FAILED;
    return;
  }
  // Each response replaces the weeks it covers; the oldest cached weeks go first.
  const std::string first = deskleaf::plan::mondayOf(fetchFrom);
  for (const std::string& monday : {first, deskleaf::plan::addDays(first, 7)}) {
    weeks.erase(std::remove_if(weeks.begin(), weeks.end(), [&](const Week& w) { return w.monday == monday; }),
                weeks.end());
    weeks.push_back(Week{monday, {}});
  }
  while (static_cast<int>(weeks.size()) > MAX_WEEKS) weeks.erase(weeks.begin());
  for (auto& d : list) {
    const std::string monday = deskleaf::plan::mondayOf(d.date);
    for (Week& w : weeks) {
      if (w.monday == monday) w.days[(deskleaf::plan::weekdayOf(d.date) + 6) % 7] = std::move(d.entries);
    }
  }
  if (!findWeek(weekMonday)) {
    error = "Woche fehlt in der Antwort";
    state = State::FAILED;
    return;
  }
  state = State::WEEK;
}

// Joins a saved network like the other Deskleaf views (no network picker); a
// button press cancels. Sets `error` when it fails.
bool PlanActivity::ensureOnline() {
  if (WiFi.status() == WL_CONNECTED) return true;
  if (deskleaf::wifisync::join([] { return gpio.rawInputActive(); })) return true;
  deskleaf::wifisync::leave();
  error = "Kein WLAN";
  return false;
}

void PlanActivity::onEnter() {
  Activity::onEnter();
  if (!loadConfig()) {
    state = State::FAILED;
    const char* path = configPath();
    error = path ? std::string(path) + " ungültig (url, clientId, clientSecret)" : std::string("plan.json fehlt");
    requestUpdate();
    return;
  }
  state = State::LOADING;
  pending = Pending::OVERVIEW;
  requestUpdate();
}

void PlanActivity::onExit() {
  Activity::onExit();
  weeks.clear();
  weeks.shrink_to_fit();
  // Like the other Deskleaf views: radio off, no restart.
  if (WiFi.getMode() != WIFI_MODE_NULL) deskleaf::wifisync::leave();
}

// ── Input ──────────────────────────────────────────────────────────────────

void PlanActivity::moveSelection(const int delta) {
  const int next = std::clamp(selected + delta, 0, dayCount - 1);
  if (next == selected) return;
  selected = next;
  requestUpdate();
}

// Shows a cached week at once; otherwise fetches it with the week after it,
// or, when stepping backwards, with the week before it.
void PlanActivity::openWeek(const std::string& monday, const int day, const bool backward) {
  RenderLock lock(*this);  // render reads weekMonday/weekDay/weekEntry together
  weekMonday = monday;
  weekDay = std::clamp(day, 0, 6);
  weekEntry = -1;
  if (findWeek(monday)) {
    state = State::WEEK;
  } else {
    fetchFrom = backward ? deskleaf::plan::addDays(monday, -7) : monday;
    state = State::LOADING;
    pending = Pending::WEEK;
  }
  requestUpdate();
}

void PlanActivity::stepDay(const int delta) {
  const int next = weekDay + delta;
  if (next < 0) {
    openWeek(deskleaf::plan::addDays(weekMonday, -7), 6, true);
  } else if (next > 6) {
    openWeek(deskleaf::plan::addDays(weekMonday, 7), 0, false);
  } else {
    {
      RenderLock lock(*this);
      weekDay = next;
      weekEntry = -1;
    }
    requestUpdate();
  }
}

const PlanActivity::Day* PlanActivity::overviewDay(const std::string& date) const {
  for (int i = 0; i < dayCount; ++i) {
    if (date == days[i].date) return &days[i];
  }
  return nullptr;
}

// Back to the quarter, with the day last looked at selected when it is in range.
void PlanActivity::leaveWeek() {
  if (const Day* d = overviewDay(deskleaf::plan::addDays(weekMonday, weekDay))) {
    selected = static_cast<int>(d - days.data());
  }
  state = State::OVERVIEW;
  requestUpdate();
}

void PlanActivity::tapWeek(const int px, const int py) {
  const Week* week = findWeek(weekMonday);
  if (!week) return;
  const WeekLayout l = weekLayout(*week);
  int col = -1;
  for (int c = 0; c < WeekLayout::COLUMNS; ++c) {
    if (px >= l.colX(c) && px < l.colX(c) + l.colW(c)) col = c;
  }
  if (col < 0 || py < l.headY || py >= l.detailY) return;
  // The weekend column keeps the weekend day already selected, else Saturday.
  int day = col < 5 ? col : (weekDay >= 5 ? weekDay : 5);
  int hit = -1;
  const int lastDay = col < 5 ? col : 6;
  if (py >= l.allDayY && py < l.allDayY + l.allDayH) {
    // All-day strip: the next all-day entry of the column, after the selected one.
    std::vector<std::pair<int, int>> all;
    for (int d = col; d <= lastDay; ++d) {
      for (int i = 0; i < static_cast<int>(week->days[d].size()); ++i) {
        if (week->days[d][i].allDay) all.emplace_back(d, i);
      }
    }
    if (!all.empty()) {
      size_t next = 0;
      for (size_t k = 0; k < all.size(); ++k) {
        if (all[k].first == weekDay && all[k].second == weekEntry) next = (k + 1) % all.size();
      }
      day = all[next].first;
      hit = all[next].second;
    }
  } else if (py >= l.gridY) {
    // Timeline: the entry under the finger, own entries before partner ones.
    const int minute = BAR_FROM + (py - l.gridY) * (BAR_TO - BAR_FROM) / std::max(1, l.gridH);
    for (int d = col; d <= lastDay; ++d) {
      const auto& entries = week->days[d];
      for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const Entry& e = entries[i];
        if (e.allDay) continue;
        // Same clamping as the drawing: entries outside 07-20 h sit at the edges.
        const int from = std::clamp<int>(e.from, BAR_FROM, BAR_TO - 15);
        const int to = std::max(std::min<int>(e.to, BAR_TO), from + 15);
        if (minute < from || minute >= to) continue;
        // The entry drawn on top wins: own before partner, then the later
        // start (later entries of a cluster sit on top), then the shorter one.
        const Entry* best = hit >= 0 ? &week->days[day][hit] : nullptr;
        const bool better =
            !best || (best->other && !e.other) ||
            (best->other == e.other && (e.from > best->from || (e.from == best->from && e.to < best->to)));
        if (better) {
          day = d;
          hit = i;
        }
      }
    }
  }
  {
    RenderLock lock(*this);
    weekDay = day;
    weekEntry = hit;
  }
  requestUpdate();
}

void PlanActivity::loop() {
  using B = MappedInputManager::Button;

  // Network work runs here, after the "loading" frame is on screen.
  if (pending != Pending::NONE) {
    const Pending job = pending;
    pending = Pending::NONE;
    lastJob = job;
    requestUpdateAndWait();
    if (!ensureOnline()) {
      RenderLock lock(*this);
      state = State::FAILED;
    } else {
      job == Pending::OVERVIEW ? loadOverview() : loadWeek();
      lastFetchMs = millis();
    }
    requestUpdate();
    return;
  }

  if (WiFi.getMode() != WIFI_MODE_NULL && millis() - lastFetchMs > WIFI_IDLE_MS) {
    deskleaf::wifisync::leave();
  }

  int tx = 0;
  int ty = 0;
  const bool tapped = mappedInput.wasScreenTapped(tx, ty);

  switch (state) {
    case State::OVERVIEW: {
      if (mappedInput.wasPressed(B::Back)) {
        finish();
        return;
      }
      int open = -1;
      if (tapped) open = dayAt(gridLayout(), tx, ty);
      if (mappedInput.wasPressed(B::Confirm)) open = selected;
      if (open >= 0) {
        selected = open;
        const Day& d = days[open];
        openWeek(deskleaf::plan::mondayOf(d.date), (d.weekday + 6) % 7, false);
        return;
      }
      if (mappedInput.wasPressed(B::Left)) moveSelection(-1);
      if (mappedInput.wasPressed(B::Right)) moveSelection(+1);
      if (mappedInput.wasPressed(B::Up) || mappedInput.wasPressed(B::PageBack)) moveSelection(-7);
      if (mappedInput.wasPressed(B::Down) || mappedInput.wasPressed(B::PageForward)) moveSelection(+7);
      break;
    }
    case State::WEEK: {
      if (mappedInput.wasPressed(B::Back)) {
        // Back closes the entry card first, then returns to the overview.
        if (weekEntry >= 0) {
          {
            RenderLock lock(*this);
            weekEntry = -1;
          }
          requestUpdate();
        } else {
          leaveWeek();
        }
        return;
      }
      if (tapped) {
        tapWeek(tx, ty);
        return;
      }
      if (mappedInput.wasPressed(B::Confirm)) {
        // Steps through the selected day's entries, then back to the day itself.
        const Week* week = findWeek(weekMonday);
        const int n = week ? static_cast<int>(week->days[weekDay].size()) : 0;
        if (n > 0) {
          {
            RenderLock lock(*this);
            weekEntry = weekEntry + 1 < n ? weekEntry + 1 : -1;
          }
          requestUpdate();
        }
        return;
      }
      if (mappedInput.wasPressed(B::Left)) {
        stepDay(-1);
        return;
      }
      if (mappedInput.wasPressed(B::Right)) {
        stepDay(+1);
        return;
      }
      if (mappedInput.wasPressed(B::Up) || mappedInput.wasPressed(B::PageBack)) {
        openWeek(deskleaf::plan::addDays(weekMonday, -7), weekDay, true);
        return;
      }
      if (mappedInput.wasPressed(B::Down) || mappedInput.wasPressed(B::PageForward)) {
        openWeek(deskleaf::plan::addDays(weekMonday, 7), weekDay, false);
        return;
      }
      break;
    }
    case State::FAILED:
      if (mappedInput.wasPressed(B::Back) || tapped) {
        // With an overview loaded, a failed week goes back to it instead of leaving.
        if (dayCount > 0) {
          state = State::OVERVIEW;
          requestUpdate();
        } else {
          finish();
        }
        return;
      }
      if (mappedInput.wasPressed(B::Confirm) && configOk) {
        state = State::LOADING;
        pending = lastJob == Pending::WEEK && dayCount > 0 ? Pending::WEEK : Pending::OVERVIEW;
        requestUpdate();
      }
      break;
    default:
      break;
  }
}

// ── Layout ─────────────────────────────────────────────────────────────────

PlanActivity::Grid PlanActivity::gridLayout() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  Grid g{};
  const int pad = metrics.contentSidePadding / 2;
  g.x = pad;
  // No header: the grid starts at the top; month names sit inside it.
  g.y = metrics.topPadding + 2;
  g.w = renderer.getScreenWidth() - 2 * pad;
  g.h = renderer.getScreenHeight() - g.y - metrics.buttonHintsHeight - 4;
  g.gutter = 0;
  // Five weekday columns, weekend columns half as wide.
  g.weekdayW = (g.w - g.gutter) * 2 / 12;
  g.weekendW = g.weekdayW / 2;
  g.rows = dayCount > 0 ? (firstCell + dayCount + 6) / 7 : 1;
  g.rowH = std::max(1, g.h / g.rows);
  return g;
}

bool PlanActivity::cellRect(const Grid& g, const int dayIndex, int& x, int& y, int& w, int& h) const {
  if (dayIndex < 0 || dayIndex >= dayCount) return false;
  const int cell = firstCell + dayIndex;
  const int col = cell % 7;  // 0 = Monday
  const int row = cell / 7;
  x = g.x + g.gutter + (col < 5 ? col * g.weekdayW : 5 * g.weekdayW + (col - 5) * g.weekendW);
  w = col < 5 ? g.weekdayW : g.weekendW;
  // The month strip before a month's first shown day takes room from that
  // day, shared with the day before it when both sit in one row.
  constexpr int half = MONTH_STRIP / 2;
  if (startsMonth(dayIndex)) {
    const int take = col > 0 && dayIndex > 0 ? MONTH_STRIP - half : MONTH_STRIP;
    x += take;
    w -= take;
  }
  if (col < 6 && startsMonth(dayIndex + 1)) w -= half;
  y = g.y + row * g.rowH;
  h = g.rowH;
  return true;
}

bool PlanActivity::startsMonth(const int dayIndex) const {
  if (dayIndex <= 0) return dayIndex == 0;
  return dayIndex < dayCount && dayOf(days[dayIndex].date) == 1;
}

int PlanActivity::dayAt(const Grid& g, const int px, const int py) const {
  for (int i = 0; i < dayCount; ++i) {
    int x, y, w, h;
    if (cellRect(g, i, x, y, w, h) && px >= x && px < x + w && py >= y && py < y + h) return i;
  }
  return -1;
}

int PlanActivity::WeekLayout::minuteY(const int m) const {
  return gridY + (std::clamp(m, BAR_FROM, BAR_TO) - BAR_FROM) * gridH / (BAR_TO - BAR_FROM);
}

PlanActivity::WeekLayout PlanActivity::weekLayout(const Week& week) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pad = metrics.contentSidePadding / 2;
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  WeekLayout l{};
  l.x = pad;
  l.gutter = renderer.getTextWidth(SMALL_FONT_ID, "20") + 6;
  const int w = renderer.getScreenWidth() - 2 * pad - l.gutter;
  // Five weekday columns, weekend columns half as wide (as in the overview).
  l.weekdayW = w * 2 / 11;
  l.weekendW = l.weekdayW / 2;
  l.headY = metrics.topPadding + 2;  // no header
  l.headH = lineH + 8;
  l.allDayY = l.headY + l.headH;
  bool anyAllDay = false;
  for (const auto& d : week.days) {
    for (const Entry& e : d) anyAllDay = anyAllDay || e.allDay;
  }
  l.allDayH = anyAllDay ? smallH + 6 : 0;
  l.gridY = l.allDayY + l.allDayH + smallH / 2 + 2;
  // The grid runs down to the button hints; detailY is its lower edge.
  l.detailY = renderer.getScreenHeight() - metrics.buttonHintsHeight - 4;
  l.gridH = std::max(1, l.detailY - smallH / 2 - 4 - l.gridY);
  return l;
}

// ── Rendering ──────────────────────────────────────────────────────────────

void PlanActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();

  if (state == State::OVERVIEW) {
    renderOverview();
  } else if (state == State::WEEK) {
    renderWeek();
  } else {
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, "Verfügbarkeit");
    const int lh = renderer.getLineHeight(UI_10_FONT_ID);
    const int top = (pageHeight - lh) / 2;
    if (state == State::FAILED) {
      renderer.drawCenteredText(UI_10_FONT_ID, top, "Keine Daten abrufbar", true, EpdFontFamily::BOLD);
      const auto lines =
          renderer.wrappedText(UI_10_FONT_ID, error.c_str(), pageWidth - 2 * metrics.contentSidePadding, 3);
      int y = top + lh + 10;
      for (const auto& line : lines) {
        renderer.drawCenteredText(UI_10_FONT_ID, y, line.c_str());
        y += lh;
      }
      const auto labels = mappedInput.mapLabels(tr(STR_BACK), configOk ? tr(STR_RETRY) : "", "", "");
      GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    } else {
      renderer.drawCenteredText(UI_10_FONT_ID, top, tr(STR_LOADING));
    }
  }
  // Switching between overview and week leaves ghosts with a fast refresh.
  const bool switched = state != shownState && (state == State::OVERVIEW || state == State::WEEK) &&
                        (shownState == State::OVERVIEW || shownState == State::WEEK);
  shownState = state;
  renderer.displayBuffer(switched ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
}

void PlanActivity::renderOverview() {
  // Each day is a small upright timeline like a week column: 07 h at the top,
  // 20 h at the bottom, busy time light gray on a pale strip.
  const Grid g = gridLayout();
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  const int numW = renderer.getTextWidth(SMALL_FONT_ID, "28") + 4;

  for (int i = 0; i < dayCount; ++i) {
    int x, y, w, h;
    if (!cellRect(g, i, x, y, w, h)) continue;
    const Day& d = days[i];
    const bool weekend = d.weekday == 0 || d.weekday == 6;
    const auto numStyle = today == d.date ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;

    // Month name upright in the strip before the month's first shown day.
    if (startsMonth(i)) {
      const char* name = MONTHS[monthOf(d.date) - 1];
      const int tw = renderer.getTextWidth(SMALL_FONT_ID, name);
      renderer.drawTextRotated90CW(SMALL_FONT_ID, x - MONTH_STRIP + (MONTH_STRIP - smallH) / 2, y + (h + tw) / 2, name);
    }

    char num[3];
    snprintf(num, sizeof(num), "%d", dayOf(d.date));
    int bx, by, bw, bh;
    if (weekend) {
      // Narrow: number on top, strip below.
      const int tw = renderer.getTextWidth(SMALL_FONT_ID, num, numStyle);
      renderer.drawText(SMALL_FONT_ID, x + (w - tw) / 2, y + 1, num, true, numStyle);
      bx = x + 3;
      by = y + smallH + 1;
      bw = w - 6;
      bh = h - smallH - 4;
    } else {
      bx = x + numW + 2;
      // Right-aligned against the strip, so "4" and "24" sit at the same gap.
      const int tw = renderer.getTextWidth(SMALL_FONT_ID, num, numStyle);
      renderer.drawText(SMALL_FONT_ID, bx - 5 - tw, y + 2, num, true, numStyle);
      by = y + 3;
      bw = w - numW - 5;
      bh = h - 6;
    }

    // Free and busy at a glance: free time white inside a faint dotted
    // outline, partner time (family, Kita) light gray, own work black.
    // Partner time never blocks the day.
    const auto paintRanges = [&](const std::array<std::array<uint16_t, 2>, deskleaf::plan::MAX_RANGES>& ranges,
                                 const int count, const Color color) {
      for (int r = 0; r < count; ++r) {
        const int a = std::clamp<int>(ranges[r][0], BAR_FROM, BAR_TO);
        const int b = std::clamp<int>(ranges[r][1], BAR_FROM, BAR_TO);
        if (b <= a) continue;
        const int y0 = by + (a - BAR_FROM) * bh / (BAR_TO - BAR_FROM);
        const int y1 = by + (b - BAR_FROM) * bh / (BAR_TO - BAR_FROM);
        renderer.fillRoundedRect(bx, y0, bw, std::max(2, y1 - y0), std::min(3, std::max(1, (y1 - y0) / 2)), color);
      }
    };
    const bool anything = d.allDay || d.otherAllDay || d.rangeCount > 0 || d.otherRangeCount > 0;
    if (d.holiday && !anything) {
      fillArea(renderer, x + 2, y + 2, w - 4, h - 4, true);  // the whole day pale, no strip
    } else if (bw > 3 && bh > 3) {
      if (d.allDay) {
        renderer.fillRoundedRect(bx, by, bw, bh, 3, Color::Black);
      } else if (!weekend || anything) {
        if (d.otherAllDay) {
          renderer.fillRoundedRect(bx, by, bw, bh, 3, Color::LightGray);
        } else {
          dottedOutline(renderer, bx, by, bw, bh);
        }
        paintRanges(d.otherRanges, d.otherRangeCount, Color::LightGray);
        paintRanges(d.ranges, d.rangeCount, Color::Black);
        if (!weekend) {
          const int noon = by + (NOON - BAR_FROM) * bh / (BAR_TO - BAR_FROM);
          renderer.drawLine(bx - 4, noon, bx - 2, noon, true);
        }
      }
    }

    if (i == selected) {
      renderer.drawRoundedRect(x, y, w, h, 3, 5, true);
    } else if (today == d.date) {
      renderer.drawRoundedRect(x + 1, y + 1, w - 2, h - 2, 1, 4, true);
    }
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "Woche", "<", ">");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void PlanActivity::renderWeek() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const Week* week = findWeek(weekMonday);
  if (!week) return;

  const WeekLayout l = weekLayout(*week);
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  const int right = l.colX(5) + l.colW(5);
  const int gridBottom = l.minuteY(BAR_TO);
  const Entry* chosen = weekEntry >= 0 && weekEntry < static_cast<int>(week->days[weekDay].size())
                            ? &week->days[weekDay][weekEntry]
                            : nullptr;

  // No header. Reminders sit in unused corners: the calendar week upright
  // above the hours, the month bottom right (Sa/So evenings are mostly empty).
  {
    std::string kw = "KW " + std::to_string(deskleaf::plan::isoWeek(weekMonday));
    const int room = l.gridY - smallH / 2 - 2 - l.headY;
    if (renderer.getTextWidth(SMALL_FONT_ID, kw.c_str()) > room) kw.erase(2, 1);  // "KW53"
    const int tw = renderer.getTextWidth(SMALL_FONT_ID, kw.c_str());
    renderer.drawTextRotated90CW(SMALL_FONT_ID, l.x, l.headY + (room + tw) / 2, kw.c_str());
    const std::string months = weekMonths(weekMonday);
    const int mw = renderer.getTextWidth(SMALL_FONT_ID, months.c_str());
    renderer.drawText(SMALL_FONT_ID, right - mw - 2, gridBottom - smallH - 2, months.c_str());
  }

  // Hour lines and labels, 13:00 darker (half-day split).
  for (int h = BAR_FROM / 60; h <= BAR_TO / 60; ++h) {
    const int y = l.minuteY(h * 60);
    dottedRule(renderer, l.x + l.gutter, right, y, h * 60 == NOON);
    char label[3];
    snprintf(label, sizeof(label), "%02d", h);
    renderer.drawText(SMALL_FONT_ID, l.x, y - smallH / 2, label);
  }

  for (int c = 0; c < WeekLayout::COLUMNS; ++c) {
    const int x = l.colX(c);
    const int w = l.colW(c);
    const int lastDay = c < 5 ? c : 6;
    const bool selCol = WeekLayout::colOf(weekDay) == c;

    // Day header: "Mo 11", only the number when the column is too narrow;
    // the weekend column reads "Sa/So".
    char head[8];
    const std::string date = deskleaf::plan::addDays(weekMonday, c);
    if (c < 5) {
      snprintf(head, sizeof(head), "%s %d", WEEKDAYS[c + 1], dayOf(date.c_str()));
    } else {
      snprintf(head, sizeof(head), "Sa/So");
    }
    // Like the calendar: bold heads, the selected one a black pill.
    int headFont = UI_10_FONT_ID;
    EpdFontFamily::Style headStyle = EpdFontFamily::BOLD;
    if (renderer.getTextWidth(headFont, head, headStyle) + 6 > w) {
      headFont = SMALL_FONT_ID;
      headStyle = EpdFontFamily::REGULAR;
    }
    const char* label = c < 5 && renderer.getTextWidth(headFont, head, headStyle) + 4 > w ? head + 3 : head;
    bool isToday = false;
    for (int d = c; d <= lastDay; ++d) isToday = isToday || deskleaf::plan::addDays(weekMonday, d) == today;
    if (selCol) renderer.fillRoundedRect(x + 1, l.headY, w - 2, l.headH, 4, Color::Black);
    const int tw = renderer.getTextWidth(headFont, label, headStyle);
    const int ty0 = l.headY + (l.headH - renderer.getLineHeight(headFont)) / 2;
    renderer.drawText(headFont, x + (w - tw) / 2, ty0, label, !selCol, headStyle);
    if (isToday) renderer.drawLine(x + 4, l.headY + l.headH - 3, x + w - 5, l.headY + l.headH - 3, 2, !selCol);

    // All-day strip: the column's first all-day entry, "+" when there are more.
    if (l.allDayH > 0) {
      int count = 0;
      const Entry* first = nullptr;
      for (int d = c; d <= lastDay; ++d) {
        for (const Entry& e : week->days[d]) {
          if (!e.allDay) continue;
          if (!first) first = &e;
          ++count;
        }
      }
      if (first) {
        const int ay = l.allDayY + 2;
        const int ah = l.allDayH - 4;
        fillArea(renderer, x + 2, ay, w - 4, ah, first->other);
        std::string text = entryTitle(*first);
        if (count > 1) text = "+" + std::to_string(count - 1) + " " + text;
        const std::string cut = renderer.truncatedText(SMALL_FONT_ID, text.c_str(), w - 7);
        renderer.drawText(SMALL_FONT_ID, x + 4, ay + 1, cut.c_str());
        if (chosen && chosen->allDay && selCol) renderer.drawRoundedRect(x + 1, ay - 1, w - 2, ah + 2, 2, 4, true);
      }
    }

    for (int d = c; d <= lastDay; ++d) {
      const auto& entries = week->days[d];
      const bool sel = d == weekDay;
      // Timeline blocks: partner time first, own entries on top of it.
      const auto dayBlocks = deskleaf::plan::blocks(entries);
      for (const auto& b : dayBlocks) {
        // Entries outside 07-20 h stay inside the grid, as thin blocks at its edges.
        // A pixel off each end keeps back-to-back blocks apart.
        const int y0 = std::min(l.minuteY(b.from), gridBottom - 6) + 1;
        const int y1 = std::max(l.minuteY(b.to) - 1, y0 + 5);
        // Calendar look: frameless areas. Where own and
        // partner time overlap they share the column: own two thirds on the
        // left, partner a third on the right, with a small gap between.
        bool shared = false;
        for (const auto& o : dayBlocks) shared = shared || (o.other != b.other && o.from < b.to && b.from < o.to);
        const int inner = w - 4;
        const int split = inner * 2 / 3;
        const int bx = shared && b.other ? x + 2 + split + 2 : x + 2;
        const int bw = !shared ? inner : (b.other ? inner - split - 2 : split);
        // Each entry gets its own area; later ones in a cluster step right and
        // carry a white outline, so a short entry inside a long one stays visible.
        struct Area {
          int x, y, w, h;
        };
        std::vector<Area> areas;
        areas.reserve(b.items.size());
        for (size_t k = 0; k < b.items.size(); ++k) {
          const Entry& e = entries[b.items[k]];
          const int ey0 = std::min(l.minuteY(e.from), gridBottom - 6) + 1;
          const int ey1 = std::max(l.minuteY(e.to) - 1, ey0 + 5);
          const int ox = static_cast<int>(std::min<size_t>(k, 2)) * 5;
          const Area a{bx + ox, ey0, bw - ox, ey1 - ey0};
          if (k > 0) renderer.fillRoundedRect(a.x - 2, a.y - 2, a.w + 2, a.h + 4, 5, Color::White);
          fillArea(renderer, a.x, a.y, a.w, a.h, b.other);
          areas.push_back(a);
        }
        for (size_t k = 0; k < b.items.size(); ++k) {
          if (sel && &entries[b.items[k]] == chosen) {
            const Area& a = areas[k];
            renderer.drawRoundedRect(a.x - 1, a.y - 1, a.w + 2, a.h + 2, 2, 5, true);
          }
        }

        // Per entry, from its own start (or below the text above): bold title
        // (two lines), then the time.
        const int titleH = renderer.getLineHeight(UI_10_FONT_ID);
        const auto titleStyle = b.other ? EpdFontFamily::REGULAR : EpdFontFamily::BOLD;
        int ty = y0 + 2;
        for (size_t k = 0; k < b.items.size(); ++k) {
          const Area& a = areas[k];
          const int tx = a.x + 4;
          const int textW = a.w - 7;
          ty = std::max(ty, a.y + 2);
          if (textW < 20 || ty + smallH > y1) continue;  // narrow partner strips stay plain
          const Entry& e = entries[b.items[k]];
          const std::string title = entryTitle(e);
          const bool big = ty + titleH <= y1;
          const int font = big ? UI_10_FONT_ID : SMALL_FONT_ID;
          const int lh = big ? titleH : smallH;
          const auto style = big ? titleStyle : EpdFontFamily::REGULAR;
          for (const auto& line : renderer.wrappedText(font, title.c_str(), textW, 2, style)) {
            if (ty + lh > y1) break;
            renderer.drawText(font, tx, ty, line.c_str(), true, style);
            ty += lh;
          }
          if (ty + smallH <= y1) {
            const std::string when = clock(e.from) + "–" + clock(e.to);
            const std::string t = renderer.truncatedText(SMALL_FONT_ID, when.c_str(), textW);
            renderer.drawText(SMALL_FONT_ID, tx, ty, t.c_str());
            ty += smallH;
          }
          ty += 3;
        }
      }
    }
  }

  // Only with an entry selected: a card over the bottom of the grid with
  // the full title, date, time and place.
  if (chosen) {
    const int left = metrics.contentSidePadding;
    const int width = pageWidth - 2 * left;
    const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
    const std::string title = entryTitle(*chosen);
    const auto lines = renderer.wrappedText(UI_10_FONT_ID, title.c_str(), width - 16, 2, EpdFontFamily::BOLD);
    const int cardH = static_cast<int>(lines.size()) * lineH + smallH + 16;
    const int cardY = l.detailY - cardH - 4;
    renderer.fillRoundedRect(left - 4, cardY - 4, width + 8, cardH + 8, 8, Color::White);
    renderer.drawRoundedRect(left, cardY, width, cardH, 2, 6, true);
    int y = cardY + 6;
    for (const auto& line : lines) {
      renderer.drawText(UI_10_FONT_ID, left + 8, y, line.c_str(), true, EpdFontFamily::BOLD);
      y += lineH;
    }
    const std::string selDate = deskleaf::plan::addDays(weekMonday, weekDay);
    std::string info = shortDate(selDate.c_str(), (weekDay + 1) % 7) + " · ";
    info += chosen->allDay ? "ganztägig" : clock(chosen->from) + "–" + clock(chosen->to);
    if (chosen->free) info += " · frei";
    if (!chosen->place.empty()) info += " · " + chosen->place;
    const std::string cut = renderer.truncatedText(SMALL_FONT_ID, info.c_str(), width - 16);
    renderer.drawText(SMALL_FONT_ID, left + 8, y + 2, cut.c_str());
  }

  const auto labels = mappedInput.mapLabels("Übersicht", "Termin", "<", ">");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

#endif  // DESKLEAF_CALENDAR
