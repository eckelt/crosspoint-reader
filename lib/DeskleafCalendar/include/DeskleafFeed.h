#pragma once
// Pure parts of the display feed beyond the calendar: the worker's inbox and
// the daily to-do list and the free-day picture. No IO, host-tested in test/deskleaf_calendar.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace deskleaf::feed {

// --- Inbox (GET /display/inbox) -------------------------------------------------

struct InboxEntry {
  std::string id;    // base36 arrival time, "-", file name (may hold spaces and UTF-8)
  std::string kind;  // sleep | book | note | file
  size_t bytes = 0;
  std::string name;
};

// One entry per "<id>\t<kind>\t<bytes>\t<name>\n" line; malformed lines are skipped.
std::vector<InboxEntry> parseInboxListing(const std::string& text);

// A URL path segment: everything but A-Z a-z 0-9 - . _ ~ as %XX of its UTF-8 bytes.
std::string percentEncodeSegment(const std::string& segment);

// A name usable on the SD card: path separators and control characters replaced.
std::string sdSafeName(const std::string& name);

// Where a fetched file goes: a BMP becomes /sleep.bmp, notes /Spick/<id> (the id
// keeps the arrival order), books /Books/<name>, anything else /Inbox/<name>.
// Lists are staged and merged (checklistPath, mergeChecklist).
std::string inboxDestination(const InboxEntry& entry);

// The checklist a "list" entry belongs to: "Haus.list" -> /Checklisten/Haus.txt.
std::string checklistPath(const InboxEntry& entry);

// `incoming` items ("- [ ] x", "- x" or plain lines) appended to the checklist
// `existing` as open "- [ ] x" lines; items already on it (ticked or not, case
// ignored) are left alone, so ticks survive a resend.
std::string mergeChecklist(const std::string& existing, const std::string& incoming);

// --- Daily to-do list (GET /display/todos) --------------------------------------

enum class TodoBucket : uint8_t { Overdue, Today, ThisWeek };

struct TodoItem {
  std::string id;   // 6 characters [0-9a-z]
  bool done = false;
  std::string due;  // YYYY-MM-DD or ""
  TodoBucket bucket = TodoBucket::Today;
  std::string text;
};

struct TodoList {
  std::string date;  // the day the server built the list for, YYYY-MM-DD
  std::vector<TodoItem> items;
};

// "#<date>\t<count>" then one "<id>\t<open|done>\t<due>\t<bucket>\t<text>" per line.
// False when the header is missing or malformed; bad item lines are skipped.
bool parseTodos(const std::string& text, TodoList& out);

// A tap the server has not seen yet: the state the item should end in.
struct TodoChange {
  std::string id;
  bool done = false;
};

// Stored queue: one "<id>\t<done|open>" per line, oldest first.
std::vector<TodoChange> parseQueue(const std::string& text);
std::string serializeQueue(const std::vector<TodoChange>& queue);

// A tap on `id`: flips it in `list` and records the new state. Tapping again
// before the first change went out cancels it instead of queueing a second one.
// False when the id is not on the list.
bool toggleTodo(TodoList& list, std::vector<TodoChange>& queue, const std::string& id);

// Shows unsent changes over a freshly fetched list; changes for ids no longer on
// it are dropped from the queue (the server would refuse them anyway).
void applyQueue(TodoList& list, std::vector<TodoChange>& queue);

// After `change` went out (sent) or was refused as stale, against the queue as
// it is now: taps made during the send may have changed it. A matching entry
// is dropped. A missing one means the item was tapped back meanwhile, so a sent
// change needs its reverse queued.
void settleChange(std::vector<TodoChange>& queue, const TodoChange& change, bool sent);

// A Wi-Fi visit for the to-dos is due: taps wait (retry after 15 min) or the
// stored list is not today's (retry after 3 h). Times in epoch seconds.
bool todoVisitDue(bool tapsWaiting, bool listIsToday, int64_t lastAttempt, int64_t now);

// What one GET .../done or .../undo answer means for the queue.
enum class SendOutcome : uint8_t {
  Sent,   // 200 with the expected "<id>\t<state>": drop the change
  Stale,  // 404 not_on_todays_list or 409 changed: drop it and fetch the list again
  Stop,   // anything else (no network, 401, server error): keep it, try later
};
SendOutcome classifySend(int httpStatus, const std::string& body, const TodoChange& change);

// The request path for a change, relative to the base URL.
std::string todoActionPath(const TodoChange& change);

// "2026-11-28" -> "28.11.", "" for anything else.
std::string shortGermanDate(const std::string& iso);

// --- Free-day picture (GET /display/art) --------------------------------------

// "<date>\t<occasion>\t<credit>\n" from /display/art/info.
struct ArtInfo {
  std::string date;      // YYYY-MM-DD, the worker's today (Berlin)
  std::string occasion;  // weihnachten | silvester | ostern | winter | ...
  std::string credit;    // "Foto: Ann Lee · CC BY-SA 2.0"
};
// False for anything but one such line with a valid date and a credit.
bool parseArtInfo(const std::string& text, ArtInfo& out);

// A holiday (weihnachten, silvester, ostern) rather than just the season. A
// day with nothing on it shows the built-in motif unless it is one.
bool artFestive(const std::string& occasion);

// Whether a free area shows today's photo: only for today, and only when the
// day has all-day boxes or is a holiday. Otherwise the built-in motif.
bool artShown(bool isToday, bool hasBars, const std::string& occasion);

// Easter Sunday (Gregorian) as YYYY-MM-DD, as the worker computes it.
std::string easterSunday(int year);

// Whether a day of this date and these all-day boxes could show the photo:
// all-day boxes, or one of the worker's holidays (24-26 Dec, 31 Dec, 1 Jan,
// Good Friday to Easter Monday). Only then is it worth a Wi-Fi visit.
bool artWorthFetching(bool hasBars, const std::string& isoDate);

// A Wi-Fi visit for the picture: none stored for today, today not settled
// (the worker said it has none) and the last try at least 3 h ago. The try
// counts before joining, so no network in range costs one visit per 3 h. A
// sync the user started ignores the settled day and waits only 10 minutes.
// A try stamped after `now` (the clock was set back) does not block.
bool artVisitDue(const std::string& storedDate, const std::string& settledDate, const std::string& today,
                 int64_t lastAttempt, int64_t now, bool userAsked);

// The part of an imgW x imgH picture shown in an areaW x areaH box: centred,
// never scaled. Smaller than the box along any side where the picture is smaller.
struct ArtCrop {
  int srcX = 0, srcY = 0, w = 0, h = 0;
};
ArtCrop artCrop(int imgW, int imgH, int areaW, int areaH);

}  // namespace deskleaf::feed
