// Host tests for lib/DeskleafCalendar. Hash vectors are the contract vectors
// of the Swift bridge (deskleaf-display: EinkalHashTests.swift).
//   ./test/deskleaf_calendar/run.sh
#include <algorithm>
#include <DeskleafCalendar.h>

#include <cstdio>
#include <cstring>
#include <string>

using namespace deskleaf;

static int failures = 0;
#define CHECK(cond)                                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                  \
    }                                                              \
  } while (0)

static const std::string kEv1 =
    R"({"date":"2026-09-11","start":"2026-09-11T10:00:00+02:00","end":"2026-09-11T11:00:00+02:00","subject":"Team Weekly","organizer":"Chefin","location":"Raum 3","importance":"normal","hasAttachments":false,"meetingPlatform":"teams","calendar":"Arbeit","isRecurring":true,"isMoved":false,"isCancelled":false,"isAllDay":false,"notes":"Agenda","numAttendees":4})";
static const std::string kEv2 =
    R"({"date":"2026-09-11","start":"2026-09-11T14:00:00+02:00","end":"2026-09-11T14:30:00+02:00","subject":"1:1","importance":"normal","hasAttachments":false,"calendar":"Arbeit","isRecurring":false,"isMoved":false,"isCancelled":false,"isAllDay":false,"notes":"","numAttendees":0})";

static uint32_t hashOf(const std::string& json) {
  std::vector<CalEvent> ev;
  if (!parsePayload(json.data(), json.size(), ev)) {
    return fnv1a(reinterpret_cast<const uint8_t*>(json.data()), json.size());
  }
  return semanticPayloadHash(ev);
}

static std::string replace(std::string s, const std::string& a, const std::string& b) {
  const size_t p = s.find(a);
  if (p != std::string::npos) s.replace(p, a.size(), b);
  return s;
}

static void testHashContract() {
  CHECK(hashOf("[]") == 0x811C9DC5u);
  // Same vectors as the worker's weekHashHex (deskleaf-for-ai, display-weeks.test.mjs).
  CHECK(weekHash("a", 1) == 0xE40C292Cu && weekHash("foobar", 6) == 0xBF9CF968u && weekHash("", 0) == 0u);
  CHECK(hashOf("[" + kEv1 + "]") == 0x272257CDu);
  CHECK(hashOf("[" + kEv1 + "," + kEv2 + "]") == 0xF26E1C55u);
  CHECK(hashOf("[" + kEv2 + "," + kEv1 + "]") == 0xF26E1C55u);
  std::string noisy = replace(kEv1, "Team Weekly", "  Team Weekly \\r\\n");
  noisy = replace(noisy, R"("notes":"Agenda")", R"("notes":"Agenda  ")");
  CHECK(hashOf("[" + noisy + "]") == 0x272257CDu);
  CHECK(hashOf("[" + replace(kEv1, "Team Weekly", "Team Weekly 2") + "]") == 0x49F1CD2Fu);
  CHECK(hashOf("[" + replace(kEv1, R"("notes":"Agenda")", R"("notes":"Agenda","hasObsidianNote":false)") + "]") ==
        0x272257CDu);
  CHECK(hashOf("[" + replace(kEv1, R"("notes":"Agenda")", R"("notes":"Agenda","hasObsidianNote":true)") + "]") ==
        0x8249DE82u);
  CHECK(hashOf("not json") == 0x87817168u);
}

static void testDaySelection() {
  const std::string json = "[" + kEv2 + "," + kEv1 +
                           R"(,{"start":"2026-09-11T00:00:00","end":"2026-09-12T00:00:00","subject":"Urlaub","isAllDay":true},)"
                           R"({"start":"2026-09-12T09:00:00","end":"2026-09-12T10:00:00","subject":"Morgen"}])";
  std::vector<CalEvent> ev;
  CHECK(parsePayload(json.data(), json.size(), ev));
  CHECK(ev.size() == 4);
  const auto day = eventsOnDate(ev, "2026-09-11");
  CHECK(day.size() == 3);
  CHECK(day[0]->subject == "Urlaub");
  CHECK(day[1]->subject == "Team Weekly");
  CHECK(day[2]->subject == "1:1");
  CHECK(day[1]->platform() == MeetingPlatform::Teams);
  CHECK(day[1]->startMinutes() == 600);
  CHECK(day[1]->endMinutes() == 660);
  CHECK(day[0]->endMinutes() == 24 * 60);  // ends next day
  CHECK(dayHash(day, "2026-09-11") != dayHash(day, "2026-09-12"));
  const auto next = eventsOnDate(ev, "2026-09-12");
  CHECK(next.size() == 1);
  CHECK(dayHash(day, "2026-09-11") == dayHash(eventsOnDate(ev, "2026-09-11"), "2026-09-11"));
}

