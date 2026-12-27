#include "CalendarView.h"

#if DESKLEAF_CALENDAR

#include <EpdFontFamily.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "DeskleafDayPhoto.h"
#include "EventIcons.h"
#include "FreeDayArt.h"
#include "fontIds.h"

namespace deskleaf::view {

namespace {

constexpr int kMargin = 8;
constexpr int kAxisW = 30;  // hour labels left of the timeline
constexpr int kColGap = 8;
constexpr int kRowGap = 3;  // white above and below each box, so back-to-back events stay apart
constexpr int kMinBoxH = 26;
// The family calendar was red on the 4-color Deskleaf; here dark gray with black text.
constexpr const char* kFamilyCalendar = "Ohana";

const char* platformLabel(MeetingPlatform p) {
  switch (p) {
    case MeetingPlatform::Teams:
      return "Teams";
    case MeetingPlatform::Meet:
      return "Meet";
    case MeetingPlatform::Ne:
      return "NE";
    case MeetingPlatform::LinkedIn:
      return "LinkedIn";
    case MeetingPlatform::Phone:
      return "Telefon";
    case MeetingPlatform::Zoom:
      return "Zoom";
    case MeetingPlatform::Webex:
      return "Webex";
    case MeetingPlatform::None:
      break;
  }
  return nullptr;
}

std::string hhmm(int minutes) {
  char buf[6];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
  return buf;
}

// Line of small markers under the title: platform, series, attachment, attendees.

// Draws wrapped lines and returns the y after the last one; stops at maxY.
int drawLines(const GfxRenderer& r, int font, int x, int y, int w, const std::string& text, int maxLines, int maxY,
              bool black, EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  if (text.empty() || maxLines <= 0) return y;
  const int lh = r.getLineHeight(font);
  const int fit = std::max(0, (maxY - y) / lh);
  const int lines = std::min(maxLines, fit);
  if (lines <= 0) return y;
  // Line breaks in notes start a new paragraph; the font has no glyph for them.
  int left = lines;
  bool gap = false;
  bool drewAny = false;
  size_t start = 0;
  while (start <= text.size() && left > 0) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string para = text.substr(start, end - start);
    para.erase(std::remove(para.begin(), para.end(), '\r'), para.end());
    start = end + 1;
    if (para.find_first_not_of(" \t") == std::string::npos) {
      gap = drewAny;  // blank line: half a line of space before the next paragraph
      continue;
    }
    if (gap) {
      y += lh / 2;
      gap = false;
      if (y + lh > maxY) break;
    }
    for (const std::string& line : r.wrappedText(font, para.c_str(), w, left, style)) {
      r.drawText(font, x, y, line.c_str(), black, style);
      y += lh;
      --left;
      drewAny = true;
    }
  }
  return y;
}

void dottedRect(const GfxRenderer& r, int x, int y, int w, int h) {
  for (int i = x; i < x + w; i += 3) {
    r.drawPixel(i, y);
    r.drawPixel(i, y + h - 1);
  }
  for (int j = y; j < y + h; j += 3) {
    r.drawPixel(x, j);
    r.drawPixel(x + w - 1, j);
  }
}

// 1-bit icon (rows MSB first, padded to bytes), scaled by an integer factor.
void drawIcon(const GfxRenderer& r, const unsigned char* bitmap, int w, int h, int x, int y, int scale, bool black) {
  const int rowBytes = (w + 7) / 8;
  for (int j = 0; j < h; ++j) {
    for (int i = 0; i < w; ++i) {
      if (!(bitmap[j * rowBytes + i / 8] & (0x80 >> (i % 8)))) continue;
      for (int dy = 0; dy < scale; ++dy) {
        for (int dx = 0; dx < scale; ++dx) r.drawPixel(x + i * scale + dx, y + j * scale + dy, black);
      }
    }
  }
}

// Where the event happens: a call service, or a pin for a physical place.
const unsigned char* placeIcon(const CalEvent& e) {
  switch (e.platform()) {
    case MeetingPlatform::Teams:
      return icons::kTeams;
    case MeetingPlatform::Meet:
      return icons::kMeet;
    case MeetingPlatform::Ne:
      return icons::kNE;
    case MeetingPlatform::LinkedIn:
      return icons::kLinkedIn;
    case MeetingPlatform::Phone:
      return icons::kPhone;
    case MeetingPlatform::Zoom:
      return icons::kZoom;
    case MeetingPlatform::Webex:
      return icons::kWebex;
    case MeetingPlatform::None:
      break;
  }
  return e.isOnSite() ? icons::kOnSite : nullptr;
}

// Notes in the detail view: the Markdown subset of parseNotes() with headings,
// drawn bullets and task boxes, and rules. Draws blocks from `firstBlock` on as
// long as they fit whole; returns the first block left for the next page, or
// -1 when everything was drawn. A block taller than an empty page is cut.
int drawNotes(const GfxRenderer& r, const std::vector<NoteBlock>& blocks, const int firstBlock, const int x, int y,
              const int w, const int bottom) {
  const int lh = r.getLineHeight(UI_10_FONT_ID);
  const int pageTop = y;
  for (int i = std::max(0, firstBlock); i < static_cast<int>(blocks.size()); ++i) {
    const NoteBlock& b = blocks[i];
    const bool first = y == pageTop;
    int font = UI_10_FONT_ID;
    auto style = EpdFontFamily::REGULAR;
    int gapBefore = 0;
    int textX = x;
    switch (b.kind) {
      case NoteBlock::Kind::Blank:
        if (!first) y += lh / 2;
        continue;
      case NoteBlock::Kind::Rule:
        if (y + lh > bottom) return i;
        y += lh / 3;
        for (int px = x; px < x + w; px += 2) r.drawPixel(px, y);
        y += lh / 3;
        continue;
      case NoteBlock::Kind::Heading1:
        font = UI_12_FONT_ID;
        style = EpdFontFamily::BOLD;
        gapBefore = first ? 0 : lh / 3;
        break;
      case NoteBlock::Kind::Heading2:
        style = EpdFontFamily::BOLD;
        gapBefore = first ? 0 : lh / 4;
        break;
      case NoteBlock::Kind::Paragraph:
        break;
      case NoteBlock::Kind::Bullet:
      case NoteBlock::Kind::Task:
      case NoteBlock::Kind::TaskDone:
        textX = x + 18 * std::min(b.indent, 4) + 18;
        break;
    }
    const int width = w - (textX - x);
    const int lines = static_cast<int>(r.wrappedText(font, b.text.c_str(), width, 200, style).size());
    const int height = gapBefore + std::max(1, lines) * r.getLineHeight(font);
    // Keep a block for the next page unless it alone does not fit a page.
    if (y + height > bottom && !first) return i;
    y += gapBefore;
    if (textX != x) {
      const int ix = textX - 18;
      const int mid = y + lh / 2;
      if (b.kind == NoteBlock::Kind::Bullet) {
        r.fillRect(ix + 3, mid - 2, 5, 5, true);
      } else {
        constexpr int kBox = 12;
        r.drawRect(ix, mid - kBox / 2, kBox, kBox, true);
        if (b.kind == NoteBlock::Kind::TaskDone) {
          r.drawLine(ix + 2, mid, ix + 5, mid + 3, true);
          r.drawLine(ix + 5, mid + 3, ix + 10, mid - 3, true);
        }
      }
    }
    y = drawLines(r, font, textX, y, width, b.text, 200, bottom, true, style);
    if (y + lh > bottom && i + 1 < static_cast<int>(blocks.size())) return i + 1;
  }
  return -1;
}

}  // namespace

// Event fills: own events 25 % (LightGray), the family calendar paler with
// 12.5 % dots - as in the week and the quarter.
void fillFaint(const GfxRenderer& r, const int x, const int y, const int w, const int h) {
  r.fillRect(x, y, w, h, false);
  for (int yy = y + (y & 1); yy < y + h; yy += 2) {
    const int phase = (yy / 2) % 2 * 2;  // diagonal grid: every 4th pixel, every 2nd row
    for (int xx = x + ((phase - x) % 4 + 4) % 4; xx < x + w; xx += 4) r.drawPixel(xx, yy);
  }
}

