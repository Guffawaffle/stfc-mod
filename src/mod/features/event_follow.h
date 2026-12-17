#pragma once

#include "event_follow_sources.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace event_follow
{
// A pass has a participation flag too. It should never be selected just because it is solo.
enum class Track { Milestones, Pass, PassEvent, Progression, Unknown };

// EventCategories.Values from the client. A failed read must not look like Standard (zero).
inline Track EventTrack(int32_t category)
{
  switch (category) {
    case 5:  // BattlePassSeason
    case 25: // PlcBpSeason
      return Track::Pass;
    case 6:  // BattlePassEvent
    case 26: // PlcBpEvent
      return Track::PassEvent;
    case 27: // ProgressionReward
      return Track::Progression;
    default:
      return category < 0 ? Track::Unknown : Track::Milestones;
  }
}

// Season Passes mixes ordinary milestones and pass tasks with the reward tracks themselves.
inline bool SeasonTask(Track track)
{ return track == Track::Milestones || track == Track::PassEvent; }

// A preview owns values only. Never keep a borrowed card, event, or carousel list between frames.
struct Item {
  std::string                           id;
  int64_t                               start;
  bool                                  solo, complete;
  std::string                           title, progress;
  std::chrono::steady_clock::time_point expires;
  Track                                 track = Track::Milestones;

  std::string_view Label() const
  {
    switch (track) {
      case Track::Pass:
        return "PASS";
      case Track::PassEvent:
        return "BP";
      case Track::Progression:
        return "TRACK";
      case Track::Milestones:
        return solo ? "SMS" : "AMS";
      default:
        return "—";
    }
  }

  bool SameRound(const Item& other) const
  { return id == other.id && start == other.start && solo == other.solo && track == other.track; }
};

inline std::string_view MenuTitle(const Item& item)
{
  if (item.track != Track::Milestones)
    return item.title;
  std::string_view       title  = item.title;
  const std::string_view suffix = item.solo ? " - SMS" : " - AMS";
  if (title.size() > suffix.size() && title.ends_with(suffix))
    title.remove_suffix(suffix.size());
  return title;
}

enum class Action { None, Close, Solo, Alliance, All, ClearBulk, AskClear, Cancel, Clear, Toggle };
struct Click {
  Action action = Action::None;
  size_t index  = 0;
};

struct Choices {
  std::vector<std::string> ids;
  Sources                  bulk;

  bool Selected(const std::string& id) const
  { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

  Source Origin(const std::string& id) const
  {
    const auto it = bulk.find(id);
    return it == bulk.end() ? Source::Manual : it->second;
  }

  // A card click and a drawer click have identical ownership. Unchecking also drops any bulk tag.
  void SetManual(const std::string& id, bool on)
  {
    bulk.erase(id);
    if (!on)
      std::erase(ids, id);
    else if (!Selected(id))
      ids.push_back(id);
  }
};

struct Preview {
  std::vector<Item> items;
  size_t            unavailable = 0;

  void Include(Item item)
  {
    auto other = std::find_if(items.begin(), items.end(), [&](const auto& x) { return x.id == item.id; });
    if (other == items.end())
      items.push_back(std::move(item));
    else if (!other->SameRound(item) || other->complete != item.complete || other->title != item.title
             || other->progress != item.progress)
      other->start = 0; // Conflicting observations of the same persistent key. Suppress both.
  }

  void Finish()
  {
    unavailable += std::erase_if(items, [](const auto& x) { return !x.start; });
  }

  // Completed rounds stay in the drawer only while the player can still uncheck them.
  void PruneCompleted(const Choices& saved)
  {
    std::erase_if(items, [&](const auto& item) { return item.complete && !saved.Selected(item.id); });
  }

  struct Changes {
    std::vector<std::string> add, remove;
    Source                   source = Source::Manual;

    bool Empty() const
    { return add.empty() && remove.empty(); }
  };

  Changes Plan(Action action, const Choices& saved) const
  {
    Changes result;
    if (action == Action::Clear) {
      result.remove = saved.ids;
      return result;
    }
    if (action == Action::ClearBulk) {
      for (const auto& id : saved.ids)
        if (saved.Origin(id) != Source::Manual)
          result.remove.push_back(id);
      return result;
    }
    if (action != Action::Solo && action != Action::Alliance && action != Action::All)
      return result;
    result.source = action == Action::Solo ? Source::Sms : action == Action::Alliance ? Source::Ams : Source::All;
    for (const auto& item : items) {
      const bool matches =
          action == Action::All || (item.track == Track::Milestones && item.solo == (action == Action::Solo));
      if (matches && !item.complete && !saved.Selected(item.id))
        result.add.push_back(item.id);
    }
    return result;
  }
};

// A collapsed drawer can retry a failed list read on a new card bind, never on a frame timer.
struct Restore {
  enum class State { Waiting, Pending, Ready };
  State state = State::Waiting;

  void Bind(const Choices& saved)
  {
    if (state == State::Waiting && !saved.ids.empty())
      state = State::Pending;
  }
  bool Pending() const
  { return state == State::Pending; }
  void Observe(const Preview* list)
  { state = list && !list->unavailable && !list->items.empty() ? State::Ready : State::Waiting; }
};

// A click applies to the displayed rounds only. A changing list or a full store never causes a partial bulk edit.
inline bool Apply(const Preview& shown, const Preview& live, Click click, size_t limit, Choices& choices)
{
  if (click.action == Action::Toggle) {
    if (click.index >= shown.items.size())
      return false;
    const auto& item = shown.items[click.index];
    auto match = std::find_if(live.items.begin(), live.items.end(), [&](const auto& x) { return x.SameRound(item); });
    if (match == live.items.end())
      return false;
    const bool on = !choices.Selected(item.id);
    if (on && (match->complete || choices.ids.size() >= limit))
      return false;
    choices.SetManual(item.id, on);
    return true;
  }
  if (!std::equal(shown.items.begin(), shown.items.end(), live.items.begin(), live.items.end(),
                  [](const auto& a, const auto& b) { return a.SameRound(b) && a.complete == b.complete; }))
    return false;
  const auto plan = shown.Plan(click.action, choices);
  if (plan.Empty() || choices.ids.size() - plan.remove.size() + plan.add.size() > limit)
    return false;
  for (const auto& id : plan.remove)
    choices.SetManual(id, false);
  for (const auto& id : plan.add) {
    choices.ids.push_back(id);
    choices.bulk[id] = plan.source;
  }
  return true;
}
} // namespace event_follow