static void testMultiDay() {
  const std::string json =
      R"([{"start":"2026-11-05T00:00:00","end":"2026-11-07T00:00:00","subject":"Vorwerk","isAllDay":true},)"
      R"({"start":"2026-11-05T09:00:00+01:00","end":"2026-11-06T17:00:00+01:00","subject":"Messe"},)"
      R"({"start":"2026-11-05T22:00:00","end":"2026-11-06T00:00:00","subject":"Spaet"},)"
      R"({"start":"2026-11-06T10:00:00","end":"2026-11-06T11:00:00","subject":"Call"}])";
  std::vector<CalEvent> ev;
  CHECK(parsePayload(json.data(), json.size(), ev));
  CHECK(ev[0].lastDate() == "2026-11-06");  // all-day end is exclusive
  CHECK(ev[1].lastDate() == "2026-11-06");
  CHECK(ev[2].lastDate() == "2026-11-05");  // ends at midnight
  const auto day2 = eventsOnDate(ev, "2026-11-06");
  CHECK(day2.size() == 3);
  // All-day stays a bar; the timed two-day event is a 00:00-17:00 segment.
  CHECK(day2[0]->subject == "Vorwerk" && day2[0]->barOn("2026-11-06"));
  CHECK(day2[1]->subject == "Messe" && !day2[1]->barOn("2026-11-06"));
  CHECK(day2[1]->startMinutesOn("2026-11-06") == 0 && day2[1]->endMinutesOn("2026-11-06") == 17 * 60);
  CHECK(day2[1]->startMinutesOn("2026-11-05") == 9 * 60 && day2[1]->endMinutesOn("2026-11-05") == 24 * 60);
  CHECK(day2[2]->subject == "Call" && !day2[2]->barOn("2026-11-06"));
  CHECK(ev[3].endMinutesOn("2026-11-06") == 11 * 60);  // single-day unchanged
  CHECK(eventsOnDate(ev, "2026-11-05").size() == 3);
  CHECK(eventsOnDate(ev, "2026-11-07").empty());
  // A three-day timed event: the middle day is fully covered, so a bar.
  const std::string three = R"([{"start":"2026-11-05T09:00:00","end":"2026-11-07T17:00:00","subject":"Klausur"}])";
  std::vector<CalEvent> ev3;
  CHECK(parsePayload(three.data(), three.size(), ev3));
  CHECK(!ev3[0].barOn("2026-11-05") && ev3[0].barOn("2026-11-06") && !ev3[0].barOn("2026-11-07"));
  // A stay from midnight to midnight: every day a bar, also the first and last one.
  const std::string stay = R"([{"start":"2026-12-21T00:00:00","end":"2027-01-06T00:00:00","subject":"Urlaub"}])";
  std::vector<CalEvent> evs;
  CHECK(parsePayload(stay.data(), stay.size(), evs));
  CHECK(evs[0].barOn("2026-12-21") && evs[0].barOn("2026-12-28") && evs[0].barOn("2027-01-05"));
  CHECK(!evs[0].barOn("2026-12-20") && !evs[0].barOn("2027-01-06"));
  // Ends at 18:00 on its last day: that day stays a timed block.
  const std::string evening = R"([{"start":"2026-12-21T00:00:00","end":"2026-12-22T18:00:00","subject":"Reise"}])";
  std::vector<CalEvent> eve;
  CHECK(parsePayload(evening.data(), evening.size(), eve));
  CHECK(eve[0].barOn("2026-12-21") && !eve[0].barOn("2026-12-22"));
  // One day from midnight to midnight: a bar.
  const std::string oneDay = R"([{"start":"2026-12-21T00:00:00","end":"2026-12-22T00:00:00","subject":"Frei"}])";
  std::vector<CalEvent> ev1;
  CHECK(parsePayload(oneDay.data(), oneDay.size(), ev1));
  CHECK(ev1[0].barOn("2026-12-21") && !ev1[0].barOn("2026-12-22"));
}