namespace {

// Dark-gray ring with the event's fill inside.
void fillEventBox(const GfxRenderer& r, const int x, const int y, const int w, const int h, const int radius,
                  const bool family) {
  r.fillRoundedRect(x, y, w, h, radius, Color::DarkGray);
  if (family) {
    r.fillRoundedRect(x + 1, y + 1, w - 2, h - 2, radius - 1, Color::White);
    fillFaint(r, x + 2, y + 2, w - 4, h - 4);
  } else {
    r.fillRoundedRect(x + 1, y + 1, w - 2, h - 2, radius - 1, Color::LightGray);
  }
}

// The companies of an event's attendees, in order: "Signal-Iduna, Tudock".
std::string companiesLine(const std::vector<std::string>& attendees) {
  std::string out;
  for (const AttendeeGroup& g : groupAttendees(attendees)) {
    if (g.company.empty()) continue;
    out += (out.empty() ? "" : ", ") + g.company;
  }
  return out;
}

void drawEventBox(const GfxRenderer& r, const CalEvent& e, const std::string& dayIso, int x, int y, int w, int h) {
  const bool family = e.calendar == kFamilyCalendar && !e.isCancelled;
  const bool textBlack = true;  // black reads better on the dithered dark gray than white
  if (e.isCancelled) {
    r.fillRect(x, y, w, h, false);
    dottedRect(r, x, y, w, h);
  } else {
    fillEventBox(r, x, y, w, h, 4, family);
  }
  if (e.isImportant()) r.fillRect(x, y, 4, h, textBlack);

  // Title-row icons are 20 px; the Obsidian mark is 12 px, 2x when there is room.
  const int scale = h >= 26 ? 2 : 1;
  const int iconPx = 12 * scale;
  const int maxY = y + h - 2;
  const int titleH = r.getLineHeight(UI_10_FONT_ID);
  const int iconY = y + 3 + std::max(-1, (titleH - icons::kSize) / 2);

  // Right side, filled right to left: where it happens, then series, attachment.
  int right = x + w - 4;
  const auto pushIcon = [&](const unsigned char* bitmap) {
    right -= icons::kSize;
    drawIcon(r, bitmap, icons::kSize, icons::kSize, right, iconY, 1, textBlack);
    right -= 3;
  };
  if (const unsigned char* place = placeIcon(e)) pushIcon(place);
  if (e.isRecurring) pushIcon(e.isMoved ? icons::kSeriesMoved : icons::kSeries);
  if (e.hasAttachments) pushIcon(icons::kAttachment);
  const bool hasNote = e.hasObsidianNote || e.location.find("obsidian://") != std::string::npos;
  if (hasNote && h >= iconPx + 8 + titleH) {
    drawIcon(r, icons::kObsidian, 12, 12, x + w - 4 - iconPx, y + h - 3 - iconPx, scale, textBlack);
  }

  const int tx = x + 6;
  const int titleW = right - tx - 2;
  const int smallH = r.getLineHeight(SMALL_FONT_ID);
  const bool oneLine = h - 6 < titleH + smallH;
  // Who: the companies involved; without any, the organizer and how many others.
  std::string who = companiesLine(e.attendees);
  if (who.empty()) {
    who = e.organizerName();
    const int n = e.attendees.empty() ? e.numAttendees : static_cast<int>(e.attendees.size());
    if (n > 0) who += (who.empty() ? "+" : " +") + std::to_string(n);
  }

  int cy = y + 3;
  if (oneLine) {
    // No room for a second line: the organizer follows the title, smaller.
    std::string org = who;
    int orgW = org.empty() ? 0 : r.getTextWidth(SMALL_FONT_ID, org.c_str());
    if (orgW > titleW * 2 / 5) {
      org = r.truncatedText(SMALL_FONT_ID, org.c_str(), titleW * 2 / 5);
      orgW = r.getTextWidth(SMALL_FONT_ID, org.c_str());
    }
    const int gap = org.empty() ? 0 : 8;
    const std::string title =
        r.truncatedText(UI_10_FONT_ID, e.subject.c_str(), titleW - orgW - gap, EpdFontFamily::BOLD);
    r.drawText(UI_10_FONT_ID, tx, cy, title.c_str(), textBlack, EpdFontFamily::BOLD);
    if (!org.empty()) {
      const int titleEnd = tx + r.getTextWidth(UI_10_FONT_ID, title.c_str(), EpdFontFamily::BOLD);
      r.drawText(SMALL_FONT_ID, titleEnd + gap, cy + (titleH - smallH) / 2 + 1, org.c_str(), textBlack);
    }
    return;
  }
  const int titleLines = h >= 90 ? 2 : 1;
  cy = drawLines(r, UI_10_FONT_ID, tx, cy, titleW, e.subject, titleLines, maxY, textBlack, EpdFontFamily::BOLD);

  const int bx = x + 6;
  const int bw = w - 10;
  // Time, then who: the organizer and how many others are invited.
  std::string meta;
  if (e.lastDate() == e.startDate()) {
    meta = hhmm(e.startMinutes()) + "–" + hhmm(e.endMinutes() % (24 * 60));
  } else if (dayIso == e.startDate()) {
    meta = "ab " + hhmm(e.startMinutes());
  } else {
    meta = "bis " + hhmm(e.endMinutesOn(dayIso) % (24 * 60));
  }
  if (e.isCancelled) meta += "  abgesagt";
  if (!who.empty()) meta += "  ·  " + who;
  cy = drawLines(r, SMALL_FONT_ID, bx, cy, bw, meta, 1, maxY, textBlack);

  const std::string loc = e.place();
  if (!loc.empty()) {
    cy = drawLines(r, SMALL_FONT_ID, bx, cy, bw, loc, 1, maxY, textBlack);
  }

  // Notes (calendar text and the Obsidian note) as plain lines, markup removed.
  if (!e.notes.empty() && cy + r.getLineHeight(SMALL_FONT_ID) <= maxY) {
    drawLines(r, SMALL_FONT_ID, bx, cy + 2, bw - (hasNote ? iconPx + 4 : 0), plainNotes(e.notes), 6, maxY,
              textBlack);
  }
}

}  // namespace

int drawHeader(const GfxRenderer& r, const char* title, const char* subtitle, const Status& status) {
  const int w = r.getScreenWidth();
  const int h = 8 + r.getLineHeight(UI_12_FONT_ID) + r.getLineHeight(UI_10_FONT_ID) + 8;
  r.fillRect(0, 0, w, h, true);
  r.drawText(UI_12_FONT_ID, kMargin + 4, 8, title, false, EpdFontFamily::BOLD);

  // One status line: when the data is from, how it came, and, after an attempt
  // that brought nothing, which way failed: "Stand 16:25 • BT ✕ • WLAN 404".
  // The font has no ✕, so a piece may end in a drawn cross.
  struct Piece {
    std::string text;
    bool cross;
  };
  std::vector<Piece> pieces;
  const bool failed = !status.statusText && !status.active && status.lastAttemptEpoch > status.lastSyncEpoch + 60;
  if (status.statusText) {
    pieces.push_back({status.statusText, false});
  } else if (status.lastSyncEpoch > 0 || failed) {
    char buf[32] = "Stand \xE2\x80\x93";
    if (status.lastSyncEpoch > 0) {
      const time_t t = static_cast<time_t>(status.lastSyncEpoch);
      struct tm lt {};
      localtime_r(&t, &lt);
      std::snprintf(buf, sizeof(buf), "Stand %02d:%02d", lt.tm_hour, lt.tm_min);
    }
    if (failed) {
      // The bridge did not answer; Wi-Fi: no known network, no answer, or the HTTP status.
      pieces.push_back({std::string(buf) + " \xE2\x80\xA2 BT ", true});
      char wifi[24] = "";
      if (status.wifiResult == -1) std::snprintf(wifi, sizeof(wifi), " \xE2\x80\xA2 kein WLAN");
      if (status.wifiResult == -2) std::snprintf(wifi, sizeof(wifi), " \xE2\x80\xA2 WLAN ");
      if (status.wifiResult > 0) std::snprintf(wifi, sizeof(wifi), " \xE2\x80\xA2 WLAN %d", status.wifiResult);
      if (wifi[0]) pieces.push_back({wifi, status.wifiResult == -2});
    } else {
      const char* via = status.via == 1 ? " \xE2\x80\xA2 BT" : status.via == 2 ? " \xE2\x80\xA2 WLAN" : "";
      pieces.push_back({std::string(buf) + via, false});
    }
  }
  // A running sync: its radio inside circling arrows, left of the sync time.
  int textRight = w - kMargin - 4;
  if (status.active) {
    constexpr int kSyncIcon = 24;
    const unsigned char* icon = status.active == 2 ? icons::kSyncWifi : icons::kSyncBluetooth;
    drawIcon(r, icon, kSyncIcon, kSyncIcon, textRight - kSyncIcon, 6, 1, false);
    textRight -= kSyncIcon + 6;
  }
  constexpr int kCross = 8;
  int lineW = 0;
  for (const Piece& p : pieces) lineW += r.getTextWidth(SMALL_FONT_ID, p.text.c_str()) + (p.cross ? kCross : 0);
  int x = textRight - lineW;
  const int crossY = 10 + (r.getLineHeight(SMALL_FONT_ID) - kCross) / 2;
  for (const Piece& p : pieces) {
    r.drawText(SMALL_FONT_ID, x, 10, p.text.c_str(), false);
    x += r.getTextWidth(SMALL_FONT_ID, p.text.c_str());
    if (p.cross) {
      for (int t = 0; t < 2; ++t) {
        r.drawLine(x + t, crossY, x + kCross - 2 + t, crossY + kCross - 1, false);
        r.drawLine(x + t, crossY + kCross - 1, x + kCross - 2 + t, crossY, false);
      }
      x += kCross;
    }
  }
  // A notice (e.g. an update) shares the second row with the subtitle; the
  // subtitle is shortened to end before it.
  int subtitleRight = w - kMargin - 4;
  if (status.notice && !status.statusText) {
    const int tw = r.getTextWidth(SMALL_FONT_ID, status.notice);
    r.drawText(SMALL_FONT_ID, w - kMargin - 4 - tw, 10 + r.getLineHeight(SMALL_FONT_ID), status.notice, false);
    subtitleRight -= tw + 12;
  }
  const std::string sub = r.truncatedText(UI_10_FONT_ID, subtitle, subtitleRight - (kMargin + 4));
  r.drawText(UI_10_FONT_ID, kMargin + 4, 8 + r.getLineHeight(UI_12_FONT_ID), sub.c_str(), false);
  return h;
}

