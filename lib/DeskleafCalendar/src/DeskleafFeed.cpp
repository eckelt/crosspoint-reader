#include "DeskleafFeed.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace deskleaf::feed {
namespace {

std::vector<std::string> splitTabs(const std::string& line, size_t maxFields) {
  std::vector<std::string> fields;
  size_t start = 0;
  while (fields.size() + 1 < maxFields) {
    const size_t tab = line.find('\t', start);
    if (tab == std::string::npos) break;
    fields.push_back(line.substr(start, tab - start));
    start = tab + 1;
  }
  fields.push_back(line.substr(start));  // the last field keeps any further tabs
  return fields;
}

template <typename Fn>
void forEachLine(const std::string& text, Fn fn) {
  size_t pos = 0;
  while (pos < text.size()) {
    const size_t nl = text.find('\n', pos);
    std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    pos = nl == std::string::npos ? text.size() : nl + 1;
    fn(line);
  }
}

bool isIsoDate(const std::string& s) {
  if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
  for (size_t i : {0u, 1u, 2u, 3u, 5u, 6u, 8u, 9u}) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

bool isTodoId(const std::string& id) {
  if (id.size() != 6) return false;
  return std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); });
}

}  // namespace

std::vector<InboxEntry> parseInboxListing(const std::string& text) {
  std::vector<InboxEntry> out;
  forEachLine(text, [&](const std::string& line) {
    const auto f = splitTabs(line, 4);
    if (f.size() != 4 || f[0].empty() || f[1].empty() || f[3].empty()) return;
    char* end = nullptr;
    const unsigned long bytes = std::strtoul(f[2].c_str(), &end, 10);
    if (end == f[2].c_str() || *end != '\0') return;
    out.push_back({f[0], f[1], static_cast<size_t>(bytes), f[3]});
  });
  return out;
}

std::string percentEncodeSegment(const std::string& segment) {
  std::string out;
  for (const unsigned char c : segment) {
    const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                            c == '.' || c == '_' || c == '~';
    if (unreserved) {
      out += static_cast<char>(c);
    } else {
      char hex[4];
      std::snprintf(hex, sizeof(hex), "%%%02X", c);
      out += hex;
    }
  }
  return out;
}

