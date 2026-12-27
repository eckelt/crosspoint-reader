#pragma once
// The Brain's notes for the calendar's detail view, a K frame of the worker's
// /display/sync answer (JSON of /display/knowledge, over Wi-Fi or relayed by
// the bridge), kept on the SD card in /.crosspoint/deskleaf/hirn: one file per
// event and per linked note.
// Formats: lib/DeskleafCalendar/include/DeskleafKnowledge.h.
#include <string>

#include "DeskleafBle.h"
#include "DeskleafCalendar.h"
#include "DeskleafKnowledge.h"

namespace deskleaf::hirn {

// A K frame: replaces the stored notes. False when it does not parse or a
// write failed.
bool storeJson(const char* json, size_t len, AbortCheck shouldAbort);

// The hash of the stored notes ("-" when there are none): the worker sends a
// K frame only when its notes differ.
std::string storedHash();

// The termin note of an event; false when the Brain has none.
bool forEvent(const CalEvent& event, knowledge::Entry& out);

// A linked note by its name; false when it was not fetched.
bool note(const std::string& name, knowledge::Entry& out);

}  // namespace deskleaf::hirn