namespace {

struct DaySplit {
  std::string iso;
  std::vector<const CalEvent*> bars;
  std::vector<const CalEvent*> timed;
};

DaySplit splitDay(const std::vector<CalEvent>& events, const Date day) {
  DaySplit d;
  d.iso = isoString(day);
  for (const CalEvent* e : eventsOnDate(events, d.iso)) (e->barOn(d.iso) ? d.bars : d.timed).push_back(e);
  return d;
}

int barHeight(const GfxRenderer& r) { return r.getLineHeight(UI_10_FONT_ID) + 6; }

// Visible hours: 07-17 by default, widened to cover the day's timed events plus
// half an hour of free space below the last one, so the end is visibly the end.
// A segment coming from or running into another day does not stretch the axis.
constexpr int kTailMinutes = 30;
void widenHours(const DaySplit& d, int& firstHour, int& lastHour) {
  for (const CalEvent* e : d.timed) {
    const int s0 = e->startMinutesOn(d.iso);
    const int e0 = e->endMinutesOn(d.iso);
    if (s0 > 0) firstHour = std::min(firstHour, s0 / 60);
    if (e0 < 24 * 60) lastHour = std::max(lastHour, (e0 + kTailMinutes + 59) / 60);
  }
  lastHour = std::min(lastHour, 24);
}

// Day bars from y down; returns the y below them.
int drawBars(const GfxRenderer& r, const DaySplit& d, int x, int w, int y, int bottom, std::vector<HitBox>* hits) {
  const int barH = barHeight(r);
  for (const CalEvent* e : d.bars) {
    if (y + barH > bottom) break;
    const bool family = e->calendar == kFamilyCalendar && !e->isCancelled;
    if (e->isCancelled) {
      dottedRect(r, x, y, w, barH);
    } else {
      fillEventBox(r, x, y, w, barH, 4, family);
    }
    const std::string t = r.truncatedText(UI_10_FONT_ID, e->subject.c_str(), w - 12);
    r.drawText(UI_10_FONT_ID, x + 6, y + 3, t.c_str(), true);
    if (hits) hits->push_back({x, y, w, barH, e});
    y += barH + 3;
  }
  return y;
}

struct Axis {
  int top, bottom, firstHour, lastHour;
  int yOf(int minutes) const {
    const float pxPerMin = static_cast<float>(bottom - top) / ((lastHour - firstHour) * 60);
    return top + static_cast<int>((minutes - firstHour * 60) * pxPerMin);
  }
};

void drawAxis(const GfxRenderer& r, const Axis& a, int lineX0, int lineX1) {
  for (int h = a.firstHour; h <= a.lastHour; ++h) {
    const int ly = a.yOf(h * 60);
    char buf[4];
    std::snprintf(buf, sizeof(buf), "%02d", h % 24);
    // Digits span roughly the lower 70% of the ascender: center them on the line.
    r.drawText(SMALL_FONT_ID, kMargin - 4, ly - r.getFontAscenderSize(SMALL_FONT_ID) * 64 / 100, buf, true);
    for (int x = lineX0; x < lineX1; x += 4) r.drawPixel(x, ly);
  }
}

std::string shortDate(const std::string& iso);  // defined with the detail page

// A box cut off by the bottom of the axis stays open at the bottom (no lower
// border, square corners) and carries a black pill saying where the event
// really ends, so it does not read as ending at the edge.
void drawContinues(const GfxRenderer& r, const CalEvent& e, const std::string& dayIso, int x, int y, int w, int h) {
  const bool family = e.calendar == kFamilyCalendar && !e.isCancelled;
  // Open bottom: the side rings run straight down, the fill reaches the edge.
  constexpr int kOpen = 6;
  const int oy = y + h - kOpen;
  if (family || e.isCancelled) {
    fillFaint(r, x, oy, w, kOpen);
  } else {
    r.fillRectDither(x, oy, w, kOpen, Color::LightGray);
  }
  if (!e.isCancelled) {
    r.fillRectDither(x, oy, 1, kOpen, Color::DarkGray);
    r.fillRectDither(x + w - 1, oy, 1, kOpen, Color::DarkGray);
  }

  const int lh = r.getLineHeight(SMALL_FONT_ID);
  const int pillH = lh + 6;
  if (h < 2 * lh + pillH) return;
  std::string text = "bis ";
  if (e.lastDate() != dayIso) {
    text += shortDate(e.lastDate());
    if (!e.isAllDay && e.end.size() >= 16) text += " " + e.end.substr(11, 5);
  } else {
    text += hhmm(e.endMinutes() % (24 * 60));
  }
  constexpr int kArrow = 8;
  const int maxText = w - 12 - kArrow - 18;
  if (maxText < 30) return;
  const std::string t = r.truncatedText(SMALL_FONT_ID, text.c_str(), maxText, EpdFontFamily::BOLD);
  const int pillW = r.getTextWidth(SMALL_FONT_ID, t.c_str(), EpdFontFamily::BOLD) + kArrow + 18;
  const int px = x + 6;
  const int py = y + h - pillH - 6;
  r.fillRoundedRect(px - 2, py - 2, pillW + 4, pillH + 4, pillH / 2 + 2, Color::White);  // keeps it off notes
  r.fillRoundedRect(px, py, pillW, pillH, pillH / 2, Color::Black);
  // White down chevron, then the end in white.
  const int ax = px + 8;
  const int ay = py + (pillH - kArrow / 2) / 2;
  for (int i = 0; i <= kArrow / 2; ++i) r.drawLine(ax + i, ay + i, ax + kArrow - i, ay + i, false);
  r.drawText(SMALL_FONT_ID, ax + kArrow + 5, py + 3, t.c_str(), false, EpdFontFamily::BOLD);
}

// An event that starts while a longer one runs lies on top of it, indented,
// so the long one keeps its width (see layoutCascade).
int cascadeIndent(const int areaW, const int level) { return std::min(level, 3) * areaW / 6; }

void drawTimed(const GfxRenderer& r, const DaySplit& d, const Axis& a, int areaX, int areaW,
               std::vector<HitBox>* hits) {
  std::vector<LayoutInput> inputs;
  inputs.reserve(d.timed.size());
  for (const CalEvent* e : d.timed) inputs.push_back({e->startMinutesOn(d.iso), e->endMinutesOn(d.iso)});
  const size_t firstHit = hits ? hits->size() : 0;
  for (const CascadeBox& c : layoutCascade(inputs)) {
    const LayoutBox& b = c.box;
    const int indent = cascadeIndent(areaW, c.level);
    const int w = areaW - indent;
    const int colW = (w - kColGap * (b.groupColumns - 1)) / b.groupColumns;
    const int bx = areaX + indent + b.column * (colW + kColGap);
    const int bw = colW * b.colSpan + kColGap * (b.colSpan - 1);
    const int by = a.yOf(std::max(b.startMin, a.firstHour * 60)) + kRowGap;
    const int bh = std::max(kMinBoxH, a.yOf(std::min(b.endMin, a.lastHour * 60)) - by - kRowGap);
    const int boxH = std::min(bh, a.bottom - by);
    // Rounded white ring cut into whatever lies below: a box stretched to the
    // minimum height, or the long event this one lies on.
    const int ring = c.level > 0 ? 5 : 3;
    r.fillRoundedRect(bx - ring, by - ring, bw + 2 * ring, boxH + 2 * ring, 4 + ring, Color::White);
    drawEventBox(r, *d.timed[b.eventIndex], d.iso, bx, by, bw, boxH);
    if (b.endMin > a.lastHour * 60) drawContinues(r, *d.timed[b.eventIndex], d.iso, bx, by, bw, boxH);
    if (hits) hits->push_back({bx, by, bw, boxH, d.timed[b.eventIndex]});
  }
  // Taps look for the first hit: the top box must come first.
  if (hits) std::reverse(hits->begin() + firstHit, hits->end());
}

constexpr int kPeekW = 90;  // the next day's column, to see how full it is more than to read it

// The next day on the same hour axis: blocks with a short title, so gaps
// and busy stretches show at a glance. Bars (all-day events) are left out.
void drawPeek(const GfxRenderer& r, const std::vector<CalEvent>& events, const Date next, const Axis& a,
              const int labelY, const int x, const int w) {
  char label[16];
  std::snprintf(label, sizeof(label), "%s %d.", weekdayShortDe(weekdayMon0(next)), next.day);
  const int tw = r.getTextWidth(SMALL_FONT_ID, label, EpdFontFamily::BOLD);
  r.drawText(SMALL_FONT_ID, x + (w - tw) / 2, labelY, label, true, EpdFontFamily::BOLD);
  for (int y = a.top; y < a.bottom; y += 3) r.drawPixel(x - 3, y);  // dotted divider

  const DaySplit nd = splitDay(events, next);
  const int lh = r.getLineHeight(SMALL_FONT_ID);
  std::vector<LayoutInput> inputs;
  inputs.reserve(nd.timed.size());
  for (const CalEvent* e : nd.timed) inputs.push_back({e->startMinutesOn(nd.iso), e->endMinutesOn(nd.iso)});
  for (const CascadeBox& c : layoutCascade(inputs)) {
    const LayoutBox& b = c.box;
    if (b.endMin <= a.firstHour * 60 || b.startMin >= a.lastHour * 60) continue;
    const int indent = std::min(c.level, 3) * w / 6;
    const int colW = (w - indent - 4 * (b.groupColumns - 1)) / b.groupColumns;
    const int bx = x + indent + b.column * (colW + 4);
    const int bw = colW * b.colSpan + 4 * (b.colSpan - 1);
    const int by = a.yOf(std::max(b.startMin, a.firstHour * 60)) + 2;
    const int bh = std::max(6, a.yOf(std::min(b.endMin, a.lastHour * 60)) - by - 2);
    const CalEvent& e = *nd.timed[b.eventIndex];
    if (c.level > 0) r.fillRoundedRect(bx - 3, by - 3, bw + 6, bh + 6, 6, Color::White);
    if (e.isCancelled) {
      r.drawRoundedRect(bx, by, bw, bh, 1, 3, true);
    } else {
      fillEventBox(r, bx, by, bw, bh, 3, e.calendar == kFamilyCalendar);
    }
    // As much of the title as fits, then the start time when the block is tall enough.
    if (bh >= lh + 2 && bw >= 24) {
      const std::string title = r.truncatedText(SMALL_FONT_ID, e.subject.c_str(), bw - 6);
      r.drawText(SMALL_FONT_ID, bx + 3, by + 1, title.c_str(), true);
      if (bh >= 2 * lh + 2 && e.startDate() == nd.iso) {
        r.drawText(SMALL_FONT_ID, bx + 3, by + 1 + lh, hhmm(e.startMinutes()).c_str(), true);
      }
    }
  }
}

void drawNowLine(const GfxRenderer& r, const Axis& a, int x0, int x1) {
  const time_t now = time(nullptr);
  struct tm lt {};
  localtime_r(&now, &lt);
  const int m = lt.tm_hour * 60 + lt.tm_min;
  if (m < a.firstHour * 60 || m > a.lastHour * 60) return;
  const int ny = a.yOf(m);
  r.fillRect(x0, ny - 1, x1 - x0, 3, true);
  r.fillRoundedRect(x0 - 4, ny - 5, 10, 10, 5, Color::Black);
}

}  // namespace