static void testPlatforms() {
  CalEvent e;
  e.location = "Microsoft Teams-Besprechung";
  CHECK(e.platform() == MeetingPlatform::Teams && !e.isOnSite());
  e.location = "+49 40 123 456 78";
  CHECK(e.platform() == MeetingPlatform::Phone && !e.isOnSite());
  e.location = "";
  e.subject = "Telefontermin Mobilitätsberatung";
  CHECK(e.platform() == MeetingPlatform::Phone);
  e.subject = "Mobilitätsberatung mit SIXT";
  e.location = "Call";
  CHECK(e.platform() == MeetingPlatform::Phone && !e.isOnSite());
  e.location = "Callcenter Altona";
  CHECK(e.platform() == MeetingPlatform::None);
  e.location = "https://us02web.zoom.us/j/123456789";
  CHECK(e.platform() == MeetingPlatform::Zoom && !e.isOnSite());
  e.location = "Webex";
  CHECK(e.platform() == MeetingPlatform::Webex);
  e.location = "https://acme.webex.com/meet/nils";
  CHECK(e.platform() == MeetingPlatform::Webex);
  e.location = "Zoomstraße 3, Hamburg";
  CHECK(e.platform() == MeetingPlatform::None);
  e.subject = "Workshop";
  e.location = "Hobenköök, Stockmeyerstraße 43, Hamburg";
  CHECK(e.platform() == MeetingPlatform::None && e.isOnSite());
  e.location = "Online";
  CHECK(!e.isOnSite());
  e.location = "https://join.ecke.lt/abc";
  CHECK(e.platform() == MeetingPlatform::Ne);
  e.location = "";
  e.meetingPlatformRaw = "teams";
  CHECK(e.platform() == MeetingPlatform::Teams);
}

static void testAttendees() {
  const std::string json =
      R"([{"start":"2026-11-13T10:30:00","end":"2026-11-13T11:00:00","subject":"Briefing","numAttendees":2,"attendees":["Luis","Stefan Munz"]},)"
      R"({"start":"2026-11-13T12:00:00","end":"2026-11-13T12:30:00","subject":"Alt","numAttendees":1}])";
  std::vector<CalEvent> events;
  CHECK(parsePayload(json.data(), json.size(), events));
  CHECK(events.size() == 2);
  CHECK(events[0].attendees.size() == 2 && events[0].attendees[1] == "Stefan Munz");
  CHECK(events[1].attendees.empty() && events[1].numAttendees == 1);
}

static void testPlace() {
  CalEvent e;
  e.location = "https://zealnetwork.zoom.us/j/9915?pwd=x&from=addon; HAM - St. Pauli";
  e.meetingPlatformRaw = "zoom";
  CHECK(e.place() == "HAM - St. Pauli");
  CHECK(!e.isOnSite());
  e.location = "Microsoft Teams-Besprechung";
  CHECK(e.place().empty());
  e.location = "+49 40 123456";
  CHECK(e.place().empty());
  e.meetingPlatformRaw.clear();
  e.location = "Büro Hamburg; Raum 4";
  CHECK(e.place() == "Büro Hamburg, Raum 4");
  CHECK(e.isOnSite());
  e.location = "Meeting room Alster";
  CHECK(e.place() == "Meeting room Alster");
}

