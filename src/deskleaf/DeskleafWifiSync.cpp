#include "DeskleafWifiSync.h"

#if DESKLEAF_CALENDAR

// clang-format off
// HttpDownloader.h pulls Arduino/SdFat, whose macros collide with lwip's
// ip4_addr.h unless seen first (see OtaUpdater.cpp).
#include "network/HttpDownloader.h"
#include <Logging.h>
#include <WiFi.h>

#include <cstdio>
// clang-format on

#include <BatteryMonitor.h>
#include <HalStorage.h>
#include <TrustedTime.h>
#include <esp_sntp.h>
#include <sys/time.h>

#include "DeskleafCalendar.h"
#include "DeskleafFeed.h"
#include "WifiCredentialStore.h"
#include "util/TaskWatchdog.h"

namespace deskleaf::wifisync {
namespace {
// The web file manager hides dot folders, so the file may also sit in the SD root.
constexpr const char* kConfigPaths[] = {"/deskleaf-feed.txt", "/.crosspoint/deskleaf-feed.txt"};
constexpr const char* kDefaultBase = "https://mcp.deskleaf.one";
constexpr unsigned long kJoinTimeoutMs = 8000;
constexpr int kMaxNetworks = 3;      // bounds the time spent when none is around
constexpr size_t kMaxBody = 512 * 1024;  // a few weeks are tens of KB
int g_lastHttp = 0;

// The visit leave() logs: started by the first join() with the radio off.
constexpr const char* kVisitLogPath = "/.crosspoint/deskleaf/wifi.hist";
constexpr size_t kMaxVisits = 400;
bool g_visitOpen = false;
bool g_visitJoined = false;
unsigned long g_visitStartMs = 0;
int64_t g_visitEpochMs = 0;
uint16_t g_visitMv = 0;
char g_visitPurpose[12] = "";

int64_t epochMs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return static_cast<int64_t>(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
}

void logVisit() {
  if (!g_visitOpen) return;
  g_visitOpen = false;
  if (g_visitEpochMs < 1700000000000LL) return;  // no clock, no useful time
  char line[80];
  snprintf(line, sizeof(line), "%lld %s %lu %u %s", static_cast<long long>(g_visitEpochMs),
           g_visitJoined ? "ok" : "fail", static_cast<unsigned long>(millis() - g_visitStartMs),
           static_cast<unsigned>(g_visitMv), g_visitPurpose);
  const std::string existing =
      Storage.exists(kVisitLogPath) ? std::string(Storage.readFile(kVisitLogPath).c_str()) : std::string();
  Storage.ensureDirectoryExists("/.crosspoint/deskleaf");
  Storage.writeFile(kVisitLogPath, String(appendHistoryLine(existing, line, kMaxVisits).c_str()));
}

std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return {};
  const size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

bool readConfig(std::string& token, std::string& base) {
  const char* path = nullptr;
  for (const char* candidate : kConfigPaths) {
    if (Storage.exists(candidate)) {
      path = candidate;
      break;
    }
  }
  if (!path) return false;
  const String raw = Storage.readFile(path);
  const std::string text(raw.c_str());
  const size_t nl = text.find('\n');
  token = trimmed(text.substr(0, nl));
  base = nl == std::string::npos ? std::string() : trimmed(text.substr(nl + 1));
  if (base.empty()) base = kDefaultBase;
  while (!base.empty() && base.back() == '/') base.pop_back();
  return !token.empty();
}

bool tryNetwork(const WifiCredential& cred, const AbortCheck shouldAbort) {
  LOG_INF("DSK", "Wi-Fi fallback: joining %s", cred.ssid.c_str());
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred.ssid.c_str(), cred.password.c_str());
  const unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < kJoinTimeoutMs) {
    if (shouldAbort && shouldAbort()) return false;
    resetTaskWatchdogIfSubscribed();
    delay(100);
  }
  if (WiFi.status() == WL_CONNECTED) return true;
  WiFi.disconnect();
  return false;
}
}  // namespace

bool configured() {
  std::string token, base;
  return readConfig(token, base);
}

static bool joinAny(AbortCheck shouldAbort);