bool isWeekend(const Date d) { return weekdayMon0(d) >= 5; }

Date peekDay(const Date day) { return addDays(day, 1); }

// The free area of a day without timed events: today's photo when
// feed::artShown allows it, else the built-in motif. The caption (nullptr:
// none) sits above the photo or below the motif. Too short an area stays empty.
void drawFreeDay(const GfxRenderer& r, const char* caption, const bool includesToday, const Date today,
                 const bool hasBars, const int top, const int bottom) {
  const int captionH = caption ? r.getLineHeight(UI_12_FONT_ID) + 10 : 0;
  if (bottom - top - captionH < 3 * r.getLineHeight(UI_12_FONT_ID)) {
    if (caption) r.drawCenteredText(UI_12_FONT_ID, top + 6, caption, true, EpdFontFamily::BOLD);
    return;
  }
  if (includesToday) {
    const int photoTop = top + 6 + captionH;
    std::string credit;
    const feed::ArtCrop c =
        dayphoto::drawForToday(r, isoString(today), hasBars, 0, photoTop, r.getScreenWidth(), bottom - photoTop, credit);
    if (c.h > 0) {
      if (caption) r.drawCenteredText(UI_12_FONT_ID, top + 6, caption, true, EpdFontFamily::BOLD);
      // The credit in a white box in the photo's bottom right corner.
      const int th = r.getLineHeight(SMALL_FONT_ID);
      if (c.h >= th + 4) {
        const int x1 = (r.getScreenWidth() + c.w) / 2;
        const int y1 = photoTop + c.h;
        const std::string text = r.truncatedText(SMALL_FONT_ID, credit.c_str(), c.w - 12);
        const int tw = r.getTextWidth(SMALL_FONT_ID, text.c_str());
        r.fillRect(x1 - tw - 8, y1 - th - 4, tw + 8, th + 4, false);
        r.drawText(SMALL_FONT_ID, x1 - tw - 4, y1 - th - 2, text.c_str(), true);
      }
      return;
    }
  }
  const int artH = art::drawFreeDay(r, 0, top + 4, r.getScreenWidth(), bottom - top - 4 - captionH);
  if (!caption) return;
  const int textY = artH > 0 ? top + 4 + artH + 6 : (top + bottom) / 2 - captionH / 2;
  r.drawCenteredText(UI_12_FONT_ID, textY, caption, true, EpdFontFamily::BOLD);
}

void drawDay(const GfxRenderer& r, const std::vector<CalEvent>& events, const Date day, const Date today,
             const Status& status, const int top, const int bottom, std::vector<HitBox>* hits) {
  if (hits) hits->clear();
  if (isWeekend(day)) return drawWeekend(r, events, day, today, status, top, bottom, hits);
  const int w = r.getScreenWidth();
  const DaySplit d = splitDay(events, day);
  const Date next = peekDay(day);
  const DaySplit nd = splitDay(events, next);
  const bool peek = status.peekNextDay && (!d.timed.empty() || !nd.timed.empty());
  // The day's column ends before the next day's; its all-day boxes stay over it.
  const int right = w - kMargin - (peek ? kPeekW + 8 : 0);
  int y = drawBars(r, d, kMargin, right - kMargin, top + 6, bottom, hits);
  // The next day's column: its weekday on top, then its all-day boxes beside today's.
  const int px = w - kMargin - kPeekW;
  const int peekLabelY = top + 6;
  const int lh = r.getLineHeight(SMALL_FONT_ID);
  if (peek) y = std::max(y, drawBars(r, nd, px, kPeekW, peekLabelY + lh + 4, bottom, nullptr));

  if (d.timed.empty() && !peek) {
    // All-day boxes only (holiday, leave) or nothing: the free area gets a picture.
    const char* caption = d.bars.empty() ? (sameDate(day, today) ? "Heute bin ich frei!" : "Frei!") : nullptr;
    drawFreeDay(r, caption, sameDate(day, today), today, !d.bars.empty(), y, bottom);
    return;
  }

  Axis a{y + 8, bottom - 6, 7, 17};
  widenHours(d, a.firstHour, a.lastHour);
  if (peek) widenHours(nd, a.firstHour, a.lastHour);
  drawAxis(r, a, kMargin + kAxisW - 6, w - kMargin);
  drawTimed(r, d, a, kMargin + kAxisW, right - (kMargin + kAxisW), hits);
  if (peek) {
    drawPeek(r, events, next, a, peekLabelY, px, kPeekW);
    if (hits) hits->push_back({px - 4, top, kPeekW + 4 + kMargin, a.bottom - top, nullptr});
  }
  if (status.showNowLine && sameDate(day, today)) drawNowLine(r, a, kMargin + kAxisW - 10, right);
}

