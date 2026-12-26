#pragma once
// A photo for free days, fetched over Wi-Fi from the Deskleaf worker
// (GET /display/art) once a day and kept on the SD card. The calendar shows it
// below the all-day boxes of today when today has no timed events and has
// all-day boxes or is a holiday (feed::artShown); otherwise the built-in motif
// (FreeDayArt.h).
#include <string>

#include "DeskleafBle.h"
#include "DeskleafFeed.h"

class GfxRenderer;

namespace deskleaf::dayphoto {

// Asked size: the screen's width and taller than any free area, cropped when drawn.
constexpr int kWidth = 480;
constexpr int kHeight = 640;

// Worth a try during a Wi-Fi visit (feed::artVisitDue): no picture for
// `today`, the worker has not said it has none today, and no try in the last
// 3 hours. A sync the user started waits only 10 minutes and ignores the
// settled day.
bool due(const std::string& today, bool userAsked);

// Counts a try. Call before joining Wi-Fi, so no network in range counts too.
void noteAttempt();

// With Wi-Fi up: fetches today's picture and its credit and replaces the stored
// ones. True when a new picture was stored.
bool fetchOverWifi(const std::string& today, AbortCheck shouldAbort);

// Draws today's stored picture into the box (centred, cropped, never scaled)
// when feed::artShown allows it, and gives its credit. Returns the drawn part;
// w = h = 0 when nothing was drawn.
feed::ArtCrop drawForToday(const GfxRenderer& r, const std::string& today, bool hasBars, int x, int y, int w, int h,
                           std::string& credit);

}  // namespace deskleaf::dayphoto
