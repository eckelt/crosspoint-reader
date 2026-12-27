#pragma once
// Deskleaf calendar model: the JSON payload the Deskleaf bridge (macOS) sends
// over BLE, the hashes that decide whether anything changed, the overlap
// layout of a day timeline and the wake schedule of the sleep-screen calendar.
//
// Plain C++ without Arduino types, so the logic runs in host tests
// (test/deskleaf_calendar). The payload contract is calendar.payload.v1 from
// the deskleaf-display repository; the semantic hash must stay bit-identical
// to einkalSemanticHash() in the Swift bridge.

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace deskleaf {

enum class MeetingPlatform : uint8_t { None, Teams, Meet, Ne, LinkedIn, Phone, Zoom, Webex };

struct CalEvent {
  // Raw payload fields (also the input of the semantic hash).
  std::string start;  // "YYYY-MM-DDTHH:MM:SS" local time
  std::string end;
  std::string subject;
  std::string location;
  std::string organizer;
  std::string notes;
  std::string importance;
  std::string meetingPlatformRaw;
  std::string calendar;
  bool hasAttachments = false;
  bool isRecurring = false;
  bool isMoved = false;
  bool isCancelled = false;
  bool isAllDay = false;
  bool hasObsidianNote = false;
  bool isFree = false;  // marked free (TRANSP:TRANSPARENT): does not block the time
  int numAttendees = 0;
  std::vector<std::string> attendees;  // names of the others, when the bridge sends them

  // Derived for display.
  // Call service from the bridge field, else recognised in location, notes and
  // title: links, "Microsoft Teams-Besprechung", phone numbers, "Telefon".
  MeetingPlatform platform() const;
  // A physical place: a location that is no link, call service or phone number.
  bool isOnSite() const;
  bool isImportant() const { return importance == "high"; }
  // Organizer for display: "Koschmieder, Thomas" -> "Thomas Koschmieder";
  // addresses and names without exactly one comma stay as they are.
  std::string organizerName() const;
  // Location without the bridge's room prefixes ("DE-", "; " ...).
  std::string displayLocation() const;
  // The physical place in the location, also next to a call service:
  // "https://…zoom.us/…; HAM - St. Pauli" -> "HAM - St. Pauli". Parts that are
  // links, call services or phone numbers drop out; empty when nothing is left.
  std::string place() const;
  int startMinutes() const;  // minutes after local midnight, -1 if unparsable
  int endMinutes() const;    // falls back to start + 60
  std::string startDate() const { return start.size() >= 10 ? start.substr(0, 10) : std::string(); }
  // Last day the event covers ("YYYY-MM-DD"): an end at 00:00 on a later day
  // (all-day DTEND, a timed event ending at midnight) does not reach that day.
  std::string lastDate() const;
  bool coversDate(const std::string& isoDate) const;
  // Shown as a day bar on that date: all-day, or a day a timed multi-day event
  // covers completely (neither its first nor its last day).
  bool barOn(const std::string& isoDate) const;
  // The event's minutes on that date: 0 on a later day, 24*60 before a later end.
  int startMinutesOn(const std::string& isoDate) const;
  int endMinutesOn(const std::string& isoDate) const;
};

// Parses the payload array. Unknown fields are ignored. Returns false on a JSON
// error; `out` is then left empty.
bool parsePayload(const char* json, size_t len, std::vector<CalEvent>& out);

// FNV-1a over the display-relevant fields, sorted, as the bridge computes it.
// Sent in REQ:<hash> so the bridge can answer SAME.
uint32_t semanticPayloadHash(const std::vector<CalEvent>& events);

// FNV-1a over the raw payload bytes (fallback when the payload does not parse).
uint32_t fnv1a(const uint8_t* data, size_t len, uint32_t seed = 2166136261u);

// Events covering `isoDate` ("YYYY-MM-DD"): day bars (all-day events and later
// days of multi-day events) first, then timed events by start.
std::vector<const CalEvent*> eventsOnDate(const std::vector<CalEvent>& events, const std::string& isoDate);

// Hash of what one day shows; a sleep-screen redraw is needed only when it changes.
uint32_t dayHash(const std::vector<const CalEvent*>& dayEvents, const std::string& isoDate);

// --- Day layout ----------------------------------------------------------

struct LayoutBox {
  size_t eventIndex;  // index into the input vector
  int column;         // leftmost column
  int groupColumns;   // columns of the overlap group
  int colSpan;        // >= 1
  int startMin;
  int endMin;
};

struct LayoutInput {
  int startMin;
  int endMin;
};

// Overlapping events share equal-width columns; an event widens to the right
// while the neighbouring column is free for its whole time span.
std::vector<LayoutBox> layoutDay(const std::vector<LayoutInput>& inputs);

// Like layoutDay, but only events that start within `headMinutes` of each
// other share columns. A later event lies on top of a longer one, indented by
// `level` steps, so the long event keeps its width. Draw in result order (lower
// levels first); the last box drawn is the top one.
struct CascadeBox {
  LayoutBox box;
  int level;  // indent steps; 0 = flush left
};
std::vector<CascadeBox> layoutCascade(const std::vector<LayoutInput>& inputs, int headMinutes = 30);

// Attendees as the bridge sends them, fields split by a unit separator (0x1F):
// "Name", "Name\x1fCompany" or "Name\x1fCompany\x1fmarks" where marks are
// "e" (has a guest account at the customer) and/or how many addresses were
// invited ("e2"). Grouped by company: named companies first in order of
// appearance, people without one last.
struct Attendee {
  std::string name;
  bool guest = false;
  int addresses = 1;
};
struct AttendeeGroup {
  std::string company;  // empty: no company known
  std::vector<Attendee> people;
};
std::vector<AttendeeGroup> groupAttendees(const std::vector<std::string>& attendees);
// Companies of one person each, when there are two or more, go into the
// group without a company as "Name (Firma)", ahead of the people there.
std::vector<AttendeeGroup> foldSingleCompanies(std::vector<AttendeeGroup> groups);
// The groups on one line: "Lotto24: Anna, Max (ext) · Paul".
std::string attendeesLine(const std::vector<std::string>& attendees);

// --- Dates ---------------------------------------------------------------

struct Date {
  int year;
  int month;  // 1..12
  int day;    // 1..31
};

Date dateFromTm(const struct tm& t);
Date addDays(Date d, int days);
int daysInMonth(int year, int month);
int weekdayMon0(Date d);  // 0 = Monday .. 6 = Sunday
int isoWeek(Date d);
std::string isoString(Date d);  // "YYYY-MM-DD"
bool sameDate(Date a, Date b);

// German labels for the UI.
const char* weekdayNameDe(int mon0);
const char* weekdayShortDe(int mon0);
const char* monthNameDe(int month);

// "YYYY-MM-DD" -> Date; false when the text is no date.
bool parseIsoDate(const std::string& iso, Date& out);

// --- Week sync (WREQ) ----------------------------------------------------
// The device keeps one file per week (Monday start) and asks the bridge with
//   WREQ:<set hash hex8>:<battery mV>:<first Monday YYYY-MM-DD>:<weeks>\n
// The bridge answers SAME, or a LEN body of frames
//   W:<Monday YYYY-MM-DD>:<n>\n<n bytes JSON array>\n
// one per changed week (n = 0: the week is empty now). An event is listed in
// every week it covers. A week's hash is FNV-1a over exactly those JSON bytes,
// so both sides agree by construction. Must match DeskleafCore/WeekSync.swift.
constexpr int kWeeksBack = 13;   // ~3 months back
constexpr int kWeeksAhead = 26;  // ~6 months ahead
constexpr int kWindowWeeks = kWeeksBack + 1 + kWeeksAhead;

Date mondayOf(Date d);
// FNV-1a over a week's frame bytes; 0 for an empty (or missing) week.
uint32_t weekHash(const char* json, size_t len);
// FNV-1a over "YYYY-MM-DD:HASH8\n" (upper-case hex) for each week, in order.
struct WeekEntry {
  std::string monday;
  uint32_t hash;
};
uint32_t weekSetHash(const std::vector<WeekEntry>& weeks);

struct WeekFrame {
  std::string monday;
  const char* json;  // points into the body; not NUL-terminated
  size_t len;
};
// After the weeks come "<tag>:<n>\n<n bytes>\n" frames, from the worker's
// /display/sync in its order T (today's to-do list), I (inbox listing), K (the
// Brain's notes, JSON of /display/knowledge), A (the day's picture info), F (a
// newer firmware, "<version>\t<url>"); the bridge adds K and T itself. Any
// other letter but W is kept too.
struct ExtraFrame {
  char tag;          // 'A'..'Z' except 'W'
  const char* data;  // points into the body; not NUL-terminated
  size_t len;
};
// Splits a WREQ answer body into frames. False on malformed framing; frames
// read before the error stay in `out`. Extra frames go to `extras`, or are
// skipped without it.
bool parseWeekFrames(const char* body, size_t len, std::vector<WeekFrame>& out,
                     std::vector<ExtraFrame>* extras = nullptr);

// Appends events of `more` that `into` does not hold yet. Weeks repeat the
// multi-day events they share, so merging loaded weeks needs this.
void appendUnique(std::vector<CalEvent>& into, std::vector<CalEvent>& more);

// --- Battery history (XHIS) ----------------------------------------------
// Readings taken while the bridge was out of reach, sent before the next
// WREQ as lines "XHIS:<epoch>:<mV>;<epoch>:<mV>...\n" of at most maxLen bytes,
// so each fits one BLE write. Parsed by DeskleafCore/BatteryHistory.swift.
struct BatteryReading {
  int64_t epoch;
  uint16_t millivolts;
};
std::vector<std::string> batteryHistoryLines(const std::vector<BatteryReading>& readings, size_t maxLen = 240);

// Events the X4 Pro saw itself (the bridge sees connections and calendar
// outcomes live): sent as "XACT:<epoch ms>:<type>;...\n" lines like XHIS.
// Types follow the Deskleaf's ACT protocol.
enum class ActivityType : uint8_t { DisplayRefreshed = 4, FirmwareInstalled = 5, BridgeUnavailable = 6 };
struct ActivityRecord {
  int64_t epochMs;
  ActivityType type;
};
std::vector<std::string> activityHistoryLines(const std::vector<ActivityRecord>& records, size_t maxLen = 240);

// Appends `line` (without newline) to a newline-separated log and keeps only
// the last maxLines lines, e.g. the Wi-Fi visits in wifi.hist.
std::string appendHistoryLine(const std::string& existing, const std::string& line, size_t maxLines);

// --- Notes (Markdown from the Obsidian vault) ----------------------------
// Line-based subset for the e-ink notes: headings, bullets, tasks and rules.
// HTML comments are dropped; **bold**, `code` and links lose their markup
// ([[note|alias]] -> alias, [text](url) -> text). Paragraph lines stay as they
// are; the view wraps them.
struct NoteBlock {
  enum class Kind : uint8_t { Paragraph, Heading1, Heading2, Bullet, Task, TaskDone, Rule, Blank };
  Kind kind;
  std::string text;
  int indent;  // list nesting level, 0 at the margin
};
std::vector<NoteBlock> parseNotes(const std::string& notes);
// The notes as plain lines for small boxes: markup removed, "- " bullets and
// "[ ]"/"[x]" tasks, no headings markers, rules and blank runs dropped.
std::string plainNotes(const std::string& notes);

// --- Sleep-screen wake schedule ------------------------------------------

// Minutes until the next background refresh, given local time `now`.
// Workdays 07:00-19:00 every `dayIntervalMin`; otherwise until 07:00 (or
// 00:05 for the date change); weekends once at noon and after midnight.
uint32_t nextWakeMinutes(const struct tm& now, uint32_t dayIntervalMin = 15);

}  // namespace deskleaf
