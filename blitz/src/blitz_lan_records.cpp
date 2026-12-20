// blitz - ReXGlue Recompiled Project
// LAN play records; see blitz_lan_records.h.

#include "blitz_lan_records.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include <rex/logging/log_category.h>
#include <rex/path_settings.h>

namespace blitz::lan_records {
namespace {

constexpr int64_t kStartRating = 1500, kRatingStep = 32;

struct ViewData {
  int64_t period = 0;  // week or month the values belong to (0 for the overall view)
  std::map<uint32_t, Value> values;
};
struct H2H {
  uint32_t wins = 0, losses = 0, ties = 0;
  int64_t pointsFor = 0, pointsAgainst = 0, last = 0;
};
constexpr size_t kHistoryLimit = 100;
struct Store {
  std::map<uint64_t, std::vector<Match>> history;  // newest first
  bool loaded = false;
  std::map<uint64_t, std::string> names;
  std::map<uint64_t, std::map<uint32_t, ViewData>> views;  // xuid -> view -> values
  std::map<uint64_t, int64_t> ratings;                     // LAN rating, when the game writes none
  std::map<uint64_t, std::map<uint64_t, H2H>> h2h;         // local -> opponent -> record
};

std::mutex g_mutex;
Store g_store;

std::string g_fileName = "lan-records.txt";  // set before the first load
std::filesystem::path FilePath() { return std::filesystem::path(REX_PATHS().user_root.Get()) / g_fileName; }

int64_t Period(uint32_t view) {
  const std::time_t now = std::time(nullptr);
  if (view == kViewWeekly) return (int64_t(now) / 86400 - 4) / 7;  // weeks from Monday 5 Jan 1970
  if (view == kViewMonthly) {
    std::tm tm{};
    localtime_s(&tm, &now);
    return int64_t(tm.tm_year + 1900) * 12 + tm.tm_mon;
  }
  return 0;
}

void Load() {
  if (g_store.loaded) return;
  g_store.loaded = true;
  std::ifstream in(FilePath());
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream s(line);
    std::string kind;
    s >> kind;
    uint64_t a = 0, b = 0;
    if (kind == "name") {
      s >> std::hex >> a;
      std::string name;
      std::getline(s >> std::ws, name);
      if (a) g_store.names[a] = name.substr(0, 31);
    } else if (kind == "view") {
      uint32_t view = 0; int64_t period = 0;
      s >> std::hex >> a >> std::dec >> view >> period;
      if (s) g_store.views[a][view].period = period;
    } else if (kind == "stat") {
      uint32_t view = 0, prop = 0, type = 0; uint64_t bits = 0;
      s >> std::hex >> a >> std::dec >> view >> std::hex >> prop >> std::dec >> type >> std::hex >> bits;
      if (s) g_store.views[a][view].values[prop] = Value{uint8_t(type), bits};
    } else if (kind == "rating") {
      int64_t r = 0;
      s >> std::hex >> a >> std::dec >> r;
      if (s) g_store.ratings[a] = r;
    } else if (kind == "match") {
      Match m{};
      s >> std::hex >> a >> m.opponent >> std::dec >> m.when >> m.scored >> m.allowed >> m.result >> m.bonus;
      if (s && a && m.opponent && m.when > 0 && m.result >= -1 && m.result <= 1 &&
          m.bonus <= 6 && g_store.history[a].size() < kHistoryLimit)
        g_store.history[a].push_back(m);
    } else if (kind == "h2h") {
      H2H h;
      s >> std::hex >> a >> b >> std::dec >> h.wins >> h.losses >> h.ties >> h.pointsFor >> h.pointsAgainst >> h.last;
      if (s) g_store.h2h[a][b] = h;
    }
  }
}

void Save() {
  const auto path = FilePath();
  auto tmp = path;  // wide path: any install folder name
  tmp += ".new";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) return;
    out << "# Blitz: The League II LAN play records (leaderboards, opponents, head to head)\n";
    char t[160];
    for (auto& [x, n] : g_store.names) {
      std::snprintf(t, sizeof t, "name %016llx ", (unsigned long long)x);
      out << t << n << "\n";
    }
    for (auto& [x, views] : g_store.views)
      for (auto& [view, d] : views) {
        std::snprintf(t, sizeof t, "view %016llx %u %lld\n", (unsigned long long)x, view, (long long)d.period);
        out << t;
        for (auto& [prop, v] : d.values) {
          std::snprintf(t, sizeof t, "stat %016llx %u %08x %u %016llx\n", (unsigned long long)x, view, prop,
                        unsigned(v.type), (unsigned long long)v.bits);
          out << t;
        }
      }
    for (auto& [x, r] : g_store.ratings) {
      std::snprintf(t, sizeof t, "rating %016llx %lld\n", (unsigned long long)x, (long long)r);
      out << t;
    }
    for (const auto& [player, matches] : g_store.history)
      for (const auto& m : matches)
        out << "match " << std::hex << player << ' ' << m.opponent << std::dec << ' ' << m.when
            << ' ' << m.scored << ' ' << m.allowed << ' ' << m.result << ' ' << m.bonus << '\n';
    for (auto& [l, opps] : g_store.h2h)
      for (auto& [o, h] : opps) {
        std::snprintf(t, sizeof t, "h2h %016llx %016llx %u %u %u %lld %lld %lld\n", (unsigned long long)l,
                      (unsigned long long)o, h.wins, h.losses, h.ties, (long long)h.pointsFor,
                      (long long)h.pointsAgainst, (long long)h.last);
        out << t;
      }
    out.close();
    if (!out) {
      REXLOG_WARN("blitz lan: failed to write records, keeping previous file");
      return;
    }
  }
  std::error_code ec;
  std::filesystem::rename(tmp, path, ec);
  if (ec) REXLOG_WARN("blitz lan: could not save the records: {}", ec.message());
}

