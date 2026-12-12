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
#include "deskleaf/DeskleafWifiSync.h"
#include "fontIds.h"

namespace {
constexpr size_t MAX_CONFIG_SIZE = 1024;
constexpr size_t MAX_BODY_SIZE = 32 * 1024;
// Bar span in the overview: 07:00-20:00, with a tick at 13:00 (half-day split).
constexpr int BAR_FROM = 7 * 60;
constexpr int BAR_TO = 20 * 60;
constexpr int NOON = 13 * 60;
// The radio goes off after this long without a fetch; the next one rejoins.
constexpr unsigned long WIFI_IDLE_MS = 60 * 1000;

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
std::string shortDate(const deskleaf::plan::Day& d) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%s %d.%d.", WEEKDAYS[d.weekday % 7], dayOf(d.date), monthOf(d.date));
  return buf;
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

void PlanActivity::loadDay() {
  std::string body;
  const bool ok = fetch(std::string("/plan/api/tag?d=") + days[selected].date, body);
  RenderLock lock(*this);
  if (!ok) {
    state = State::FAILED;
    return;
  }
  if (deskleaf::plan::parseDay(body, entries) < 0) {
    error = "Antwort unlesbar";
    state = State::FAILED;
    return;
  }
  state = State::DAY;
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
  entries.clear();
  entries.shrink_to_fit();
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

void PlanActivity::loop() {
  using B = MappedInputManager::Button;

  // Network work runs here, after the "loading" frame is on screen.
  if (pending != Pending::NONE) {
    const Pending job = pending;
    pending = Pending::NONE;
    requestUpdateAndWait();
    if (!ensureOnline()) {
      RenderLock lock(*this);
      state = State::FAILED;
    } else {
      job == Pending::OVERVIEW ? loadOverview() : loadDay();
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
      if (tapped) {
        const int hit = dayAt(gridLayout(), tx, ty);
        if (hit >= 0) {
          selected = hit;
          state = State::LOADING;
          pending = Pending::DAY;
          requestUpdate();
        }
        return;
      }
      if (mappedInput.wasPressed(B::Confirm)) {
        state = State::LOADING;
        pending = Pending::DAY;
        requestUpdate();
        return;
      }
      if (mappedInput.wasPressed(B::Left)) moveSelection(-1);
      if (mappedInput.wasPressed(B::Right)) moveSelection(+1);
      if (mappedInput.wasPressed(B::Up) || mappedInput.wasPressed(B::PageBack)) moveSelection(-7);
      if (mappedInput.wasPressed(B::Down) || mappedInput.wasPressed(B::PageForward)) moveSelection(+7);
      break;
    }
    case State::DAY: {
      if (mappedInput.wasPressed(B::Back) || mappedInput.wasPressed(B::Confirm) || tapped) {
        state = State::OVERVIEW;
        requestUpdate();
        return;
      }
      const bool prev = mappedInput.wasPressed(B::Left) || mappedInput.wasPressed(B::PageBack);
      const bool next = mappedInput.wasPressed(B::Right) || mappedInput.wasPressed(B::PageForward);
      if ((prev && selected > 0) || (next && selected < dayCount - 1)) {
        selected += next ? 1 : -1;
        state = State::LOADING;
        pending = Pending::DAY;
        requestUpdate();
      }
      break;
    }
    case State::FAILED:
      if (mappedInput.wasPressed(B::Back) || tapped) {
        // With an overview loaded, a failed day goes back to it instead of leaving.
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
        pending = dayCount > 0 ? Pending::DAY : Pending::OVERVIEW;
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
  g.y = metrics.topPadding + metrics.headerHeight + 4;
  g.w = renderer.getScreenWidth() - 2 * pad;
  g.h = renderer.getScreenHeight() - g.y - metrics.buttonHintsHeight - 4;
  g.gutter = renderer.getTextWidth(SMALL_FONT_ID, "Mär") + 6;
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
  y = g.y + row * g.rowH;
  h = g.rowH;
  return true;
}

int PlanActivity::dayAt(const Grid& g, const int px, const int py) const {
  for (int i = 0; i < dayCount; ++i) {
    int x, y, w, h;
    if (cellRect(g, i, x, y, w, h) && px >= x && px < x + w && py >= y && py < y + h) return i;
  }
  return -1;
}

// ── Rendering ──────────────────────────────────────────────────────────────

void PlanActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();

  if (state == State::OVERVIEW) {
    renderOverview();
  } else if (state == State::DAY) {
    renderDay();
  } else {
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, "Plan");
    const int lh = renderer.getLineHeight(UI_10_FONT_ID);
    const int top = (pageHeight - lh) / 2;
    if (state == State::FAILED) {
      renderer.drawCenteredText(UI_10_FONT_ID, top, "Plan nicht verfügbar", true, EpdFontFamily::BOLD);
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
  renderer.displayBuffer();
}

void PlanActivity::renderOverview() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const Day& sel = days[selected];
  const std::string subtitle = shortDate(sel);
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, "Plan", subtitle.c_str());

  const Grid g = gridLayout();
  const int smallH = renderer.getLineHeight(SMALL_FONT_ID);
  int lastMonth = 0;

  for (int i = 0; i < dayCount; ++i) {
    int x, y, w, h;
    if (!cellRect(g, i, x, y, w, h)) continue;
    const Day& d = days[i];
    const bool weekend = d.weekday == 0 || d.weekday == 6;

    // Month label in the gutter on the row where the month first appears.
    const int month = monthOf(d.date);
    if (month != lastMonth) {
      renderer.drawText(SMALL_FONT_ID, g.x, y + 2, MONTHS[(month + 11) % 12], true, EpdFontFamily::BOLD);
      lastMonth = month;
    }

    const int ix = x + 1;
    const int iy = y + 1;
    const int iw = w - 2;
    const int ih = h - 2;
    if (d.holiday) renderer.fillRectDither(ix, iy, iw, ih, LightGray);
    if (dayOf(d.date) == 1) renderer.drawLine(x, y, x, y + h - 1, 2, true);  // month boundary

    char num[3];
    snprintf(num, sizeof(num), "%d", dayOf(d.date));
    renderer.drawText(SMALL_FONT_ID, ix + 2, iy, num, true,
                      today == d.date ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);

    // Workload bar 07-20 h.
    const int barH = std::max(4, std::min(10, ih - smallH - 3));
    const int barY = iy + ih - barH - 2;
    const int barX = ix + 2;
    const int barW = iw - 4;
    if (barW > 4 && barY > iy + smallH - 2) {
      if (d.allDay) {
        renderer.fillRectDither(barX, barY, barW, barH, DarkGray);
      } else if (!weekend || d.rangeCount > 0) {
        renderer.drawRect(barX, barY, barW, barH, true);
        for (int r = 0; r < d.rangeCount; ++r) {
          const int a = std::clamp<int>(d.ranges[r][0], BAR_FROM, BAR_TO);
          const int b = std::clamp<int>(d.ranges[r][1], BAR_FROM, BAR_TO);
          if (b <= a) continue;
          const int x0 = barX + (a - BAR_FROM) * barW / (BAR_TO - BAR_FROM);
          const int x1 = barX + (b - BAR_FROM) * barW / (BAR_TO - BAR_FROM);
          renderer.fillRect(x0, barY, std::max(1, x1 - x0), barH, true);
        }
        const int noon = barX + (NOON - BAR_FROM) * barW / (BAR_TO - BAR_FROM);
        renderer.drawLine(noon, barY - 2, noon, barY - 1, true);
      }
    }

    if (i == selected) {
      renderer.drawRect(x, y, w, h, 3, true);
    } else if (today == d.date) {
      renderer.drawRect(x + 1, y + 1, w - 2, h - 2, 1, true);
    }
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "Tag", "<", ">");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void PlanActivity::renderDay() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const Day& d = days[selected];
  char title[24];
  snprintf(title, sizeof(title), "%s %d.%d.%.4s", WEEKDAYS[d.weekday % 7], dayOf(d.date), monthOf(d.date), d.date);
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, title);

  const int left = metrics.contentSidePadding;
  const int right = pageWidth - metrics.contentSidePadding;
  const int bottom = pageHeight - metrics.buttonHintsHeight - 4;
  const int lh = renderer.getLineHeight(UI_10_FONT_ID);
  const int sh = renderer.getLineHeight(SMALL_FONT_ID);
  const int timeW = renderer.getTextWidth(UI_10_FONT_ID, "00:00–00:00", EpdFontFamily::BOLD) + 12;
  int y = metrics.topPadding + metrics.headerHeight + 10;

  if (entries.empty()) {
    renderer.drawText(UI_10_FONT_ID, left, y, d.holiday ? "Feiertag, keine Termine" : "Keine Termine");
  }
  for (const Entry& e : entries) {
    if (y + lh > bottom) {
      renderer.drawText(SMALL_FONT_ID, left, y, "…");
      break;
    }
    const std::string when = e.allDay ? "ganztägig" : clock(e.from) + "–" + clock(e.to);
    renderer.drawText(UI_10_FONT_ID, left, y, when.c_str(), true, EpdFontFamily::BOLD);
    const std::string text = e.free ? "(frei) " + e.title : e.title;
    const auto lines = renderer.wrappedText(UI_10_FONT_ID, text.c_str(), right - left - timeW, 2);
    int ly = y;
    for (const auto& line : lines) {
      renderer.drawText(UI_10_FONT_ID, left + timeW, ly, line.c_str());
      ly += lh;
    }
    if (lines.empty()) ly += lh;
    if (!e.place.empty() && ly + sh <= bottom) {
      const std::string place = renderer.truncatedText(SMALL_FONT_ID, e.place.c_str(), right - left - timeW);
      renderer.drawText(SMALL_FONT_ID, left + timeW, ly, place.c_str());
      ly += sh;
    }
    y = ly + 8;
    renderer.drawLine(left, y - 4, right, y - 4, true);
  }

  const auto labels = mappedInput.mapLabels("Übersicht", "Übersicht", "<", ">");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

#endif  // DESKLEAF_CALENDAR
