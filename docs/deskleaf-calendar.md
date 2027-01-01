# Deskleaf calendar (fork feature, X4 Pro)

Shows the calendar of the Deskleaf bridge (macOS, repository
`eckelt/deskleaf-display`) on the Xteink X4 Pro. Built only in the `x4pro`
profiles (`-DDESKLEAF_CALENDAR=1`).

## What it does

- **Sleep screen "Calendar"** (Settings → Display → Sleep screen): today's
  timeline is drawn when the reader sleeps. An RTC timer wakes the device
  2 minutes later and then on the Deskleaf schedule (workdays 07:00–19:00
  every 15 min, otherwise at 07:00, noon on weekends and 00:05). Each timer
  wake syncs over BLE and redraws only when today's view changed, then sleeps
  again without starting the UI or the frontlight. Any button press during a
  timer wake cancels it and boots normally.
- **Home → Calendar**: three zoom levels in one app: the day (this view),
  the week and the quarter (the Verfügbarkeit views below). Left/Right or
  swipes page days. Confirm ("Woche") or a tap on the header opens the shown
  day's week, and in the week a tap on a day's head opens that day here: the
  position stays. A swipe up from the bottom edge returns to today (in the
  week: this week) instead of going home; a home key's tap still goes home.
  Back (button or the left-edge gesture) zooms out: day → week → quarter →
  home. A long press on Confirm or a long touch syncs. A tap on an event
  in the day view opens a popup card over the faded day (when, calendar,
  title, icon chips, place, organizer, notes preview; as tall as its
  content). A tap on the card or Confirm opens the detail page with its own
  header (calendar · date, title, time); a tap beside it or Back closes it.
- Notes: the detail view renders a Markdown subset (headings, bullets, tasks,
  rules; HTML comments and link markup removed, `parseNotes`); event boxes
  show the same notes as plain lines. Long notes continue on further pages:
  Left/Right or swipes page, "weiter »" marks that more follows.
- The month view shows the calendar week at the bottom of each Monday cell.
- Weekends show Saturday and Sunday side by side on a shared hour axis, on
  the sleep screen and in the day view (paging goes Friday, weekend, Monday).
  Without timed events there is no axis and the two columns use the full width.
- Event boxes: title on the left; on the right the place icon (Teams, Meet,
  Zoom, Webex, NE, LinkedIn, phone or an on-site pin), series and attachment,
  20x20 from `scripts/deskleaf_icons`. Then time · organizer +attendees,
  location and notes; the Obsidian icon sits bottom right.
- With the next-day peek on, a weekday shows the next day in a narrow column
  on the right: its weekday and date on top, its all-day boxes beside today's, then its
  timed events on the shared hour axis. Today's all-day boxes stay over
  today's column.
- A day (or weekend) without timed events (and without the next-day peek)
  shows a picture in the free area below its all-day boxes: today's photo
  (see "Free-day photo") when the day has all-day boxes or is a holiday,
  otherwise the Deskleaf free-day motif from deskleaf-display. `scripts/deskleaf_freeday_art.py` generates
  `src/deskleaf/FreeDayArtData.cpp` from it and widens the sides so the sky
  fades into the paper on the wider screen.
- Multi-day events show on every day they cover. Timed ones keep their times
  on a day they cover only in part ("ab 09:00", "bis 17:00"); days they fill
  from 00:00 to 24:00 and all-day events show as day bars. Not shown on
  cover-grid home themes.
- The app shows the stored calendar at once. Data older than an hour syncs on
  entry. The sync runs on a worker task (`deskleaf::bgsync`), so paging and
  details stay usable. A screen change or sleep stops it first, and the BLE
  page turner pauses meanwhile, because both use the same BLE stack.

## Bridge protocol

The device keeps a window of 40 weeks (13 back, the current one, 26 ahead)
as one file per week, and asks with
`WREQ:<set hash>:<battery mV>:<first Monday>:<weeks>:<Brain hash>:<to-do hash>`.
The set hash is FNV-1a over `YYYY-MM-DD:HASH8\n` per week of the window; a
week's hash is FNV-1a over exactly the JSON bytes the bridge sent for it, 0 when it is empty. The
bridge (deskleaf-display, `swift/Sources/DeskleafCore/WeekSync.swift`) answers
`TIME`, `TZ` and either `SAME` or `LEN[F]:<n>` with frames
`W:<Monday>:<n>\n<JSON array>\n` for the weeks that changed (`n` = 0: empty
now). It remembers its last two deliveries: when the device's set hash matches
one of them, only the weeks changed since are sent; otherwise all of them. An event is listed in
every week it covers, and the device merges the weeks it loads without
duplicates. Contract vectors on both sides: `test/deskleaf_calendar`,
`WeekSyncTests.swift`.

The bridge only relays what the Deskleaf worker builds: the week frames come
from `/display/weeks`, the same week frames that open the device's
`/display/sync` answer over Wi-Fi. When the Brain hash (the `hash` of `/display/knowledge`, `-`
without stored notes) or the to-do hash (FNV-1a of the stored list) differs
from the worker's, the bridge appends `K:<n>\n<JSON>\n` and `T:<n>\n<list>\n`
after the weeks, so the device needs no Wi-Fi visit for them.

