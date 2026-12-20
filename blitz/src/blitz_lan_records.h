// blitz - ReXGlue Recompiled Project
//
// LAN play records: what LIVE kept for ranked play, kept on this PC instead.
//
//  * Leaderboards: the game writes each player's leaderboard columns at the end
//    of a ranked match (XSessionWriteStats, every column "Last": the game adds the
//    match to what it read itself). The last values written for every player are
//    kept here, per view (6 overall, 7 weekly, 8 monthly; weekly and monthly
//    start over each week and month) and handed back when the game reads stats
//    or browses a leaderboard.
//  * Profiles: every player met on the LAN, by XUID, with the gamertag their
//    copy of the game announced.
//  * Head to head: this PC's player's record against each opponent (wins,
//    losses, ties, points for and against, when last played), taken from how
//    their leaderboard totals moved over the match.
//
// Saved in <user folder>/lan-records.txt, rewritten after every change.

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace blitz::lan_records {

// Leaderboard views in Blitz: The League II's title config.
inline constexpr uint32_t kViewOverall = 6, kViewWeekly = 7, kViewMonthly = 8;

// Leaderboard properties (the game's XLAST ids).
inline constexpr uint32_t kPropWins = 0x20000009, kPropLosses = 0x20000004, kPropGames = 0x20000005,
                          kPropScored = 0x20000007, kPropScoredOn = 0x20000008, kPropRating = 0x2000001B;

// A numeric XUSER_DATA value: its type (1 int32, 2 int64, 3 double, 5 float,
// 7 date) and its bits.
struct Value {
  uint8_t type = 0;
  uint64_t bits = 0;
  int64_t AsInt() const;
};

struct Opponent {
  uint64_t xuid = 0;
  std::string name;
  uint32_t wins = 0, losses = 0, ties = 0;
  int64_t pointsFor = 0, pointsAgainst = 0;
  int64_t lastPlayed = 0;  // Unix time
};

struct Entry {
  uint64_t xuid = 0;
  std::string name;
  int64_t rating = 0;
  uint32_t rank = 0;  // 1 = top
};

// The property a leaderboard column (attribute id) shows; 0 when the column is
// one LIVE filled itself (rank 65535, gamertag 65533) or unknown.
uint32_t ColumnProperty(uint16_t attribute);

// Each further copy of the game on one PC keeps its own file.
void SetFileName(const std::string& name);
void SetName(uint64_t xuid, const std::string& name);
std::string Name(uint64_t xuid);  // "" when never heard

using PendingStats = std::map<uint64_t, std::map<uint32_t, std::map<uint32_t, Value>>>;
struct Match {
  uint64_t opponent;
  int64_t when, scored, allowed;
  int result;
  uint32_t bonus;
};
std::vector<Match> History(uint64_t local);
// The stored value, if any (none once a weekly or monthly view has started over).
std::optional<Value> Read(uint64_t xuid, uint32_t view, uint32_t prop);
// Every stored value of one player in one view.
std::map<uint32_t, Value> Snapshot(uint64_t xuid, uint32_t view);

// A view's players, best rating first, ranks filled in.
std::vector<Entry> Board(uint32_t view);
// The player's rating in a view: what the game wrote, else the LAN rating kept here.
int64_t Rating(uint64_t xuid, uint32_t view);

// One finished match of `local` against `opponent`: result +1 win, -1 loss, 0 tie.
void CommitMatch(uint64_t local, Match match, const PendingStats& stats);

// `local`'s record against everyone it has played, most recent first.
std::vector<Opponent> Opponents(uint64_t local);

}  // namespace blitz::lan_records
