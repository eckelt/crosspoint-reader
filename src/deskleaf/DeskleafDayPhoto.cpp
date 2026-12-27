#include "DeskleafDayPhoto.h"

#if DESKLEAF_CALENDAR

#include <Arduino.h>
#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>

#include <cstdio>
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

// The sync task replaces the files while the calendar may draw them.
std::mutex g_files;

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
}  // namespace

std::string storedDate() {
  std::lock_guard<std::mutex> lock(g_files);
  feed::ArtInfo info;
  return readInfo(info) ? info.date : std::string();
}

bool storeFromSync(const std::string& today, const std::string& infoLine) {
  feed::ArtInfo info;
  if (!feed::parseArtInfo(infoLine, info) || info.date != today) {
    LOG_ERR("DSK", "Day photo: announced for another day or malformed");
    return false;
  }
  Storage.ensureDirectoryExists(kDir);
  if (info.occasion == "-") {
    std::lock_guard<std::mutex> lock(g_files);
    Storage.remove(kBmpPath);
    Storage.writeFile(kInfoPath, String((infoLine + "\n").c_str()));
    LOG_INF("DSK", "Day photo: none today");
    return false;
  }
  char path[64];
  std::snprintf(path, sizeof(path), "/display/art?w=%d&h=%d&bits=1", kWidth, kHeight);
  const int got = wifisync::getFile(path, kTmpPath);
  if (got != 200 || !validBmp(kTmpPath)) {
    LOG_ERR("DSK", "Day photo: download failed (HTTP %d)", got);
    Storage.remove(kTmpPath);
    return false;
  }
  std::lock_guard<std::mutex> lock(g_files);
  // The info goes last: a picture without today's info is not shown.
  Storage.remove(kInfoPath);
  Storage.remove(kBmpPath);
  if (!Storage.rename(kTmpPath, kBmpPath) || !Storage.writeFile(kInfoPath, String((infoLine + "\n").c_str()))) {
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
  if (!readInfo(info) || info.date != today || info.occasion == "-" || !feed::artShown(true, hasBars, info.occasion)) {
    return {};
  }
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