static void testOrganizer() {
  CalEvent e;
  e.organizer = "Koschmieder, Thomas";
  CHECK(e.organizerName() == "Thomas Koschmieder");
  e.organizer = "\"Koschmieder, Thomas\"";
  CHECK(e.organizerName() == "Thomas Koschmieder");
  e.organizer = "Alexander Rommel";
  CHECK(e.organizerName() == "Alexander Rommel");
  e.organizer = "chefin@example.com";
  CHECK(e.organizerName() == "chefin@example.com");
  e.organizer = "Olaf.Tietze@lotto24.de";
  CHECK(e.organizerName() == "Olaf Tietze");
  e.organizer = "maximilian.keiff.external@lotto24.de";
  CHECK(e.organizerName() == "Maximilian Keiff");
  e.organizer = "Marc.Herbrechter.Extern@signal-iduna.de";
  CHECK(e.organizerName() == "Marc Herbrechter");
  e.organizer = "Finn Linde [External]";
  CHECK(e.organizerName() == "Finn Linde");
  e.organizer = "Lisa Berg (Extern)";
  CHECK(e.organizerName() == "Lisa Berg");
  e.organizer = "Externbrink, Kai";
  CHECK(e.organizerName() == "Kai Externbrink");
  e.organizer = "mailto:c_6724f2d1a7f0202e9cc1c51e1ffa16d606@group.calendar.google.com";
  CHECK(e.organizerName().empty());
  e.organizer = "mailto:Olaf.Tietze@lotto24.de";
  CHECK(e.organizerName() == "Olaf Tietze");
  e.organizer = "max.muster2@example.com";
  CHECK(e.organizerName() == "max.muster2@example.com");
  e.organizer = "A, B, C";
  CHECK(e.organizerName() == "A, B, C");
}

static void testLocation() {
  CalEvent e;
  e.location = "; DE-HB-Raum 4";
  CHECK(e.displayLocation() == "Raum 4");
  e.location = "obsidian://open?vault=Brain";
  CHECK(e.displayLocation().empty());
  e.location = "https://meet.google.com/abc";
  CHECK(e.platform() == MeetingPlatform::Meet);
}

static void testLayout() {
  // A 9-11, B 9-10, C 10-11, D 12-13
  const auto boxes = layoutDay({{540, 660}, {540, 600}, {600, 660}, {720, 780}});
  CHECK(boxes.size() == 4);
  auto find = [&](size_t idx) -> const LayoutBox& {
    for (const auto& b : boxes)
      if (b.eventIndex == idx) return b;
    return boxes[0];
  };
  CHECK(find(0).column == 0 && find(0).groupColumns == 2 && find(0).colSpan == 1);
  CHECK(find(1).column == 1 && find(1).groupColumns == 2);
  CHECK(find(2).column == 1 && find(2).groupColumns == 2);
  CHECK(find(3).column == 0 && find(3).groupColumns == 1 && find(3).colSpan == 1);
  // Three columns where the short left event lets the middle one span.
  const auto b2 = layoutDay({{540, 720}, {540, 600}, {560, 620}, {620, 700}});
  CHECK(b2.size() == 4);
  for (const auto& b : b2) {
    if (b.eventIndex == 3) CHECK(b.column == 1 && b.colSpan == 2 && b.groupColumns == 3);
  }
}


static void testCascade() {
  // A 9-17 all day, B 9:10-9:40 starts with it, C 12-13 lies on top of A,
  // D 12:10-12:40 next to C, E 14-14:30 on A only.
  const auto boxes = layoutCascade({{540, 1020}, {550, 580}, {720, 780}, {730, 760}, {840, 870}});
  CHECK(boxes.size() == 5);
  auto find = [&](size_t idx) -> const CascadeBox& {
    for (const auto& b : boxes)
      if (b.box.eventIndex == idx) return b;
    return boxes[0];
  };
  CHECK(find(0).level == 0 && find(0).box.groupColumns == 2 && find(0).box.column == 0);
  CHECK(find(0).box.endMin == 1020);
  CHECK(find(1).level == 0 && find(1).box.column == 1);
  CHECK(find(2).level == 1 && find(2).box.groupColumns == 2 && find(2).box.column == 0);
  CHECK(find(3).level == 1 && find(3).box.column == 1);
  CHECK(find(4).level == 1 && find(4).box.groupColumns == 1);
  // Lower levels are drawn first.
  for (size_t i = 1; i < boxes.size(); ++i) CHECK(boxes[i - 1].level <= boxes[i].level);
  // Nested: F 10-11 on A is level 1, G 10:40-10:50 on both is level 2.
  const auto n = layoutCascade({{540, 1020}, {600, 660}, {640, 650}});
  for (const auto& b : n) CHECK(b.level == static_cast<int>(b.box.eventIndex));
}