// The view's values for the current week or month; null once it has started over.
const ViewData* Current(uint64_t xuid, uint32_t view) {
  auto p = g_store.views.find(xuid);
  if (p == g_store.views.end()) return nullptr;
  auto v = p->second.find(view);
  if (v == p->second.end() || v->second.period != Period(view)) return nullptr;
  return &v->second;
}

int64_t RatingLocked(uint64_t xuid, uint32_t view) {
  if (const ViewData* d = Current(xuid, view)) {
    auto r = d->values.find(kPropRating);
    if (r != d->values.end() && r->second.AsInt() != 0) return r->second.AsInt();
  }
  auto r = g_store.ratings.find(xuid);
  return r == g_store.ratings.end() ? kStartRating : r->second;
}

}  // namespace

void SetFileName(const std::string& name) {
  std::lock_guard lock(g_mutex);
  if (!g_store.loaded) g_fileName = name;
}

int64_t Value::AsInt() const {
  switch (type) {
    case 1: return int32_t(uint32_t(bits));
    case 3: { double d; std::memcpy(&d, &bits, 8); return int64_t(std::llround(d)); }
    case 5: { float f; const uint32_t b = uint32_t(bits); std::memcpy(&f, &b, 4); return int64_t(std::lround(f)); }
    default: return int64_t(bits);
  }
}

uint32_t ColumnProperty(uint16_t attribute) {
  switch (attribute) {
    case 65534: return kPropRating;
    case 1: return kPropWins;
    case 2: return kPropLosses;
    case 3: return 0x20000033;   // campaign win streak
    case 4: return 0x20000014;   // location
    case 5: return kPropGames;
    case 6: return kPropScored;
    case 7: return kPropScoredOn;
    case 8: return 0x20000023;   // win percentage
    case 9: return 0x20000029;   // sacks
    case 10: return 0x2000002A;  // interceptions
    case 11: return 0x2000002B;  // injuries caused
    case 12: return 0x2000001E;  // win streak
    case 13: return 0x10000034;  // won with all teams
    case 15: return 0x20000027;  // average opponent rank
    case 17: return 0x20000019;  // disconnects
    case 18: return 0x20000017;  // disconnect type
    case 19: return 0x20000015;  // quit happened
    case 20: return 0x20000016;  // quitter
    case 21: return 0x20000018;  // last round
    default: return 0;
  }
}

void SetName(uint64_t xuid, const std::string& name) {
  if (!xuid || name.empty()) return;
  std::lock_guard lock(g_mutex);
  Load();
  std::string clean = name.substr(0, 31);
  for (char& c : clean)
    if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
  if (g_store.names.size() >= 256 && !g_store.names.count(xuid)) return;
  std::string& n = g_store.names[xuid];
  if (n == clean) return;
  n = clean;
  Save();
}

std::string Name(uint64_t xuid) {
  std::lock_guard lock(g_mutex);
  Load();
  auto it = g_store.names.find(xuid);
  return it == g_store.names.end() ? std::string() : it->second;
}

std::vector<Match> History(uint64_t local) {
  std::lock_guard lock(g_mutex);
  Load();
  return g_store.history[local];
}

