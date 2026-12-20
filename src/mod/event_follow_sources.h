#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace event_follow
{
// Only bulk choices need a source entry. Legacy follows and explicit checks are manual.
enum class Source : uint8_t { Manual, Sms, Ams, All };
using Sources = std::unordered_map<std::string, Source>;

using Day = std::chrono::sys_days;
inline Day Today()
{ return std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()); }

struct SeenDate {
  Day  day;
  bool baseline = false; // A first-launch estimate must never replace an actual date in another session.

  bool Due(Day today) const
  { return day < today || (day == today && baseline); }
};

struct LastSeen {
  std::unordered_map<std::string, SeenDate> dates;

  // Reconcile only on load or a selection change. Missing legacy IDs get the same launch day, even if absent.
  bool Sync(const std::vector<std::string>& ids, Day today, bool baseline)
  {
    bool added = false;
    for (const auto& id : ids)
      added |= dates.try_emplace(id, SeenDate{today, baseline}).second;
    if (dates.size() > ids.size())
      std::erase_if(dates,
                    [&](const auto& pair) { return std::find(ids.begin(), ids.end(), pair.first) == ids.end(); });
    return added;
  }

  bool Observe(const std::string& id, Day today)
  {
    const auto it = dates.find(id);
    // Another session may have seeded yesterday's date while our launch-day estimate was queued.
    if (it == dates.end() || !it->second.Due(today))
      return false;
    it->second = {today};
    return true;
  }
};
} // namespace event_follow