Without the bridge (hourly, or at once when the user starts a sync) one Wi-Fi
visit brings everything. It sends the waiting to-do taps first, then asks
`GET /display/sync` for this week plus `k=<Brain hash>&t=<to-do hash>&inbox=1&fw=<a.b.c>`
(and `art=<stored date or ->&artsize=480x640x1` while today could show a
picture, see "Free-day photo"). The answer holds the week frame if this week
changed, then only the parts that are new, in this order: T (to-dos), I (inbox
listing; the files are downloaded after), K (Brain notes), A (picture info;
the picture is downloaded after), F (a newer firmware). A cut-off answer
keeps the frames that came. After that the other weeks follow in parts of up
to six weeks: the ones ahead first, the past last. Each request sends
`have=<HASH8>,<HASH8>,...`, the stored hash per week, and the worker answers
only with the weeks that differ; an unchanged window is an empty body, so
nothing is written and nothing redrawn. With the bridge in reach, Wi-Fi is
used only for what the bridge cannot bring: files it announced (at once), and
taps to send and today's picture (hourly, or when the user starts a sync at
most every 10 minutes). That visit sends the same `/display/sync` request without the to-do
and Brain hashes, which the bridge already brought. Entries marked free in the calendar
(`TRANSP:TRANSPARENT`) carry `isFree: true`.

The X4 Pro notes the events only it sees (sleep screen redrawn, bridge not
found, a new firmware at the first sync after an update) in `activity.hist`
and sends them first as `XACT:<epoch ms>:<type>;...` lines (types as the
Deskleaf's ACT: 4 refresh, 5 firmware, 6 bridge not found). Syncs that never
reach the bridge keep their battery reading in
`battery.hist`; the next sync sends them first as
`XHIS:<epoch>:<mV>;...` lines (each one BLE write), and the bridge files them
under the X4 Pro with their own time. A bridge without XHIS refuses the line;
the readings then stay on the card and the sync goes on.

The ESP32-C3 Deskleaf keeps its `REQ` payload. Until the first week sync the
X4 Pro still shows the `calendar.json` of earlier builds. Without a set clock the X4 Pro
sends one `REQ` first to get `TIME`, then the `WREQ`. While no timezone was
ever chosen in Settings (the clock keeps UTC), the first sync adopts the
bridge's `TZ` and saves it; a zone picked by the user always wins. The
Deskleaf firmware OTA and battery-history messages are not used. Every Wi-Fi
visit also starts an SNTP sync and waits up to 1.5 s for it before Wi-Fi goes
off, so the clock stays right while the bridge is out of reach (the internal
clock drifts in deep sleep).

Files in `/.crosspoint/deskleaf/` on the SD card: `weeks/<Monday>.json`,
`weeks.idx` (Monday and hash per stored week) and `state.json`. The calendar
app loads only the weeks its view shows; the sleep screen loads today's week.
The to-do list adds `todos.txt` (the last list from the worker),
and `todo-queue.txt` (taps not yet sent); `spick-rescued` marks the one-time move of old notes;
`hirn/` and `hirn-stamp.txt` hold the Brain's notes (see below).
`wifi.hist` logs every Wi-Fi visit (the last 400), to measure what Wi-Fi costs
the battery: `<epoch ms> <ok|fail> <ms with the radio on> <mV at join> <purpose>`
per line, purpose one of `sync` (`weeks` in older entries), `extras`, `inbox`, `update`, `plan`. It stays
on the card for now; sending it with the telemetry comes later.

## Spick and Heute

Two home tiles use the worker over Wi-Fi (`deskleaf-feed.txt`, see above):

- **Spick** shows Markdown notes from the display inbox
  (`GET /display/inbox`). Opening it fetches in the background; Confirm or a
  tap on the title row fetches again. Notes are saved to `/Spick/<inbox id>` and checked
  off (`/done`) only once they are on the card. Notes that firmware before
  2.0.69 saved to `/Inbox` move to `/Spick` once.
- **Checklisten** receive inbox entries of kind `list` (`<Name>.list`, one
  item per line): the items are appended to `/Checklisten/<Name>.txt` as open
  `- [ ]` lines; items already on the list keep their tick.
- **Heute** shows the daily to-do list (`GET /display/todos`). A tap ticks an
  item or opens it again; taps are stored at once and sent in order
  (`/display/todos/<id>/done` or `/undo`) a few seconds later or on the next
  Wi-Fi visit, then the list is fetched again; Confirm sends and fetches at
  once. The calendar sync brings the list as a T frame whenever it changed
  and sends waiting taps on its next Wi-Fi visit.

Only one task drives Wi-Fi: screen changes and deep sleep stop a running
fetch first.

## Verfügbarkeit (Plan)

The **Verfügbarkeit** views (internally PlanActivity; no home tile of their
own any more, they are the calendar's week and quarter) show 13
whole weeks (Monday of this week to a Sunday) of workload, and a week as a
timeline on demand. It works from the calendar weeks stored on the card (see
above), so it needs no network and no config of its own: own time comes from
the calendar `Nils`, partner time (family, Kita) from `Ohana`, other calendars
are left out, as in `/plan` of book.ecke.lt. Cancelled entries and entries
marked free (`isFree`) do not block. Public holidays in Hamburg are computed on
the device. Opening it starts the calendar's background sync (bridge, else
Wi-Fi) when the last sync is older than an hour, and what it brings is drawn
at once.

- No header in either view; the grids start at the top of the screen.
- Overview: from the Monday of the current week. Switching
  between overview and week does a half refresh against ghosting. One row per week, weekends half as wide; each day is a small
  upright timeline (07:00 at the top, 20:00 at the bottom, a tick at 13:00):
  own busy time dark gray, Ohana's (family, Kita) light gray (never blocking). Alone, each fills
  the strip's width; where they overlap, own time keeps the left two thirds and
  Ohana's takes the right third with a white gap, also when one or both are
  all-day (`overviewBars` in `lib/DeskleafCalendar`). Free time is white in a
  faint dotted outline, holidays a pale cell. Month names stand upright in a
  narrow strip before each month's first day. No cursor: today is inverted (black cell, white
  number, the strip unchanged).