void drawWeekend(const GfxRenderer& r, const std::vector<CalEvent>& events, const Date anyWeekendDay,
                 const Date today, const Status& status, const int top, const int bottom, std::vector<HitBox>* hits) {
  if (hits) hits->clear();
  const int w = r.getScreenWidth();
  const Date sat = addDays(anyWeekendDay, 5 - weekdayMon0(anyWeekendDay));
  const Date days[2] = {sat, addDays(sat, 1)};
  const DaySplit split[2] = {splitDay(events, days[0]), splitDay(events, days[1])};

  // Without timed events there is no time axis, so the columns take its room too.
  const bool anyTimed = !split[0].timed.empty() || !split[1].timed.empty();
  constexpr int kGap = 8;
  const int areaX = anyTimed ? kMargin + kAxisW : kMargin;
  const int colW = (w - kMargin - areaX - kGap) / 2;
  const int colX[2] = {areaX, areaX + colW + kGap};

  // Column heads: weekday and date; today inverted.
  const int headH = r.getLineHeight(UI_10_FONT_ID) + 8;
  for (int i = 0; i < 2; ++i) {
    const bool isToday = sameDate(days[i], today);
    if (isToday) r.fillRoundedRect(colX[i], top + 4, colW, headH, 4, Color::Black);
    char label[24];
    std::snprintf(label, sizeof(label), "%s %d.%d.", weekdayShortDe(5 + i), days[i].day, days[i].month);
    const int tw = r.getTextWidth(UI_10_FONT_ID, label, EpdFontFamily::BOLD);
    r.drawText(UI_10_FONT_ID, colX[i] + (colW - tw) / 2, top + 8, label, !isToday, EpdFontFamily::BOLD);
  }

  // Bars per column; the shared axis starts below the taller stack.
  const int barsTop = top + 4 + headH + 6;
  int axisTop = barsTop;
  for (int i = 0; i < 2; ++i) {
    axisTop = std::max(axisTop, drawBars(r, split[i], colX[i], colW, barsTop, bottom, hits));
  }

  if (!anyTimed) {
    const bool noBars = split[0].bars.empty() && split[1].bars.empty();
    const bool includesToday = sameDate(days[0], today) || sameDate(days[1], today);
    drawFreeDay(r, noBars ? "Freies Wochenende!" : nullptr, includesToday, today, !noBars, axisTop, bottom);
    return;
  }

  Axis a{axisTop + 8, bottom - 6, 7, 17};
  for (const auto& d : split) widenHours(d, a.firstHour, a.lastHour);
  drawAxis(r, a, areaX - 6, w - kMargin);
  for (int i = 0; i < 2; ++i) {
    if (split[i].timed.empty() && split[i].bars.empty()) {
      const char* msg = "frei";
      const int tw = r.getTextWidth(UI_12_FONT_ID, msg, EpdFontFamily::BOLD);
      r.drawText(UI_12_FONT_ID, colX[i] + (colW - tw) / 2, (axisTop + bottom) / 2, msg, true, EpdFontFamily::BOLD);
      continue;
    }
    drawTimed(r, split[i], a, colX[i], colW, hits);
    if (status.showNowLine && sameDate(days[i], today)) drawNowLine(r, a, colX[i], colX[i] + colW);
  }
}