bool join(const AbortCheck shouldAbort, const char* purpose) {
  if (WiFi.status() == WL_CONNECTED) return true;
  if (!g_visitOpen) {
    g_visitOpen = true;
    g_visitJoined = false;
    g_visitStartMs = millis();
    g_visitEpochMs = epochMs();
    g_visitMv = BatteryMonitor().readMillivolts();
    snprintf(g_visitPurpose, sizeof(g_visitPurpose), "%s", purpose ? purpose : "");
  }
  const bool joined = joinAny(shouldAbort);
  if (joined) {
    g_visitJoined = true;
    // Otherwise a Deskleaf visit gets the time only from the bridge; deep sleep drifts the clock.
    trustedtime::startSync();
  }
  return joined;
}

// Tries the saved networks, the last one first.
static bool joinAny(const AbortCheck shouldAbort) {
  WIFI_STORE.loadFromFile();
  const std::string last = WIFI_STORE.getLastConnectedSsid();
  int tried = 0;
  if (const auto cred = WIFI_STORE.findCredential(last)) {
    ++tried;
    if (tryNetwork(*cred, shouldAbort)) return true;
  }
  for (size_t i = 0; i < WIFI_STORE.getCredentialCount() && tried < kMaxNetworks; ++i) {
    const auto cred = WIFI_STORE.getCredentialAt(i);
    if (!cred || cred->ssid == last) continue;
    if (shouldAbort && shouldAbort()) return false;
    ++tried;
    if (tryNetwork(*cred, shouldAbort)) return true;
  }
  return false;
}