- A tap opens that day's week, Confirm the week last looked at (else this one): a 07–20 h timeline for Mo–Fr plus
  one narrow "Sa/So" column holding both weekend days, 13:00 line denser, the
  "KW 3" upright in the top-left corner and the month bottom right. Entries are frameless areas as in the
  calendar: own ones light grey with bold title and time, partner ones
  paler; all-day entries (and 00:00–24:00 days of multi-day events) a strip on
  top. Entries overlapping one of their kind step right with a white outline;
  where own and partner time overlap, partner time takes the right third.
- In the week, Left/Right move a day (across week ends), Up/Down, the page
  buttons or a swipe (left/up: next) a week, Confirm steps through the day's entries, a tap selects the
  entry under the finger. A selected entry opens the calendar's own card for
  that event (the same as in the day view); Confirm or a tap on it opens the
  full page in the calendar, and Back from there returns to the week. Back or
  a tap beside the card closes it.
- Up to eight weeks stay in memory while Verfügbarkeit is open.

## Notes from the Brain

The notes come as K frames, from the bridge or in the `/display/sync`
answer, whenever their hash differs from the stored one: the JSON of
`GET /display/knowledge` without parameters, the worker's fixed window of last
week and the four after it, so both paths share one hash. It stores one file per event and per linked note
in `/.crosspoint/deskleaf/hirn/` (`e-<hash>.txt`, `n-<hash>.txt`) and the
answer's hash plus store time in `hirn-stamp.txt`; an unchanged hash leaves
`hirn/` untouched. An event's key is its start (`YYYY-MM-DDTHH:MM`) and title.

The event detail page shows the termin note under "Aus dem Hirn" after the
calendar notes, and the notes it links (people, customers) as chips under
"Im Hirn". A tap on a chip opens that note's card; Back, Confirm or a tap
returns to the event.
Only one level: a card links nowhere.

## Free-day photo

The device asks for today's picture only when today could show it: none
stored for today yet, no timed events, and all-day boxes or one of the
worker's holidays (24–26 Dec, 31 Dec, 1 Jan, Good Friday to Easter Monday).
The `/display/sync` answer then announces it as an A frame
(`<date>\t<occasion>\t<credit>`), and the device downloads
`GET /display/art?w=480&h=640&bits=1`, the same picture the info belongs to.
The picture is a freely licensed photo from Wikimedia Commons for the
occasion (Christmas, New Year, Easter, else the season), dithered to black and
white. The device keeps `dayphoto.bmp` and `dayphoto.txt` (the info line) in
`/.crosspoint/deskleaf/`. There is no timer of its own: every sync asks again
until a picture is stored, or the worker answers `<date>\t-\t-` (none today),
which is stored and ends the asking for the day. The calendar shows the
photo only for the shown day or weekend that includes today, cropped to the
free area, with the credit in its bottom right corner. A new photo redraws the
calendar and the sleep screen.

## Updates

The fork's CI (`.github/workflows/deskleaf-x4pro.yml`) publishes a GitHub
release for every push to `deskleaf-calendar`: tag `2.0.<run number>`, asset
`crosspoint-<tag>-x4pro.bin`. Builds with `DESKLEAF_CALENDAR` check this fork's
latest release in Settings → firmware update over Wi-Fi, not the upstream
releases. Install the first build with OTA support over USB or from the SD
card; older Deskleaf builds still ask upstream.

## Verify

- Host tests: `ARDUINOJSON_SRC=<ArduinoJson>/src ./test/deskleaf_calendar/run.sh`
- Firmware: `pio run -e x4pro`, or the `Deskleaf X4 Pro firmware` workflow
  on `deskleaf-*` branches (artifact `firmware-x4pro-deskleaf`).
- On device: bridge running, open Home → Calendar, long-press Confirm; serial
  log tag `DSK` shows `REQ sent` and `Sync: ...`. Select the Calendar sleep
  screen, sleep, and watch for `Calendar timer wake` about 2 minutes later.