namespace {

// What kind of event it is, as icon + short word: the call service or the
// place, series, attachment, Obsidian note, cancelled.
struct Chip {
  const unsigned char* icon;  // 20x20, or nullptr for text only
  std::string label;
};

// In the order the event box shows its icons, left to right: attachment,
// series, where it happens. So nothing jumps between box, card and page.
std::vector<Chip> chipsFor(const CalEvent& e) {
  std::vector<Chip> chips;
  if (e.hasAttachments) chips.push_back({icons::kAttachment, "Anhang"});
  if (e.isRecurring) chips.push_back({e.isMoved ? icons::kSeriesMoved : icons::kSeries, e.isMoved ? "verschoben" : "Serie"});
  if (const unsigned char* place = placeIcon(e)) {
    const char* label = platformLabel(e.platform());
    chips.push_back({place, label ? label : "Vor Ort"});
  }
  if (e.hasObsidianNote || e.location.find("obsidian://") != std::string::npos) chips.push_back({nullptr, "Notiz"});
  if (e.isImportant()) chips.push_back({nullptr, "wichtig"});
  if (e.isCancelled) chips.push_back({nullptr, "abgesagt"});
  return chips;
}

// One row of chips, wrapping; returns the y below. draw=false only measures.
int drawChips(const GfxRenderer& r, const std::vector<Chip>& chips, const int x, int y, const int w, const bool draw,
              const bool black = true) {
  if (chips.empty()) return y;
  const int lh = std::max(icons::kSize, r.getLineHeight(UI_10_FONT_ID));
  int cx = x;
  for (const Chip& c : chips) {
    const int textW = r.getTextWidth(UI_10_FONT_ID, c.label.c_str());
    const int chipW = (c.icon ? icons::kSize + 5 : 0) + textW;
    if (cx > x && cx + chipW > x + w) {
      cx = x;
      y += lh + 4;
    }
    if (draw) {
      if (c.icon) drawIcon(r, c.icon, icons::kSize, icons::kSize, cx, y + (lh - icons::kSize) / 2, 1, black);
      r.drawText(UI_10_FONT_ID, cx + (c.icon ? icons::kSize + 5 : 0), y + (lh - r.getLineHeight(UI_10_FONT_ID)) / 2,
                 c.label.c_str(), black);
    }
    cx += chipW + 16;
  }
  return y + lh;
}

std::string shortDate(const std::string& iso) {
  Date d{};
  if (!parseIsoDate(iso, d)) return iso;
  char buf[24];
  std::snprintf(buf, sizeof(buf), "%s %d.%d.", weekdayShortDe(weekdayMon0(d)), d.day, d.month);
  return buf;
}

// "Fr 6.11. · 11:30–12:10 · 40 min", "Fr 6.11. · ganztägig", "Di 10.11. 09:00 – Mi 11.11. 17:00",
// "Fr 6.11. – So 8.11.".
std::string whenLine(const CalEvent& e) {
  std::string out = shortDate(e.startDate());
  if (e.lastDate() != e.startDate()) {
    // Both ends with their date and no "  ·  ", so the detail header keeps the whole line.
    if (!e.isAllDay && e.end.size() >= 16) {
      return out + " " + hhmm(e.startMinutes()) + " – " + shortDate(e.lastDate()) + " " + e.end.substr(11, 5);
    }
    return out + " – " + shortDate(e.lastDate());
  }
  if (e.isAllDay) return out + "  ·  ganztägig";
  const int minutes = e.endMinutes() - e.startMinutes();
  out += "  ·  " + hhmm(e.startMinutes()) + "–" + hhmm(e.endMinutes() % (24 * 60));
  if (minutes > 0) {
    char dur[24];
    if (minutes % 60 == 0) {
      std::snprintf(dur, sizeof(dur), "%d h", minutes / 60);
    } else if (minutes > 60) {
      std::snprintf(dur, sizeof(dur), "%d h %d min", minutes / 60, minutes % 60);
    } else {
      std::snprintf(dur, sizeof(dur), "%d min", minutes);
    }
    out += "  ·  " + std::string(dur);
  }
  return out;
}

std::string whoLine(const CalEvent& e) {
  std::string who = e.organizerName();
  const int n = e.attendees.empty() ? e.numAttendees : static_cast<int>(e.attendees.size());
  if (n > 0) who += (who.empty() ? "" : "  ·  ") + ("+" + std::to_string(n));
  const std::string firms = companiesLine(e.attendees);
  if (!firms.empty()) who += "  ·  " + firms;
  return who;
}

// A labelled field; empty values are skipped. Returns the y below.
int drawField(const GfxRenderer& r, const char* label, const std::string& value, const int x, int y, const int w,
              const int bottom, const bool draw) {
  if (value.empty()) return y;
  y += 6;
  if (draw) r.drawText(SMALL_FONT_ID, x, y, label, true, EpdFontFamily::BOLD);
  y += r.getLineHeight(SMALL_FONT_ID);
  if (!draw) {
    const int lines = static_cast<int>(r.wrappedText(UI_10_FONT_ID, value.c_str(), w, 3).size());
    return y + std::max(1, lines) * r.getLineHeight(UI_10_FONT_ID);
  }
  return drawLines(r, UI_10_FONT_ID, x, y, w, value, 3, bottom, true);
}

// A small circled "e": this person has a guest account at the customer. Drawn
// pixel by pixel so the letter keeps clear of the 1 px ring; a hint, not a highlight.
int drawGuestMark(const GfxRenderer& r, const int x, const int y, const int lineH) {
  // 11 px: the e centred, 2 px to the ring on every side.
  static constexpr const char* kMark[] = {
      "...#####...", ".##.....##.", ".#.......#.", "#...###...#", "#..#...#..#", "#..#####..#",
      "#..#......#", "#...####..#", ".#.......#.", ".##.....##.", "...#####...",
  };
  constexpr int kSize = 11;
  const int top = y + (lineH - kSize) / 2 + 1;
  for (int row = 0; row < kSize; ++row) {
    for (int col = 0; col < kSize; ++col) {
      if (kMark[row][col] == '#') r.drawPixel(x + col, top + row);
    }
  }
  return kSize;
}

// Many attendees: per company a heading in the bold UI font with the head count
// (the small font has no bold cut), the names below in two columns read downwards; a
// circled e marks guests, "×2" people invited with two addresses. What does
// not fit before `bottom` ends in "+N weitere".
int drawAttendeeColumns(const GfxRenderer& r, const std::vector<std::string>& attendees, const int invited,
                        const int x, int y, const int w, const int bottom) {
  const int smallH = r.getLineHeight(SMALL_FONT_ID);
  const int rowH = smallH + 2;  // small: a big meeting should not push the notes away
  constexpr int kIndent = 0;
  const int headH = r.getLineHeight(UI_10_FONT_ID);
  constexpr int kGap = 14;
  const int colW = (w - kIndent - kGap) / 2;
  y += 6;
  const std::string label = "Teilnehmer \xC2\xB7 " + std::to_string(attendees.size());
  r.drawText(SMALL_FONT_ID, x, y, label.c_str(), true, EpdFontFamily::BOLD);
  if (invited > static_cast<int>(attendees.size())) {
    // Some were invited twice (guest accounts, second addresses): 13 people, 18 invitations.
    const std::string more = "(" + std::to_string(invited) + " Einladungen)";
    r.drawText(SMALL_FONT_ID, x + r.getTextWidth(SMALL_FONT_ID, label.c_str(), EpdFontFamily::BOLD) + 6, y,
               more.c_str(), true);
  }
  y += smallH + 2;
  int shown = 0;
  const auto groups = foldSingleCompanies(groupAttendees(attendees));
  for (size_t gi = 0; gi < groups.size(); ++gi) {
    const AttendeeGroup& g = groups[gi];
    y += gi ? 10 : 4;  // the gap separates the groups
    if (y + headH + rowH > bottom) break;
    // Heading: "Signal-Iduna · 9".
    const std::string head =
        (g.company.empty() ? std::string("Weitere") : g.company) + " \xC2\xB7 " + std::to_string(g.people.size());
    r.drawText(UI_10_FONT_ID, x, y, head.c_str(), true, EpdFontFamily::BOLD);
    y += headH;

    const int n = static_cast<int>(g.people.size());
    int rows = (n + 1) / 2;
    const int fit = std::max(0, (bottom - y) / rowH);
    // Too long for the page: fill what fits, the last cell says how many are missing.
    const bool cut = rows > fit;
    if (cut) rows = fit;
    const int cells = cut ? 2 * rows - 1 : n;
    for (int i = 0; i < cells; ++i) {
      const Attendee& p = g.people[i];
      const int col = cut ? i / rows : (i < rows ? 0 : 1);
      const int row = cut ? i % rows : (i < rows ? i : i - rows);
      const int cx = x + kIndent + col * (colW + kGap);
      const int cy = y + row * rowH;
      const std::string times = p.addresses > 1 ? "\xC3\x97" + std::to_string(p.addresses) : std::string();
      const int markW = (p.guest ? 15 + 4 : 0) + (times.empty() ? 0 : r.getTextWidth(SMALL_FONT_ID, times.c_str()) + 4);
      const std::string name = r.truncatedText(SMALL_FONT_ID, p.name.c_str(), colW - markW);
      r.drawText(SMALL_FONT_ID, cx, cy, name.c_str(), true);
      int mx = cx + r.getTextWidth(SMALL_FONT_ID, name.c_str()) + 4;
      if (p.guest) mx += drawGuestMark(r, mx, cy, smallH) + 4;
      if (!times.empty()) r.drawText(SMALL_FONT_ID, mx, cy, times.c_str(), true);
    }
    shown += cells;
    y += rows * rowH;
    if (cut) {
      const std::string rest = "+" + std::to_string(static_cast<int>(attendees.size()) - shown) + " weitere";
      r.drawText(SMALL_FONT_ID, x + kIndent + colW + kGap, y - rowH, rest.c_str(), true, EpdFontFamily::BOLD);
      break;
    }
  }
  return y;
}

// Popup card body; draw=false measures. Returns the y below the content.
struct TextBox {
  int x, y, w, h;
};

// The duration: "2 h", "1 h 30 min", "40 min"; empty when unknown.
std::string durationText(const int minutes) {
  if (minutes <= 0) return std::string();
  char dur[24];
  if (minutes % 60 == 0) {
    std::snprintf(dur, sizeof(dur), "%d h", minutes / 60);
  } else if (minutes > 60) {
    std::snprintf(dur, sizeof(dur), "%d h %d min", minutes / 60, minutes % 60);
  } else {
    std::snprintf(dur, sizeof(dur), "%d min", minutes);
  }
  return dur;
}

// The card: the event box, large. Title, then the time in bold with duration
// and date, who and where, a preview of the notes; below a rule the icons with
// their labels, the calendar and "Details".
int popupBody(const GfxRenderer& r, const CalEvent& e, const int x, int y, const int w, const int bottom,
              const bool draw, std::vector<TextBox>* boxes = nullptr) {
  constexpr bool ink = true;
  const auto mark = [&](int bx, int by, int bw, int bh) {
    if (boxes && bw > 0) boxes->push_back({bx, by, bw, bh});
  };
  // One box per wrapped line, as wide as its text: the light hugs the words.
  const auto markLines = [&](int font, const std::string& text, int maxLines, int top, EpdFontFamily::Style style) {
    if (!boxes) return;
    const int h = r.getLineHeight(font);
    int ly = top;
    for (const std::string& line : r.wrappedText(font, text.c_str(), w, maxLines, style)) {
      mark(x, ly, std::min(w, r.getTextWidth(font, line.c_str(), style)), h);
      ly += h;
    }
  };
  const int titleH = r.getLineHeight(UI_12_FONT_ID);
  const int lh = r.getLineHeight(UI_10_FONT_ID);
  const int smallH = r.getLineHeight(SMALL_FONT_ID);
  const int titleLines =
      std::max(1, static_cast<int>(r.wrappedText(UI_12_FONT_ID, e.subject.c_str(), w, 3, EpdFontFamily::BOLD).size()));
  if (draw) drawLines(r, UI_12_FONT_ID, x, y, w, e.subject, 3, bottom, ink, EpdFontFamily::BOLD);
  markLines(UI_12_FONT_ID, e.subject, 3, y, EpdFontFamily::BOLD);
  y += titleLines * titleH + 4;

  // When: the time bold, then duration and date.
  std::string bold;
  std::string rest;
  if (e.lastDate() != e.startDate()) {
    rest = whenLine(e);
  } else if (e.isAllDay) {
    bold = "ganztägig";
    rest = "  ·  " + shortDate(e.startDate());
  } else {
    bold = hhmm(e.startMinutes()) + "–" + hhmm(e.endMinutes() % (24 * 60));
    const std::string dur = durationText(e.endMinutes() - e.startMinutes());
    rest = (dur.empty() ? "" : "  ·  " + dur) + "  ·  " + shortDate(e.startDate());
  }
  if (draw) {
    int cx = x;
    if (!bold.empty()) {
      r.drawText(UI_10_FONT_ID, cx, y, bold.c_str(), ink, EpdFontFamily::BOLD);
      cx += r.getTextWidth(UI_10_FONT_ID, bold.c_str(), EpdFontFamily::BOLD);
    }
    const std::string tail = r.truncatedText(UI_10_FONT_ID, rest.c_str(), std::max(0, x + w - cx));
    r.drawText(UI_10_FONT_ID, cx, y, tail.c_str(), ink);
  }
  mark(x, y, std::min(w, r.getTextWidth(UI_10_FONT_ID, bold.c_str(), EpdFontFamily::BOLD) + r.getTextWidth(UI_10_FONT_ID, rest.c_str())), lh);
  y += lh + 2;

  // Where when it happens on site, then who.
  const std::string place = e.place();
  if (!place.empty()) {
    if (draw) drawLines(r, UI_10_FONT_ID, x, y, w, place, 2, bottom, ink);
    const int n = static_cast<int>(std::max<size_t>(1, r.wrappedText(UI_10_FONT_ID, place.c_str(), w, 2).size()));
    markLines(UI_10_FONT_ID, place, 2, y, EpdFontFamily::REGULAR);
    y += n * lh;
  }
  const std::string who = whoLine(e);
  if (!who.empty()) {
    if (draw) drawLines(r, UI_10_FONT_ID, x, y, w, who, 2, bottom, ink);
    const int n = static_cast<int>(std::max<size_t>(1, r.wrappedText(UI_10_FONT_ID, who.c_str(), w, 2).size()));
    markLines(UI_10_FONT_ID, who, 2, y, EpdFontFamily::REGULAR);
    y += n * lh;
  }
  const std::string notes = plainNotes(e.notes);
  if (!notes.empty()) {
    // A preview; the full notes are on the detail page.
    constexpr int kPreviewLines = 4;
    const auto lines = r.wrappedText(SMALL_FONT_ID, notes.c_str(), w, kPreviewLines + 1);
    const int shown = std::min(kPreviewLines, static_cast<int>(lines.size()));
    y += 6;
    if (draw) drawLines(r, SMALL_FONT_ID, x, y, w, notes, kPreviewLines, bottom, ink);
    markLines(SMALL_FONT_ID, notes, kPreviewLines, y, EpdFontFamily::REGULAR);
    y += shown * smallH;
  }

  // Footer: the icons with their labels left, the calendar right; tapping
  // the card opens the details. Labels, no light behind them.
  y += 10;
  if (draw) r.drawLine(x, y, x + w, y, ink);
  y += 8;
  const int tagW = e.calendar.empty() ? 0 : r.getTextWidth(SMALL_FONT_ID, e.calendar.c_str(), EpdFontFamily::BOLD) + 14;
  const int rightW = tagW;
  const int rowH = std::max(icons::kSize, lh);
  if (draw && tagW) {
    const int tx = x + w - tagW;
    const int ty = y + (rowH - smallH - 4) / 2;
    r.drawRoundedRect(tx, ty, tagW, smallH + 4, 1, 8, ink);
    r.drawText(SMALL_FONT_ID, tx + 7, ty + 2, e.calendar.c_str(), ink, EpdFontFamily::BOLD);
  }
  const int chipsEnd = drawChips(r, chipsFor(e), x, y, w - rightW - 12, draw, ink);
  return std::max(chipsEnd, y + rowH);
}

}  // namespace