static void testAttendeesLine() {
  CHECK(attendeesLine({"Anna\x1fLotto24", "Paul", "Max Muster\x1fLotto24", "Bob\x1fTchibo"}) ==
        "Lotto24: Anna, Max Muster \xC2\xB7 Tchibo: Bob \xC2\xB7 Paul");
  CHECK(attendeesLine({"Paul", "Lisa"}) == "Paul, Lisa");
  CHECK(attendeesLine({}).empty());
  // Brackets in a display name are not a company.
  CHECK(attendeesLine({"Nils Eckelt (Extern)"}) == "Nils Eckelt (Extern)");
  const auto g = groupAttendees({"Paul", "Kai Dahl\x1fSI", "Johann Laur\x1fSI\x1f" "e2", "Seb\x1f\x1f" "2"});
  CHECK(g.size() == 2 && g[0].company == "SI" && g[0].people.size() == 2 && g[1].people[0].name == "Paul");
  CHECK(g[0].people[1].guest && g[0].people[1].addresses == 2 && !g[0].people[0].guest);
  CHECK(g[1].people[1].name == "Seb" && g[1].people[1].addresses == 2 && !g[1].people[1].guest);
  CHECK(attendeesLine({"Lisa\x1fLotto24\x1f" "e"}) == "Lotto24: Lisa (ext)");
  // Freelancers, one company each: one group "Weitere" with the company in brackets.
  const auto f = foldSingleCompanies(groupAttendees(
      {"Paul", "Jannik\x1f" "B310", "Benedikt\x1fHW", "Malte\x1fHW", "Luis\x1fLoopwize\x1f" "e"}));
  CHECK(f.size() == 2 && f[0].company == "HW" && f[1].company.empty() && f[1].people.size() == 3);
  CHECK(f[1].people[0].name == "Jannik (B310)" && f[1].people[1].name == "Luis (Loopwize)" && f[1].people[1].guest);
  CHECK(f[1].people[2].name == "Paul");
  // A single one-person company keeps its heading.
  const auto k = foldSingleCompanies(groupAttendees({"Jannik\x1f" "B310", "Malte\x1fHW", "Kai\x1fHW"}));
  CHECK(k.size() == 2 && k[0].company == "B310");
}

static void testDates() {
  CHECK(weekdayMon0({2026, 11, 3}) == 1);  // Tuesday
  CHECK(weekdayMon0({1970, 1, 1}) == 3);
  CHECK(isoWeek({2026, 11, 3}) == 45);
  CHECK(isoWeek({2027, 1, 1}) == 53);  // Fri 1 Jan 2027 belongs to 2026-W53
  CHECK(isoWeek({2026, 1, 1}) == 1);
  CHECK(isoString(addDays({2026, 12, 31}, 1)) == "2027-01-01");
  CHECK(isoString(addDays({2028, 3, 1}, -1)) == "2028-02-29");
  CHECK(daysInMonth(2026, 2) == 28);
  CHECK(daysInMonth(2000, 2) == 29);
  CHECK(std::strcmp(monthNameDe(3), "März") == 0);
}

static void testWake() {
  struct tm t {};
  t.tm_wday = 2;  // Tuesday
  t.tm_hour = 10;
  t.tm_min = 3;
  CHECK(nextWakeMinutes(t) == 15);
  t.tm_hour = 5;
  t.tm_min = 30;
  CHECK(nextWakeMinutes(t) == 90);
  t.tm_hour = 20;
  t.tm_min = 0;
  CHECK(nextWakeMinutes(t) == 245);
  t.tm_wday = 6;  // Saturday
  t.tm_hour = 9;
  CHECK(nextWakeMinutes(t) == 180);
  t.tm_hour = 13;
  CHECK(nextWakeMinutes(t) == 665);
}