std::optional<Value> Read(uint64_t xuid, uint32_t view, uint32_t prop) {
  std::lock_guard lock(g_mutex);
  Load();
  if (prop == kPropRating) return Value{2, uint64_t(RatingLocked(xuid, view))};
  const ViewData* d = Current(xuid, view);
  if (!d) return std::nullopt;
  auto it = d->values.find(prop);
  if (it == d->values.end()) return std::nullopt;
  return it->second;
}

std::map<uint32_t, Value> Snapshot(uint64_t xuid, uint32_t view) {
  std::lock_guard lock(g_mutex);
  Load();
  const ViewData* d = Current(xuid, view);
  return d ? d->values : std::map<uint32_t, Value>{};
}

int64_t Rating(uint64_t xuid, uint32_t view) {
  std::lock_guard lock(g_mutex);
  Load();
  return RatingLocked(xuid, view);
}

std::vector<Entry> Board(uint32_t view) {
  std::lock_guard lock(g_mutex);
  Load();
  std::vector<Entry> out;
  for (auto& [x, views] : g_store.views) {
    if (!Current(x, view)) continue;
    Entry e;
    e.xuid = x;
    auto n = g_store.names.find(x);
    e.name = n == g_store.names.end() ? std::string() : n->second;
    e.rating = RatingLocked(x, view);
    out.push_back(std::move(e));
  }
  std::stable_sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.rating > b.rating; });
  for (size_t i = 0; i < out.size(); ++i) out[i].rank = uint32_t(i + 1);
  return out;
}

void CommitMatch(uint64_t local, Match match, const PendingStats& stats) {
  const auto opponent = match.opponent;
  const auto pointsFor = match.scored, pointsAgainst = match.allowed;
  const auto result = match.result;
  if (!local || !opponent || local == opponent) return;
  std::lock_guard lock(g_mutex);
  Load();
  // Publish all views, history and ratings together in one replacement file.
  for (const auto& [xuid, views] : stats) {
    if (xuid != local && xuid != opponent) continue;
    for (const auto& [view, props] : views) {
      auto& d = g_store.views[xuid][view];
      const auto period = Period(view);
      if (d.period != period) { d.values.clear(); d.period = period; }
      for (const auto& [id, value] : props) d.values[id] = value;
    }
  }
  auto& log = g_store.history[local];
  match.when = int64_t(std::time(nullptr));
  log.insert(log.begin(), match);
  if (log.size() > kHistoryLimit) log.resize(kHistoryLimit);
  H2H& h = g_store.h2h[local][opponent];
  if (result > 0) ++h.wins; else if (result < 0) ++h.losses; else ++h.ties;
  h.pointsFor += std::max<int64_t>(pointsFor, 0);
  h.pointsAgainst += std::max<int64_t>(pointsAgainst, 0);
  h.last = match.when;
  // LAN rating (Elo), used where the game writes no rating of its own.
  auto rating = [](uint64_t x) {
    auto it = g_store.ratings.find(x);
    return it == g_store.ratings.end() ? kStartRating : it->second;
  };
  const double ra = double(rating(local)), rb = double(rating(opponent));
  const double expect = 1.0 / (1.0 + std::pow(10.0, (rb - ra) / 400.0));
  const double score = result > 0 ? 1.0 : result < 0 ? 0.0 : 0.5;
  const int64_t delta = int64_t(std::llround(kRatingStep * (score - expect)));
  g_store.ratings[local] = int64_t(ra) + delta;
  g_store.ratings[opponent] = int64_t(rb) - delta;
  Save();
}

std::vector<Opponent> Opponents(uint64_t local) {
  std::lock_guard lock(g_mutex);
  Load();
  std::vector<Opponent> out;
  auto it = g_store.h2h.find(local);
  if (it == g_store.h2h.end()) return out;
  for (auto& [x, h] : it->second) {
    Opponent o;
    o.xuid = x;
    auto n = g_store.names.find(x);
    o.name = n == g_store.names.end() ? std::string() : n->second;
    o.wins = h.wins; o.losses = h.losses; o.ties = h.ties;
    o.pointsFor = h.pointsFor; o.pointsAgainst = h.pointsAgainst; o.lastPlayed = h.last;
    out.push_back(std::move(o));
  }
  std::sort(out.begin(), out.end(), [](const Opponent& a, const Opponent& b) { return a.lastPlayed > b.lastPlayed; });
  return out;
}

}  // namespace blitz::lan_records