void fadeScreen(const GfxRenderer& r) {
  // Every other dot white: black becomes mid gray, gray becomes lighter.
  const int w = r.getScreenWidth();
  const int h = r.getScreenHeight();
  for (int y = 0; y < h; ++y) {
    for (int x = y & 1; x < w; x += 2) r.drawPixel(x, y, false);
  }
}

namespace {

// Ordered 4x4 dither: a pixel is black when its threshold is below the level (0..16).
constexpr uint8_t kBayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// A rounded area whose dots run from `edge`/16 at the rim to `inner`/16 a
// fade's width inside, then stay at `inner`.
void fadeFill(const GfxRenderer& r, const int x, const int y, const int w, const int h, const int radius,
              const int edge, const int inner, const std::vector<TextBox>& clear) {
  constexpr int kFade = 20;   // from the rim inwards the dots thin out over this distance
  constexpr int kClear = 10;  // and around words and paragraphs over this one
  constexpr int kMax = 20;    // the distance table covers the corner radius and kClear + kRound
  // Integer distances, so no square root per pixel (the C3 has no FPU).
  static uint8_t dist[kMax][kMax];
  static bool ready = false;
  if (!ready) {
    for (int a = 0; a < kMax; ++a) {
      for (int b = 0; b < kMax; ++b) dist[a][b] = static_cast<uint8_t>(std::sqrt(static_cast<float>(a * a + b * b)));
    }
    ready = true;
  }
  const int rad = std::min(radius, kMax - 1);
  std::vector<const TextBox*> row;
  row.reserve(clear.size());
  for (int py = y; py < y + h; ++py) {
    const int dy = std::min(py - y, y + h - 1 - py);
    row.clear();
    for (const TextBox& b : clear) {
      if (py > b.y - kClear - 2 && py < b.y + b.h + kClear + 2) row.push_back(&b);
    }
    for (int px = x; px < x + w; ++px) {
      const int dx = std::min(px - x, x + w - 1 - px);
      int d = std::min(dx, dy);
      if (dx < rad && dy < rad) {
        const int out = dist[rad - dx][rad - dy];
        if (out > rad) continue;  // outside the round corner
        d = rad - out;
      }
      int level = d >= kFade ? inner : inner + (edge - inner) * (kFade - d) / kFade;
      if (level <= 0) continue;
      // The light is a rounded box 2 px around the text (corner radius
      // kRound): the distance to the box shrunk by kInset, less kRound.
      constexpr int kRound = 6;
      constexpr int kInset = kRound - 2;
      int near = kClear;
      for (const TextBox* b : row) {
        const int inX = std::min(kInset, b->w / 2);
        const int inY = std::min(kInset, b->h / 2);
        const int ox = std::max({b->x + inX - px, 0, px - (b->x + b->w - 1 - inX)});
        if (ox >= kClear + kRound) continue;
        const int oy = std::max({b->y + inY - py, 0, py - (b->y + b->h - 1 - inY)});
        if (oy >= kClear + kRound) continue;
        near = std::min(near, std::max(0, static_cast<int>(dist[ox][oy]) - kRound));
        if (near == 0) break;
      }
      // Never lighter than half the shade (12.5 % on own events).
      if (near < kClear) {
        const int floor = level / 2;
        level = floor + (level - floor) * near / kClear;
      }
      if (kBayer[py & 3][px & 3] < level) r.drawPixel(px, py);
    }
  }
}

}  // namespace

HitBox drawPopup(const GfxRenderer& r, const CalEvent& e, const int top, const int bottom) {
  fadeScreen(r);
  const int w = r.getScreenWidth();
  constexpr int kOuter = 20;
  constexpr int kPad = 16;
  constexpr int kRadius = 10;
  const int cardW = w - 2 * kOuter;
  const int innerW = cardW - 2 * kPad;
  const int maxH = bottom - top - 2 * kOuter;
  const int contentH = popupBody(r, e, 0, 0, innerW, maxH, false);
  const int cardH = std::min(maxH, contentH + 2 * kPad);
  const int cardX = kOuter;
  const int cardY = top + (bottom - top - cardH) / 2;
  // No frame: round corners lifted by a shadow. The edge carries the
  // calendar's shade and fades to a pale gray under the text.
  // The shadow is 50 % gray.
  r.fillRoundedRect(cardX + 4, cardY + 4, cardW, cardH, kRadius, Color::DarkGray);
  r.fillRoundedRect(cardX, cardY, cardW, cardH, kRadius, Color::White);
  if (!e.isCancelled) {
    const bool family = e.calendar == kFamilyCalendar;
    std::vector<TextBox> text;
    popupBody(r, e, cardX + kPad, cardY + kPad, innerW, cardY + cardH - kPad, false, &text);
    // The calendar's shade all over (own 25 %, Ohana 12.5 %, as in the
    // views), half of it behind the text, fading back over 10 px.
    const int shade = family ? 2 : 4;
    fadeFill(r, cardX, cardY, cardW, cardH, kRadius, shade, shade, text);
  }
  popupBody(r, e, cardX + kPad, cardY + kPad, innerW, cardY + cardH - kPad, true);
  return HitBox{cardX, cardY, cardW, cardH, &e};
}

// The calendar notes, then the Brain's termin note under its own heading.
std::vector<NoteBlock> detailBlocks(const CalEvent& e, const knowledge::Entry* hirn) {
  std::vector<NoteBlock> blocks = parseNotes(e.notes);
  if (!hirn || hirn->text.empty()) return blocks;
  if (!blocks.empty()) blocks.push_back({NoteBlock::Kind::Rule, "", 0});
  blocks.push_back({NoteBlock::Kind::Heading1, "Aus dem Hirn", 0});
  for (NoteBlock& b : parseNotes(hirn->text)) blocks.push_back(std::move(b));
  return blocks;
}

