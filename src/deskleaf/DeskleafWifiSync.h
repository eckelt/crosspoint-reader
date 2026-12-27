#pragma once
// Wi-Fi for the calendar sync: join a saved network and ask the Deskleaf
// worker's GET /display/sync for the week frames and everything else new.
// Needs deskleaf-feed.txt in the SD root (or in /.crosspoint):
// the feed token on the first line, optionally the worker's base URL on the
// second (default https://mcp.deskleaf.one).
#include <string>
#include <vector>

#include "DeskleafBle.h"

namespace deskleaf::wifisync {

// The config file exists and holds a token.
bool configured();

// Joins the last network first, then the other saved ones, each for a few
// seconds. True once connected; the caller ends with leave(). Each visit, joined
// or not, is logged by leave() in wifi.hist with its `purpose` (a short word),
// to measure what Wi-Fi costs the battery.
bool join(AbortCheck shouldAbort, const char* purpose = "sync");

// The worker's /display/sync answer into `body`: week frames for `weeks` weeks
// from `monday` ("YYYY-MM-DD"; "" = this week), then the extra frames that
// `ask` (more query parameters, "k=..&t=..") asks for. With `have` (the stored
// hashes, "HASH8,HASH8,..." one per week) only the weeks that differ come
// back. Unchanged when the answer is empty, else NewPayload; otherwise why not.
SyncStatus fetchWeeks(const std::string& monday, int weeks, std::string& body, const std::string& have = "",
                      const std::string& ask = "", AbortCheck shouldAbort = nullptr);

// HTTP status of the last fetchWeeks(), 0 when the worker never answered.
int lastHttpStatus();

// GET <base><path> with the feed token; the body (at most maxBytes) into `body`.
// Returns the HTTP status, 0 when there was no answer or the body was too large.
// An abort ends the download between chunks (status 0).
int getText(const std::string& path, std::string& body, size_t maxBytes, AbortCheck shouldAbort = nullptr);

// GET <base><path> with the feed token, streamed to `dest` on the SD card.
// Returns the HTTP status, 0 when there was no answer; on failure no file is left.
int getFile(const std::string& path, const std::string& dest);

// Files waiting in the worker's display inbox (GET /display/inbox), saved to the
// SD card and checked off: a .bmp becomes /sleep.bmp, books go to /Books, notes
// to /Spick (named by their inbox id, so they sort by arrival), lists merged
// into /Checklisten, the rest to /Inbox. Returns the names saved, in arrival
// order. Needs Wi-Fi up; an abort ends it between files.
std::vector<std::string> fetchInbox(AbortCheck shouldAbort = nullptr);

// Disconnects and switches the radio off, and logs the visit:
// "<epoch ms> <ok|fail> <ms with the radio on> <mV at join> <purpose>" per line
// in /.crosspoint/deskleaf/wifi.hist (the last 400 visits).
void leave();

}  // namespace deskleaf::wifisync