std::string sdSafeName(const std::string& name) {
  std::string out;
  for (const unsigned char c : name) {
    if (c < 0x20 || c == 0x7f) continue;
    out += (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
               ? '-'
               : static_cast<char>(c);
  }
  while (!out.empty() && (out[0] == '.' || out[0] == ' ')) out.erase(0, 1);
  return out.empty() ? std::string("datei") : out;
}

std::string inboxDestination(const InboxEntry& e) {
  if (e.kind == "sleep") return "/sleep.bmp";
  if (e.kind == "note") return "/Spick/" + sdSafeName(e.id);
  if (e.kind == "book") return "/Books/" + sdSafeName(e.name);
  if (e.kind == "list") return "/.crosspoint/deskleaf/list-in.txt";
  return "/Inbox/" + sdSafeName(e.name);
}

std::string checklistPath(const InboxEntry& e) {
  std::string name = e.name;
  if (name.size() > 5 && name.compare(name.size() - 5, 5, ".list") == 0) name.resize(name.size() - 5);
  name = sdSafeName(name);
  if (name.empty() || name[0] == '.') name = "Liste";
  return "/Checklisten/" + name + ".txt";
}

namespace {
std::string trimmed(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return {};
  return s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

// The item's text without "- ", "* " or a "[ ]"/"[x]" box.
std::string itemText(const std::string& line) {
  std::string t = trimmed(line);
  if (t.rfind("- ", 0) == 0 || t.rfind("* ", 0) == 0) t = trimmed(t.substr(2));
  if (t.size() >= 3 && t[0] == '[' && t[2] == ']' && (t[1] == ' ' || t[1] == 'x' || t[1] == 'X')) {
    t = trimmed(t.substr(3));
  }
  return t;
}

std::string foldCase(std::string s) {
  for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s;
}
}  // namespace

std::string mergeChecklist(const std::string& existing, const std::string& incoming) {
  std::vector<std::string> seen;
  forEachLine(existing, [&](const std::string& line) {
    const std::string t = itemText(line);
    if (!t.empty()) seen.push_back(foldCase(t));
  });
  std::string out = existing;
  if (!out.empty() && out.back() != '\n') out += '\n';
  forEachLine(incoming, [&](const std::string& line) {
    const std::string t = itemText(line);
    if (t.empty() || t[0] == '#') return;  // a heading is no item
    const std::string key = foldCase(t);
    if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
    seen.push_back(key);
    out += "- [ ] " + t + "\n";
  });
  return out;
}

bool parseTodos(const std::string& text, TodoList& out) {
  out = TodoList{};
  bool header = false;
  bool ok = false;
  forEachLine(text, [&](const std::string& line) {
    if (!header) {
      header = true;
      if (line.size() < 11 || line[0] != '#') return;
      const auto f = splitTabs(line.substr(1), 2);
      if (!isIsoDate(f[0])) return;
      out.date = f[0];
      ok = true;
      return;
    }
    if (!ok) return;
    const auto f = splitTabs(line, 5);
    if (f.size() != 5 || !isTodoId(f[0]) || (f[1] != "open" && f[1] != "done")) return;
    if (!f[2].empty() && !isIsoDate(f[2])) return;
    TodoItem item;
    item.id = f[0];
    item.done = f[1] == "done";
    item.due = f[2];
    if (f[3] == "overdue") {
      item.bucket = TodoBucket::Overdue;
    } else if (f[3] == "today") {
      item.bucket = TodoBucket::Today;
    } else if (f[3] == "this_week") {
      item.bucket = TodoBucket::ThisWeek;
    } else {
      return;
    }
    item.text = f[4];
    out.items.push_back(std::move(item));
  });
  return ok;
}

std::vector<TodoChange> parseQueue(const std::string& text) {
  std::vector<TodoChange> out;
  forEachLine(text, [&](const std::string& line) {
    const auto f = splitTabs(line, 2);
    if (f.size() != 2 || !isTodoId(f[0]) || (f[1] != "done" && f[1] != "open")) return;
    out.push_back({f[0], f[1] == "done"});
  });
  return out;
}

std::string serializeQueue(const std::vector<TodoChange>& queue) {
  std::string out;
  for (const TodoChange& c : queue) out += c.id + (c.done ? "\tdone\n" : "\topen\n");
  return out;
}

bool toggleTodo(TodoList& list, std::vector<TodoChange>& queue, const std::string& id) {
  auto item = std::find_if(list.items.begin(), list.items.end(), [&](const TodoItem& i) { return i.id == id; });
  if (item == list.items.end()) return false;
  item->done = !item->done;
  auto pending = std::find_if(queue.begin(), queue.end(), [&](const TodoChange& c) { return c.id == id; });
  if (pending != queue.end()) {
    queue.erase(pending);  // back to what the server has: nothing to send
  } else {
    queue.push_back({id, item->done});
  }
  return true;
}

void applyQueue(TodoList& list, std::vector<TodoChange>& queue) {
  queue.erase(std::remove_if(queue.begin(), queue.end(),
                             [&](const TodoChange& c) {
                               auto item = std::find_if(list.items.begin(), list.items.end(),
                                                        [&](const TodoItem& i) { return i.id == c.id; });
                               if (item == list.items.end()) return true;
                               item->done = c.done;
                               return false;
                             }),
              queue.end());
}

void settleChange(std::vector<TodoChange>& queue, const TodoChange& change, const bool sent) {
  auto entry = std::find_if(queue.begin(), queue.end(), [&](const TodoChange& c) { return c.id == change.id; });
  if (entry != queue.end()) {
    // Same state: this is the change that went out. Other state: a newer tap, still to send.
    if (entry->done == change.done) queue.erase(entry);
    return;
  }
  if (sent) queue.push_back({change.id, !change.done});
}

bool todoVisitDue(const bool tapsWaiting, const bool listIsToday, const int64_t lastAttempt, const int64_t now) {
  if (!tapsWaiting && listIsToday) return false;
  constexpr int64_t kRetryWithTaps = 15 * 60;
  constexpr int64_t kRetryStaleList = 3 * 3600;
  return now - lastAttempt >= (tapsWaiting ? kRetryWithTaps : kRetryStaleList);
}

SendOutcome classifySend(const int httpStatus, const std::string& body, const TodoChange& change) {
  if (httpStatus == 200) {
    const std::string expected = change.id + (change.done ? "\tdone" : "\topen");
    return body.rfind(expected, 0) == 0 ? SendOutcome::Sent : SendOutcome::Stale;
  }
  if (httpStatus == 404 && body.rfind("not_on_todays_list", 0) == 0) return SendOutcome::Stale;
  if (httpStatus == 409) return SendOutcome::Stale;
  return SendOutcome::Stop;
}

std::string todoActionPath(const TodoChange& change) {
  return "/display/todos/" + percentEncodeSegment(change.id) + (change.done ? "/done" : "/undo");
}

std::string shortGermanDate(const std::string& iso) {
  if (!isIsoDate(iso)) return {};
  return iso.substr(8, 2) + "." + iso.substr(5, 2) + ".";
}

bool parseArtInfo(const std::string& text, ArtInfo& out) {
  std::string line = text;
  if (!line.empty() && line.back() == '\n') line.pop_back();
  if (line.find('\n') != std::string::npos) return false;
  const size_t a = line.find('\t');
  const size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
  if (b == std::string::npos || line.find('\t', b + 1) != std::string::npos) return false;
  ArtInfo info{line.substr(0, a), line.substr(a + 1, b - a - 1), line.substr(b + 1)};
  if (!isIsoDate(info.date) || info.credit.empty()) return false;
  out = info;
  return true;
}

bool artFestive(const std::string& occasion) {
  return occasion == "weihnachten" || occasion == "silvester" || occasion == "ostern";
}

bool artShown(const bool isToday, const bool hasBars, const std::string& occasion) {
  return isToday && (hasBars || artFestive(occasion));
}

std::string easterSunday(const int year) {
  const int a = year % 19, b = year / 100, c = year % 100;
  const int d = b / 4, e = b % 4, f = (b + 8) / 25, g = (b - f + 1) / 3;
  const int h = (19 * a + b - d - g + 15) % 30, i = c / 4, k = c % 4;
  const int l = (32 + 2 * e + 2 * i - h - k) % 7, m = (a + 11 * h + 22 * l) / 451;
  const int month = (h + l - 7 * m + 114) / 31, day = (h + l - 7 * m + 114) % 31 + 1;
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month, day);
  return buf;
}

bool artWorthFetching(const bool hasBars, const std::string& isoDate) {
  if (hasBars) return true;
  if (!isIsoDate(isoDate)) return false;
  const std::string md = isoDate.substr(5);
  if ((md >= "12-24" && md <= "12-26") || md == "12-31" || md == "01-01") return true;
  // Good Friday (-2) to Easter Monday (+1), all within March/April.
  const std::string easter = easterSunday(std::atoi(isoDate.c_str()));
  const int em = std::atoi(easter.c_str() + 5), ed = std::atoi(easter.c_str() + 8);
  const int m = std::atoi(md.c_str()), dd = std::atoi(md.c_str() + 3);
  const auto dayOfYear = [](int month, int day) { return (month == 3 ? 0 : 31) + day; };  // March/April only
  if (m != 3 && m != 4) return false;
  const int diff = dayOfYear(m, dd) - dayOfYear(em, ed);
  return diff >= -2 && diff <= 1;
}

bool artVisitDue(const std::string& storedDate, const std::string& settledDate, const std::string& today,
                 const int64_t lastAttempt, const int64_t now, const bool userAsked) {
  constexpr int64_t kRetry = 3 * 3600;
  constexpr int64_t kUserRetry = 10 * 60;
  if (storedDate == today) return false;
  // A try "in the future" means the clock was set back since (SNTP, bridge).
  const int64_t wait = userAsked ? kUserRetry : kRetry;
  const bool waited = now < lastAttempt || now - lastAttempt >= wait;
  return waited && (userAsked || settledDate != today);
}

ArtCrop artCrop(const int imgW, const int imgH, const int areaW, const int areaH) {
  ArtCrop c;
  if (imgW <= 0 || imgH <= 0 || areaW <= 0 || areaH <= 0) return c;
  c.w = std::min(imgW, areaW);
  c.h = std::min(imgH, areaH);
  c.srcX = (imgW - c.w) / 2;
  c.srcY = (imgH - c.h) / 2;
  return c;
}

}  // namespace deskleaf::feed