// The linked notes as outlined chips, wrapping; records each chip for taps.
int drawLinkChips(const GfxRenderer& r, const std::vector<std::string>& names, const int x, int y, const int w,
                  const int bottom, std::vector<LinkBox>* boxes) {
  const int lh = r.getLineHeight(UI_10_FONT_ID);
  const int chipH = lh + 10;
  if (names.empty() || y + 8 + r.getLineHeight(SMALL_FONT_ID) + chipH > bottom) return y;
  y += 6;
  r.drawText(SMALL_FONT_ID, x, y, "Im Hirn", true, EpdFontFamily::BOLD);
  y += r.getLineHeight(SMALL_FONT_ID) + 2;
  int cx = x;
  for (size_t i = 0; i < names.size(); ++i) {
    const std::string label = r.truncatedText(UI_10_FONT_ID, names[i].c_str(), w - 24);
    const int chipW = r.getTextWidth(UI_10_FONT_ID, label.c_str()) + 24;
    if (cx > x && cx + chipW > x + w) {
      cx = x;
      y += chipH + 6;
    }
    if (y + chipH > bottom) break;
    r.drawRoundedRect(cx, y, chipW, chipH, 2, chipH / 2, true);
    r.drawText(UI_10_FONT_ID, cx + 12, y + 5, label.c_str(), true);
    if (boxes) boxes->push_back({cx, y, chipW, chipH, static_cast<int>(i)});
    cx += chipW + 8;
  }
  return y + chipH;
}

int drawDetail(const GfxRenderer& r, const CalEvent& e, const int bottom, const int firstNoteBlock,
               const knowledge::Entry* hirn, std::vector<LinkBox>* links) {
  if (links) links->clear();
  const int w = r.getScreenWidth();
  const int x = kMargin + 8;
  const int tw = w - 2 * x;
  // Header: calendar and date small, the title, then the time.
  const int smallH = r.getLineHeight(SMALL_FONT_ID);
  const int titleH = r.getLineHeight(UI_12_FONT_ID);
  const int titleLines =
      std::max(1, static_cast<int>(r.wrappedText(UI_12_FONT_ID, e.subject.c_str(), tw, 3, EpdFontFamily::BOLD).size()));
  const int headerH = 10 + smallH + 4 + titleLines * titleH + 4 + r.getLineHeight(UI_10_FONT_ID) + 10;
  r.fillRect(0, 0, w, headerH, true);
  std::string top = e.calendar.empty() ? shortDate(e.startDate()) : e.calendar + "  ·  " + shortDate(e.startDate());
  if (firstNoteBlock >= 0) top += "  ·  Fortsetzung";
  r.drawText(SMALL_FONT_ID, x, 10, top.c_str(), false);
  int y = drawLines(r, UI_12_FONT_ID, x, 10 + smallH + 4, tw, e.subject, 3, headerH, false, EpdFontFamily::BOLD);
  const std::string when = whenLine(e);
  const size_t dot = when.find("  ·  ");
  // The date is already above; the line below the title is the time.
  r.drawText(UI_10_FONT_ID, x, y + 4, (dot == std::string::npos ? when : when.substr(dot + 5)).c_str(), false);
  y = headerH + 12;

  const std::vector<NoteBlock> blocks = detailBlocks(e, hirn);
  const int notesBottom = bottom - smallH - 4;
  const auto more = [&](int next) {
    if (next >= 0) {
      const char* label = "weiter »";
      r.drawText(SMALL_FONT_ID, w - x - r.getTextWidth(SMALL_FONT_ID, label), notesBottom + 2, label, true);
    }
    return next;
  };
  // Later pages carry only notes.
  if (firstNoteBlock >= 0) return more(drawNotes(r, blocks, firstNoteBlock, x, y, tw, notesBottom));

  y = drawChips(r, chipsFor(e), x, y, tw, true);
  y = drawField(r, "Ort", e.place(), x, y, tw, bottom, true);
  y = drawField(r, "Organisation", e.organizerName(), x, y, tw, bottom, true);
  if (e.attendees.size() > 3) {
    y = drawAttendeeColumns(r, e.attendees, e.numAttendees, x, y, tw, notesBottom);
  } else {
    std::string others = attendeesLine(e.attendees);
    if (others.empty() && e.numAttendees > 0) others = std::to_string(e.numAttendees) + " weitere";
    y = drawField(r, "Teilnehmer", others, x, y, tw, bottom, true);
  }
  if (hirn) y = drawLinkChips(r, hirn->links, x, y, tw, notesBottom, links);

  if (blocks.empty()) return -1;
  if (y + 2 * smallH >= notesBottom) return more(0);  // notes start on page 2
  y += 12;
  r.drawLine(x, y, w - x, y, true);
  y += 10;
  return more(drawNotes(r, blocks, 0, x, y, tw, notesBottom));
}

int drawNoteCard(const GfxRenderer& r, const knowledge::Entry& note, const int bottom, const int firstNoteBlock) {
  const int w = r.getScreenWidth();
  const int x = kMargin + 8;
  const int tw = w - 2 * x;
  const int smallH = r.getLineHeight(SMALL_FONT_ID);
  const int titleH = r.getLineHeight(UI_12_FONT_ID);
  const int titleLines =
      std::max(1, static_cast<int>(r.wrappedText(UI_12_FONT_ID, note.title.c_str(), tw, 2, EpdFontFamily::BOLD).size()));
  const int headerH = 10 + smallH + 4 + titleLines * titleH + 10;
  r.fillRect(0, 0, w, headerH, true);
  std::string top = knowledge::typeLabel(note.type);
  top = top.empty() ? std::string("Aus dem Hirn") : top + "  \xC2\xB7  aus dem Hirn";
  if (firstNoteBlock >= 0) top += "  \xC2\xB7  Fortsetzung";
  r.drawText(SMALL_FONT_ID, x, 10, top.c_str(), false);
  drawLines(r, UI_12_FONT_ID, x, 10 + smallH + 4, tw, note.title, 2, headerH, false, EpdFontFamily::BOLD);
  const int y = headerH + 12;
  const std::vector<NoteBlock> blocks = parseNotes(note.text);
  const int notesBottom = bottom - smallH - 4;
  if (blocks.empty()) {
    r.drawText(UI_10_FONT_ID, x, y, "Keine Notizen.", true);
    return -1;
  }
  const int next = drawNotes(r, blocks, std::max(0, firstNoteBlock), x, y, tw, notesBottom);
  if (next >= 0) {
    const char* label = "weiter \xC2\xBB";
    r.drawText(SMALL_FONT_ID, w - x - r.getTextWidth(SMALL_FONT_ID, label), notesBottom + 2, label, true);
  }
  return next;
}

void dayTitle(const Date day, char* title, size_t titleSize, char* subtitle, size_t subtitleSize, bool withYear) {
  if (isWeekend(day)) {
    const Date sat = addDays(day, 5 - weekdayMon0(day));
    const Date sun = addDays(sat, 1);
    std::snprintf(title, titleSize, "Wochenende");
    if (sat.month == sun.month) {
      std::snprintf(subtitle, subtitleSize, "%d.–%d. %s · KW %d", sat.day, sun.day, monthNameDe(sun.month), isoWeek(sat));
    } else {
      std::snprintf(subtitle, subtitleSize, "%d.%d. – %d.%d. · KW %d", sat.day, sat.month, sun.day, sun.month,
                    isoWeek(sat));
    }
    return;
  }
  std::snprintf(title, titleSize, "%s", weekdayNameDe(weekdayMon0(day)));
  if (withYear) {
    std::snprintf(subtitle, subtitleSize, "%d. %s %d · KW %d", day.day, monthNameDe(day.month), day.year, isoWeek(day));
  } else {
    std::snprintf(subtitle, subtitleSize, "%d. %s · KW %d", day.day, monthNameDe(day.month), isoWeek(day));
  }
}

void drawSleepScreen(const GfxRenderer& r, const std::vector<CalEvent>& events, const Date today,
                     const Status& status) {
  r.clearScreen();
  char title[32];
  char subtitle[48];
  dayTitle(today, title, sizeof(title), subtitle, sizeof(subtitle), false);
  const int top = drawHeader(r, title, subtitle, status);
  drawDay(r, events, today, today, status, top, r.getScreenHeight() - 4);
}

}  // namespace deskleaf::view

#endif  // DESKLEAF_CALENDAR