SyncStatus fetchWeeks(const std::string& monday, const int weeks, std::string& body, const std::string& have,
                      const std::string& ask, const AbortCheck shouldAbort) {
  std::string token, base;
  if (!readConfig(token, base)) return SyncStatus::BridgeNotFound;
  std::string url = base + "/display/sync?weeks=" + std::to_string(weeks);
  if (!monday.empty()) url += "&monday=" + monday;
  if (!have.empty()) url += "&have=" + have;
  if (!ask.empty()) url += "&" + ask;
  body.clear();
  bool tooLarge = false;
  bool aborted = false;
  const bool ok = HttpDownloader::fetchUrl(
      url,
      [&](const uint8_t* data, size_t len) {
        if (shouldAbort && shouldAbort()) {
          aborted = true;
          return false;
        }
        if (body.size() + len > kMaxBody) {
          tooLarge = true;
          return false;
        }
        body.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      "", "", {{"Authorization", "Bearer " + token}});
  g_lastHttp = HttpDownloader::lastStatus();
  if (aborted) return SyncStatus::Aborted;
  if (tooLarge) return SyncStatus::OutOfMemory;
  if (!ok) {
    LOG_ERR("DSK", "Wi-Fi fallback: fetch failed (HTTP %d)", HttpDownloader::lastStatus());
    return HttpDownloader::lastStatus() == 0 ? SyncStatus::ConnectFailed : SyncStatus::Timeout;
  }
  LOG_INF("DSK", "Wi-Fi sync: %u bytes", static_cast<unsigned>(body.size()));
  return body.empty() ? SyncStatus::Unchanged : SyncStatus::NewPayload;
}

int lastHttpStatus() { return g_lastHttp; }

int getText(const std::string& path, std::string& body, const size_t maxBytes, const AbortCheck shouldAbort) {
  body.clear();
  std::string token, base;
  if (!readConfig(token, base)) return 0;
  bool tooLarge = false;
  HttpDownloader::fetchUrl(
      base + path,
      [&](const uint8_t* data, size_t len) {
        if (shouldAbort && shouldAbort()) {
          tooLarge = true;  // reported like an oversized body: no answer
          return false;
        }
        if (body.size() + len > maxBytes) {
          tooLarge = true;
          return false;
        }
        body.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      "", "", {{"Authorization", "Bearer " + token}});
  if (tooLarge) return 0;
  return HttpDownloader::lastStatus();
}

int getFile(const std::string& path, const std::string& dest) {
  std::string token, base;
  if (!readConfig(token, base)) return 0;
  const auto result = HttpDownloader::downloadToFile(base + path, dest, nullptr, nullptr, "", "",
                                                     {{"Authorization", "Bearer " + token}});
  if (result == HttpDownloader::OK) return 200;
  Storage.remove(dest.c_str());
  const int status = HttpDownloader::lastStatus();
  return status == 200 ? 0 : status;  // 200 with a failed write is no answer either
}

namespace {
// readFileToString refuses empty files; an emptied checklist is still one.
bool isEmptyFile(const std::string& path) {
  HalFile file;
  if (!Storage.openFileForRead("DSK", path, file)) return false;
  return !file.isDirectory() && file.fileSize() == 0;
}
}  // namespace

std::vector<std::string> fetchInbox(const AbortCheck shouldAbort) {
  std::vector<std::string> saved;
  std::string token, base;
  if (!readConfig(token, base)) return saved;
  const std::vector<HttpDownloader::Header> auth = {{"Authorization", "Bearer " + token}};
  std::string listing;
  const int status = getText("/display/inbox", listing, 16 * 1024);
  if (status != 200) {
    LOG_ERR("DSK", "Inbox: list failed (HTTP %d)", status);
    return saved;
  }
  const auto entries = feed::parseInboxListing(listing);
  LOG_INF("DSK", "Inbox: %u waiting", static_cast<unsigned>(entries.size()));
  for (const feed::InboxEntry& entry : entries) {
    if (shouldAbort && shouldAbort()) break;
    const std::string dest = feed::inboxDestination(entry);
    const size_t slash = dest.rfind('/');
    if (slash > 0) Storage.ensureDirectoryExists(dest.substr(0, slash).c_str());
    // The id holds spaces and UTF-8 ("Heute · Sa 28 11 .md"): one encoded path segment.
    const std::string url = base + "/display/inbox/" + feed::percentEncodeSegment(entry.id);
    if (HttpDownloader::downloadToFile(url, dest, nullptr, nullptr, "", "", auth) != HttpDownloader::OK) {
      LOG_ERR("DSK", "Inbox: download of %s failed (HTTP %d)", entry.name.c_str(), HttpDownloader::lastStatus());
      continue;  // not checked off: stays on the server for the next time
    }
    if (entry.kind == "list") {
      // Merged into the checklist, so ticks there survive a resend.
      const std::string target = feed::checklistPath(entry);
      std::string existing;
      if (Storage.exists(target.c_str()) && !Storage.readFileToString("DSK", target, 64 * 1024, existing) &&
          !isEmptyFile(target)) {
        LOG_ERR("DSK", "Inbox: list %s not readable, kept on the server", entry.name.c_str());
        Storage.remove(dest.c_str());
        continue;  // a failed read must not wipe the ticks
      }
      const std::string incoming = Storage.readFile(dest.c_str()).c_str();
      Storage.ensureDirectoryExists("/Checklisten");
      const bool written = Storage.writeFile(target.c_str(), String(feed::mergeChecklist(existing, incoming).c_str()));
      Storage.remove(dest.c_str());
      if (!written) {
        LOG_ERR("DSK", "Inbox: list %s not written", entry.name.c_str());
        continue;
      }
    }
    // Checked off only once the file is on the card.
    std::string ack;
    const int done = getText("/display/inbox/" + feed::percentEncodeSegment(entry.id) + "/done", ack, 64);
    if (done != 200) LOG_ERR("DSK", "Inbox: check-off of %s failed (HTTP %d)", entry.name.c_str(), done);
    LOG_INF("DSK", "Inbox: %s -> %s", entry.name.c_str(), dest.c_str());
    saved.push_back(entry.name);
  }
  return saved;
}

void leave() {
  // Give the clock sync started in join() a short moment, then stop it, so the
  // next visit asks again instead of waiting for lwIP's hourly poll.
  // The status reads COMPLETED once per sync, so a sync that already landed ends the wait.
  if (esp_sntp_enabled()) {
    const unsigned long deadline = millis() + 1500;
    while (WiFi.status() == WL_CONNECTED && sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED &&
           static_cast<long>(deadline - millis()) > 0) {
      resetTaskWatchdogIfSubscribed();
      delay(100);
    }
    esp_sntp_stop();
  }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  logVisit();
}

}  // namespace deskleaf::wifisync

#endif  // DESKLEAF_CALENDAR
