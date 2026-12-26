#include "DeskleafDayPhoto.h"

#if DESKLEAF_CALENDAR

#include <Arduino.h>
#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <memory>
#include <mutex>
#include <new>

#include "DeskleafWifiSync.h"

namespace deskleaf::dayphoto {
namespace {
constexpr const char* kDir = "/.crosspoint/deskleaf";
constexpr const char* kBmpPath = "/.crosspoint/deskleaf/dayphoto.bmp";
constexpr const char* kTmpPath = "/.crosspoint/deskleaf/dayphoto.tmp";
constexpr const char* kInfoPath = "/.crosspoint/deskleaf/dayphoto.txt";  // the worker's info line
// "<epoch of the last try>\n<day the worker had no picture for>"
constexpr const char* kStampPath = "/.crosspoint/deskleaf/dayphoto-stamp.txt";

// The sync task replaces the files while the calendar may draw them.
std::mutex g_files;

struct Stamp {
  int64_t at = 0;
  std::string settled;
};

Stamp readStamp() {
  Stamp s;
  if (!Storage.exists(kStampPath)) return s;
  const std::string text = Storage.readFile(kStampPath).c_str();
  s.at = std::atoll(text.c_str());
  const size_t nl = text.find('\n');
  if (nl != std::string::npos) s.settled = text.substr(nl + 1);
  return s;
}

void writeStamp(const Stamp& s) {
  Storage.ensureDirectoryExists(kDir);
  Storage.writeFile(kStampPath, String((std::to_string(s.at) + "\n" + s.settled).c_str()));
}

bool readInfo(feed::ArtInfo& out) {
  if (!Storage.exists(kInfoPath)) return false;
  return feed::parseArtInfo(std::string(Storage.readFile(kInfoPath).c_str()), out);
}

// A 1-bit picture of the asked size, as the drawing below expects.
bool validBmp(const char* path) {
  HalFile file;
  if (!Storage.openFileForRead("DSK", path, file)) return false;
  Bitmap bmp(file);
  return bmp.parseHeaders() == BmpReaderError::Ok && bmp.is1Bit() && bmp.getWidth() == kWidth &&
         bmp.getHeight() == kHeight;
}

// The worker has no picture for today (404 no_art): no more visits today.
void settle(const std::string& today) {
  Stamp s = readStamp();
  s.settled = today;
  writeStamp(s);
}
}  // namespace

bool due(const std::string& today, const bool userAsked) {
  feed::ArtInfo info;
  const std::string stored = readInfo(info) ? info.date : std::string();
  if (userAsked) return stored != today;
  const Stamp s = readStamp();
  return feed::artVisitDue(stored, s.settled, today, s.at, static_cast<int64_t>(time(nullptr)));
}

void noteAttempt() {
  Stamp s = readStamp();
  s.at = static_cast<int64_t>(time(nullptr));
  writeStamp(s);
}

bool fetchOverWifi(const std::string& today, const AbortCheck shouldAbort) {
  if (shouldAbort && shouldAbort()) return false;
  Storage.ensureDirectoryExists(kDir);
  // The picture first, then its info with the same parameters: the worker makes
  // both in one go, so the credit belongs to this picture.
  char query[48];
  std::snprintf(query, sizeof(query), "?w=%d&h=%d&bits=1", kWidth, kHeight);
  const int got = wifisync::getFile(std::string("/display/art") + query, kTmpPath);
  if (got == 404) {
    LOG_INF("DSK", "Day photo: none today");
    settle(today);
    return false;
  }
  if (got != 200 || !validBmp(kTmpPath)) {
    LOG_ERR("DSK", "Day photo: download failed (HTTP %d)", got);
    Storage.remove(kTmpPath);
    return false;
  }
  std::string line;
  const int status = wifisync::getText(std::string("/display/art/info") + query, line, 512, shouldAbort);
  feed::ArtInfo info;
  if (status != 200 || !feed::parseArtInfo(line, info) || info.date != today) {
    LOG_ERR("DSK", "Day photo: no info for %s (HTTP %d)", today.c_str(), status);
    Storage.remove(kTmpPath);
    return false;
  }
  std::lock_guard<std::mutex> lock(g_files);
  // The info goes last: a picture without today's info is not shown.
  Storage.remove(kInfoPath);
  Storage.remove(kBmpPath);
  if (!Storage.rename(kTmpPath, kBmpPath) || !Storage.writeFile(kInfoPath, String(line.c_str()))) {
    LOG_ERR("DSK", "Day photo: not stored");
    Storage.remove(kTmpPath);
    return false;
  }
  LOG_INF("DSK", "Day photo: %s, %s", info.occasion.c_str(), info.credit.c_str());
  return true;
}

feed::ArtCrop drawForToday(const GfxRenderer& r, const std::string& today, const bool hasBars, const int x,
                           const int y, const int w, const int h, std::string& credit) {
  std::lock_guard<std::mutex> lock(g_files);
  feed::ArtInfo info;
  if (!readInfo(info) || info.date != today || !feed::artShown(true, hasBars, info.occasion)) return {};
  HalFile file;
  if (!Storage.openFileForRead("DSK", kBmpPath, file)) return {};
  Bitmap bmp(file);
  if (bmp.parseHeaders() != BmpReaderError::Ok || !bmp.is1Bit()) return {};
  const feed::ArtCrop c = feed::artCrop(bmp.getWidth(), bmp.getHeight(), w, h);
  if (c.w == 0 || c.h == 0) return {};
  // One row of luminance plus the file's packed row: about 540 bytes for the draw.
  const size_t rowBytes = static_cast<size_t>(bmp.getRowBytes());
  std::unique_ptr<uint8_t[]> buf(new (std::nothrow) uint8_t[static_cast<size_t>(bmp.getWidth()) + rowBytes]);
  if (!buf) {
    LOG_ERR("DSK", "OOM: day photo row");
    return {};
  }
  uint8_t* gray = buf.get();
  uint8_t* raw = buf.get() + bmp.getWidth();
  const int x0 = x + (w - c.w) / 2;
  for (int dy = 0; dy < c.h; ++dy) {
    if (bmp.readRowGray(c.srcY + dy, gray, raw) != BmpReaderError::Ok) {
      LOG_ERR("DSK", "Day photo: row %d unreadable", c.srcY + dy);
      return {};
    }
    for (int dx = 0; dx < c.w; ++dx) {
      if (gray[c.srcX + dx] < 128) r.drawPixel(x0 + dx, y + dy, true);
    }
  }
  credit = info.credit;
  return c;
}

}  // namespace deskleaf::dayphoto

#endif  // DESKLEAF_CALENDAR