static void testWeekSync() {
  Date d{};
  CHECK(parseIsoDate("2026-11-07", d) && d.year == 2026 && d.month == 11 && d.day == 7);
  CHECK(!parseIsoDate("2026-13-01", d) && !parseIsoDate("2026-11-x7", d) && !parseIsoDate("2026-02-30", d));
  CHECK(isoString(mondayOf({2026, 11, 7})) == "2026-11-02");
  CHECK(isoString(mondayOf({2026, 11, 2})) == "2026-11-02");
  CHECK(isoString(mondayOf({2027, 1, 3})) == "2026-12-28");

  CHECK(weekHash("", 0) == 0);
  CHECK(weekHash("[]", 2) == 0x741638A5u);  // same vector in WeekSyncTests.swift
  // Contract vector shared with WeekSyncTests.swift.
  const std::vector<WeekEntry> set = {{"2026-11-02", 0x1234ABCDu}, {"2026-11-09", 0}};
  CHECK(weekSetHash(set) == 0x07FCC1C0u);
  CHECK(weekSetHash(set) != weekSetHash({{"2026-11-02", 0x1234ABCDu}}));
  CHECK(weekSetHash({}) == 2166136261u);

  const std::string body =
      "W:2026-11-02:2\n[]\n"
      "W:2026-11-09:0\n\n"
      "W:2026-11-16:61\n[{\"start\":\"2026-11-17T09:00:00\",\"end\":\"2026-11-17T10:00:00\"}]\n";
  std::vector<WeekFrame> frames;
  CHECK(parseWeekFrames(body.data(), body.size(), frames) && frames.size() == 3);
  CHECK(frames.size() == 3 && frames[0].monday == "2026-11-02" && frames[0].len == 2 &&
        std::string(frames[0].json, frames[0].len) == "[]");
  CHECK(frames.size() == 3 && frames[1].len == 0);
  if (frames.size() == 3) {
    std::vector<CalEvent> week;
    CHECK(parsePayload(frames[2].json, frames[2].len, week) && week.size() == 1);
  }
  frames.clear();
  const std::string truncated = "W:2026-11-02:99\n[]";
  CHECK(!parseWeekFrames(truncated.data(), truncated.size(), frames));
  const std::string garbage = "LEN:3\nabc";
  CHECK(!parseWeekFrames(garbage.data(), garbage.size(), frames));
  {
    // Extra frames after the weeks: the Brain's notes (K) and the to-do list (T).
    const std::string withExtras = "W:2026-11-02:2\n[]\nK:7\n{\"a\":1}\nT:3\n#x\n\n";
    std::vector<WeekFrame> weeks;
    std::vector<ExtraFrame> extras;
    CHECK(parseWeekFrames(withExtras.data(), withExtras.size(), weeks, &extras));
    CHECK(weeks.size() == 1 && extras.size() == 2);
    CHECK(extras.size() == 2 && extras[0].tag == 'K' && std::string(extras[0].data, extras[0].len) == "{\"a\":1}");
    CHECK(extras.size() == 2 && extras[1].tag == 'T' && std::string(extras[1].data, extras[1].len) == "#x\n");
    weeks.clear();
    CHECK(parseWeekFrames(withExtras.data(), withExtras.size(), weeks));  // skipped without a sink
    CHECK(weeks.size() == 1);
    const std::string onlyExtras = "T:2\n#y\n";
    extras.clear();
    weeks.clear();
    CHECK(parseWeekFrames(onlyExtras.data(), onlyExtras.size(), weeks, &extras) && weeks.empty() && extras.size() == 1);
    const std::string badExtra = "K:99\n{}\n";
    CHECK(!parseWeekFrames(badExtra.data(), badExtra.size(), weeks, &extras));
    // /display/sync: picture, inbox and firmware frames too; a cut-off answer keeps what came.
    const std::string sync = "W:2026-11-02:2\n[]\nT:3\n#x\n\nA:5\nd\to\tc\nF:7\n2.0.9\tu\nI:99\nab";
    extras.clear();
    weeks.clear();
    CHECK(!parseWeekFrames(sync.data(), sync.size(), weeks, &extras));
    CHECK(weeks.size() == 1 && extras.size() == 3);
    CHECK(extras.size() == 3 && extras[1].tag == 'A' && std::string(extras[1].data, extras[1].len) == "d\to\tc");
    CHECK(extras.size() == 3 && extras[2].tag == 'F' && std::string(extras[2].data, extras[2].len) == "2.0.9\tu");
    const std::string notAFrame = "w:2\nab\n";  // lower case: not a tag
    extras.clear();
    CHECK(!parseWeekFrames(notAFrame.data(), notAFrame.size(), weeks, &extras) && extras.empty());
  }

  // A multi-day event repeats in both weeks; merging keeps one.
  CalEvent trip;
  trip.start = "2026-11-06T09:00:00";
  trip.end = "2026-11-10T17:00:00";
  trip.subject = "Vorwerk";
  CalEvent other = trip;
  other.subject = "Anderes";
  std::vector<CalEvent> merged = {trip};
  std::vector<CalEvent> next = {trip, other};
  appendUnique(merged, next);
  CHECK(merged.size() == 2 && next.empty());
}

