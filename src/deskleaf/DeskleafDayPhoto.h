#pragma once
// A photo for free days, announced by the worker's /display/sync answer (A
// frame), downloaded from GET /display/art and kept on the SD card. The calendar shows it
// below the all-day boxes of today when today has no timed events and has
// all-day boxes or is a holiday (feed::artShown); otherwise the built-in motif
// (FreeDayArt.h).
#include <string>

#include "DeskleafFeed.h"

class GfxRenderer;

namespace deskleaf::dayphoto {

// Asked size: the screen's width and taller than any free area, cropped when drawn.
constexpr int kWidth = 480;
constexpr int kHeight = 640;

// Date of the stored picture ("" without one), for the sync request: the
// worker announces a picture (A frame) only when it is newer.
std::string storedDate();

// With Wi-Fi up, for an A frame ("<date>\t<occasion>\t<credit>"): downloads
// the picture and stores it with that line. "<date>\t-\t-" (none today) is
// stored without a picture, so the device stops asking for the day. True when
// a new picture was stored.
bool storeFromSync(const std::string& today, const std::string& infoLine);

// Draws today's stored picture into the box (centred, cropped, never scaled)
// when feed::artShown allows it, and gives its credit. Returns the drawn part;
// w = h = 0 when nothing was drawn.
feed::ArtCrop drawForToday(const GfxRenderer& r, const std::string& today, bool hasBars, int x, int y, int w, int h,
                           std::string& credit);

}  // namespace deskleaf::dayphoto