static void testNotes() {
  const std::string note =
      "REMINDER\n\xE2\x94\x80\xE2\x94\x80\xE2\x94\x80\n## Beschreibung\nSquad: **App-SB**\n\n\n"
      "# Training\nTermin mit [[people/Thomas Koschmieder|Thomas]] und [[Anne]].\n"
      "<!-- Vorbefuellt aus \"Laufende Themen\" -->\n"
      "- [ ] Folien schicken\n  - [x] Raum\n* Punkt mit [Link](https://x.y)\n---\n";
  const auto blocks = parseNotes(note);
  using K = NoteBlock::Kind;
  const std::vector<K> kinds = {K::Paragraph, K::Rule, K::Heading2, K::Paragraph, K::Blank, K::Heading1,
                                K::Paragraph, K::Task, K::TaskDone, K::Bullet, K::Rule};
  CHECK(blocks.size() == kinds.size());
  for (size_t i = 0; i < blocks.size() && i < kinds.size(); ++i) CHECK(blocks[i].kind == kinds[i]);
  if (blocks.size() == kinds.size()) {
    CHECK(blocks[3].text == "Squad: App-SB");
    CHECK(blocks[6].text == "Termin mit Thomas und Anne.");
    CHECK(blocks[8].indent == 1 && blocks[8].text == "Raum");
    CHECK(blocks[9].text == "Punkt mit Link");
  }
  CHECK(plainNotes(note) ==
        "REMINDER\nBeschreibung\nSquad: App-SB\nTraining\nTermin mit Thomas und Anne.\n"
        "[ ] Folien schicken\n[x] Raum\n- Punkt mit Link");
  CHECK(parseNotes("#projekt/deskleaf").size() == 1 && parseNotes("#projekt/deskleaf")[0].kind == K::Paragraph);
  CHECK(parseNotes("").empty());
}

static void testBatteryHistory() {
  CHECK(batteryHistoryLines({}).empty());
  const auto one = batteryHistoryLines({{1794040705, 4292}, {1794041605, 4287}});
  CHECK(one.size() == 1 && one[0] == "XHIS:1794040705:4292;1794041605:4287\n");
  std::vector<BatteryReading> many;
  for (int i = 0; i < 40; ++i) many.push_back({1794040705LL + i * 900, static_cast<uint16_t>(4200 - i)});
  const auto lines = batteryHistoryLines(many);
  size_t items = 0;
  for (const auto& l : lines) {
    CHECK(l.size() <= 240 && l.rfind("XHIS:", 0) == 0 && l.back() == '\n');
    items += static_cast<size_t>(std::count(l.begin(), l.end(), ';')) + 1;
  }
  CHECK(lines.size() > 1 && items == 40);
  const auto acts = activityHistoryLines({{1794040705123LL, ActivityType::FirmwareInstalled},
                                          {1794040800456LL, ActivityType::DisplayRefreshed}});
  CHECK(acts.size() == 1 && acts[0] == "XACT:1794040705123:5;1794040800456:4\n");
}

static void testHistoryLog() {
  CHECK(appendHistoryLine("", "a", 3) == "a\n");
  CHECK(appendHistoryLine("a\nb", "c", 3) == "a\nb\nc\n");  // missing newline added
  CHECK(appendHistoryLine("a\nb\nc\n", "d", 3) == "b\nc\nd\n");
  CHECK(appendHistoryLine("a\nb\nc\nd\n", "e", 2) == "d\ne\n");
  CHECK(appendHistoryLine("a\n", "b", 0).empty());
}

int runFeedTests();
int runKnowledgeTests();
int runPlanTests();

int main() {
  testAttendees();
  testHashContract();
  testBatteryHistory();
  testHistoryLog();
  testNotes();
  testWeekSync();
  testDaySelection();
  testMultiDay();
  testPlatforms();
  testOrganizer();
  testPlace();
  testLocation();
  testLayout();
  testCascade();
  testAttendeesLine();
  testDates();
  testWake();
  failures += runFeedTests();
  failures += runKnowledgeTests();
  failures += runPlanTests();
  if (failures == 0) std::printf("deskleaf_calendar: all tests passed\n");
  return failures == 0 ? 0 : 1;
}
