#pragma once
#include "features/bulk_copy.h"
#include "features/toast_text.h"
#include <algorithm>
#include <set>
#include <vector>

namespace bulk_copy
{
// Evidence is deliberately independent of the snapshot. Seeing a store refresh does
// not mean the player accepted the new state as their configuration.
enum class Change { First, Missing, Returned, Purged, Confirmed, Removed, Restored, Quantity };
struct Label {
  std::string name, category;
  bool        operator==(const Label&) const = default;
};
struct Record {
  Label    label;
  uint32_t last{};               // Last positive quantity, even after a loss.
  bool     present{}, removed{}; // Only an explicit deselection sets removed.
  Change   change{};
  std::string acknowledged;
  bool        review_required{};
  // A verified Confirm, Save Selections or an explicit recovery sets these.
  // A passive store refresh can update last, but must never change this pair.
  uint32_t    confirmed{};
  std::string confirmed_client;

  // Local rule for this quantity. Untagged digests still require the original terms.
  std::string automatic;
  bool Remembered(std::string_view client) const
  { return confirmed && !removed && confirmed_client == client; }
  void ForgetChoice()
  {
    automatic.clear();
    confirmed = 0;
    confirmed_client.clear();
    removed = true;
  }
  bool     operator==(const Record&) const = default;
};
using History                 = std::map<int64_t, Record>;
using Ids                     = std::set<int64_t>;
constexpr size_t HistoryBytes = 4 * 1024 * 1024;

inline std::string Clean(std::string_view raw)
{
  std::string text;
  for (unsigned char c : toast_text::StripRichText(raw)) {
    if (c <= 32 || c == 127) {
      if (!text.empty() && text.back() != ' ')
        text += ' ';
    } else
      text += static_cast<char>(c);
  }
  if (text.ends_with(' '))
    text.pop_back();
  return text.size() <= 512 ? text : std::string{};
}
inline std::string NameKey(std::string text)
{
  for (auto& c : text)
    if (c >= 'A' && c <= 'Z')
      c += 'a' - 'A';
  return text;
}

// Labels can span client updates. Confirmed choices are individually client-bound
// so a new confirmation cannot silently qualify an older, still missing choice.
inline std::string HistoryHeader(const Scope& s)
{ return "STFC-BULK-HISTORY-1\n" + s.owner + "\n" + s.key + "\n"; }

inline bool ValidNotice(std::string_view value)
{ return value.size() == 16 && value.find_first_not_of("0123456789abcdef") == value.npos; }

// Untagged digests are legacy, exact-terms permissions. Never upgrade them on read.
inline bool ValidApproval(std::string_view value)
{ return value == "always" || (value.starts_with('p') ? ValidNotice(value.substr(1)) : ValidNotice(value)); }

inline bool ValidClient(std::string_view value)
{
  return !value.empty() && value.size() <= 80
         && value.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ._-+") == value.npos;
}

inline std::string EncodeHistory(const Scope& scope, const History& rows, auto checksum)
{
  if (!scope.Valid() || rows.empty() || rows.size() > MaxChoices)
    return {};
  std::string out = HistoryHeader(scope);
  for (const auto& [id, r] : rows) {
    if (id <= 0 || !r.last || Clean(r.label.name) != r.label.name || Clean(r.label.category) != r.label.category)
      return {};
    out += std::to_string(id) + ':' + std::to_string(r.last) + '\t';
    out += r.present ? '1' : '0';
    out += r.removed ? '1' : '0';
    out += static_cast<char>('0' + int(r.change));
    if (r.review_required)
      out += '?';
    if (!r.acknowledged.empty()) {
      if (!ValidNotice(r.acknowledged))
        return {};
      out += r.acknowledged;
    }
    if (!r.automatic.empty()) {
      if (r.review_required || !ValidApproval(r.automatic) || !r.confirmed || r.last != r.confirmed)
        return {};
      out += '!' + r.automatic;
    }
    if (r.confirmed || !r.confirmed_client.empty()) {
      if (!r.confirmed || r.removed || !ValidClient(r.confirmed_client))
        return {};
      out += '@' + std::to_string(r.confirmed) + ':' + r.confirmed_client;
    }
    out += '\t' + r.label.category + '\t' + r.label.name + '\n';
  }
  auto bytes = checksum(out) + '\n' + out;
  return bytes.size() <= HistoryBytes ? bytes : std::string{};
}

inline std::optional<History> DecodeHistory(const Scope& scope, std::string_view bytes, auto checksum)
{
  if (!scope.Valid() || bytes.size() > HistoryBytes)
    return {};
  auto take = [&](char c) {
    auto end = bytes.find(c);
    if (end == bytes.npos)
      return std::string_view{};
    auto part = bytes.substr(0, end);
    bytes.remove_prefix(end + 1);
    return part;
  };
  auto digest = take('\n');
  auto header = HistoryHeader(scope);
  if (digest.empty() || digest != checksum(bytes) || !bytes.starts_with(header))
    return {};
  bytes.remove_prefix(header.size());
  History rows;
  while (!bytes.empty()) {
    int64_t id{};
    Record  r;
    if (rows.size() >= MaxChoices || !Number(take(':'), id) || !Number(take('\t'), r.last))
      return {};
    auto flags = take('\t');
    if (auto mark = flags.find('@'); mark != flags.npos) {
      auto choice = flags.substr(mark + 1);
      auto colon  = choice.find(':');
      if (colon == choice.npos || !Number(choice.substr(0, colon), r.confirmed)
          || !ValidClient(choice.substr(colon + 1)))
        return {};
      r.confirmed_client = choice.substr(colon + 1);
      flags              = flags.substr(0, mark);
    }
    if (auto mark = flags.find('!'); mark != flags.npos) {
      auto code = flags.substr(mark + 1);
      if (!ValidApproval(code) || !r.confirmed || r.confirmed != r.last)
        return {};
      r.automatic = code;
      flags       = flags.substr(0, mark);
    }
    if (flags.size() > 3) {
      auto extra = flags.substr(3);
      if (extra.starts_with('?')) {
        r.review_required = true;
        extra.remove_prefix(1);
      }
      if (!extra.empty() && !ValidNotice(extra))
        return {};
      r.acknowledged = extra;
      flags          = flags.substr(0, 3);
    }

    if (flags.size() != 3 || flags[0] < '0' || flags[0] > '1' || flags[1] < '0' || flags[1] > '1' || flags[2] < '0'
        || flags[2] > '0' + int(Change::Quantity))
      return {};
    r.present = flags[0] == '1';
    r.removed = flags[1] == '1';
    if (r.review_required && !r.automatic.empty())
      return {};
    if (r.removed && r.confirmed)
      return {};
    r.change  = Change(flags[2] - '0');
    if (bytes.find('\n') == bytes.npos || bytes.find('\t') >= bytes.find('\n'))
      return {};
    r.label.category = take('\t');
    r.label.name     = take('\n');
    if (Clean(r.label.name) != r.label.name || Clean(r.label.category) != r.label.category
        || !rows.emplace(id, std::move(r)).second)
      return {};
  }
  if (rows.empty())
    return {};
  return rows;
}

// Read old snapshots strictly for the comparison. Keep the type separate
// from Snapshot so diagnostics can never bypass the restore version check.
inline Choices HistoricalChoices(Scope scope, std::string_view bytes, auto checksum)
{
  if (!scope.Valid() || bytes.size() > MaxBytes)
    return {};
  auto first = bytes.find('\n');
  if (first == bytes.npos)
    return {};
  auto prefix  = "STFC-BULK-1\n" + scope.owner + "\n";
  auto payload = bytes.substr(first + 1);
  if (!payload.starts_with(prefix))
    return {};
  payload.remove_prefix(prefix.size());
  auto end = payload.find('\n');
  if (end == payload.npos)
    return {};
  scope.client = payload.substr(0, end);
  auto snap    = Decode(scope, bytes, checksum);
  return snap ? std::move(snap->entries) : Choices{};
}

inline bool AllowsRestore(const History& rows, int64_t id)
{
  auto it = rows.find(id);
  return it == rows.end() || !it->second.removed;
}

// Remember seeds any backup-only rows. A newer positive selection wins over that copy.
inline uint32_t SelectionQuantity(const Choices& live, const History& rows, int64_t id)
{
  if (auto it = live.find(id); it != live.end())
    return it->second;
  auto old = rows.find(id);
  return old == rows.end() ? 0 : old->second.last;
}

inline void Remember(History& rows, const Choices& choices)
{
  for (auto [id, q] : choices)
    rows.try_emplace(id, Record{{}, q});
}

// The before/after pair describes the same operation on the same store. Only
// IDs reported by the game's explicit edit are proof of deliberate removal.
inline void Compare(History& rows, const Choices& live, const Choices& before, Change source, const Ids& removed = {})
{
  Remember(rows, before);
  Remember(rows, live);
  for (auto& [id, r] : rows) {
    auto current = live.find(id);
    bool seen    = current != live.end();
    if ((seen && r.last != current->second) || removed.contains(id)) {
      r.acknowledged.clear();
      r.automatic.clear();
    }
    if (source == Change::Confirmed && removed.contains(id) && !seen) {
      r.ForgetChoice();
      r.change  = Change::Removed;
    } else if (seen && source == Change::Confirmed && (!before.contains(id) || before.at(id) != current->second)) {
      r.removed = false;
      r.change  = Change::Confirmed;
    } else if (!seen && before.contains(id) && source == Change::Purged)
      r.change = Change::Purged;
    else if (!seen && (r.present || before.contains(id)))
      r.change = Change::Missing;
    else if (seen && !r.present) {
      if (source == Change::Restored && !before.contains(id))
        r.change = Change::Restored;
      else if (r.change != Change::First || r.removed)
        r.change = Change::Returned;
    } else if (seen && r.last != current->second)
      r.change = Change::Quantity;
    if (seen)
      r.last = current->second;
    r.present = seen;
  }
}

inline bool Interrupted(int64_t id, const Record& row, const Choices& live)
{ return row.review_required && !row.removed && !live.contains(id); }

inline bool NeedsReview(const History& history, const Choices& live)
{
  return std::ranges::any_of(history, [&](const auto& pair) { return Interrupted(pair.first, pair.second, live); });
}

// The native editor can confirm while the initial load flag is false. Do not
// interpret a pending ID disappearing during the save as a deliberate edit.
inline bool ConfirmEdits(History& rows, const Choices& before, const Choices& edited, const Choices& live,
                         const Choices& saved, const Ids& removed, std::string_view client)
{
  Remember(rows, before);
  bool verified = live == saved && ValidClient(client);
  for (auto id : removed) {
    auto it = rows.find(id);
    if (live.contains(id) || saved.contains(id) || it == rows.end()) {
      if (it != rows.end()) {
        it->second.automatic.clear();
        it->second.review_required = true;
      }
      verified = false;
      continue;
    }
    it->second.present = false;
    it->second.review_required = false;
    it->second.acknowledged.clear();
    it->second.ForgetChoice();
    it->second.change  = Change::Removed;
  }
  for (auto [id, q] : edited) {
    if (removed.contains(id) || (before.contains(id) && before.at(id) == q))
      continue;
    if (!live.contains(id) || live.at(id) != q || !saved.contains(id) || saved.at(id) != q) {
      if (auto prior = rows.find(id); prior != rows.end()) {
        prior->second.automatic.clear();
        prior->second.review_required = true;
      }
      verified = false;
      continue;
    }
  }
  if (!verified)
    return false;

  // The game can resolve additions only inside Confirm. It can also drop
  // unresolved saved IDs in that very same write. Preserve the previous saved
  // quantity for those IDs, never infer an explicit removal from absence.
  for (auto [id, q] : before) {
    auto& r = rows.at(id);
    if (live.contains(id) || r.removed)
      continue;
    r.present = false;
    r.change  = Change::Missing;
    if (!r.confirmed && !r.review_required) {
      r.last = r.confirmed = q;
      r.confirmed_client   = client;
    }
  }
  for (auto [id, q] : live) {
    auto& r = rows[id];
    if (r.removed && before.contains(id) && before.at(id) == q)
      continue; // A previously removed pick returned before this edit.
    if (r.last != q || r.removed || r.confirmed_client != client || r.review_required) {
      r.acknowledged.clear();
      r.automatic.clear();
    }
    r.present = true;
    r.removed = r.review_required = false;
    r.last = r.confirmed = q;
    r.confirmed_client   = client;
    r.change             = Change::Confirmed;
  }
  return true;
}

// Passive observations populate history but never signal a saved list. Saving the current
// list must not erase missing IDs, change a remembered quantity or revive a removed offer.
enum class ListState { Empty, First, Partial, Saved, Review };

struct MemoryCounts {
  size_t total{}, missing{};
  bool   conflict{};

  // A choice absent from the catalog can wait quietly, but it still prevents replacing the saved list.
  bool OnlyAbsent(size_t absent) const
  { return absent && missing == absent && !conflict; }
  ListState State(size_t selected) const
  {
    if (conflict || missing)
      return ListState::Review;
    if (!selected)
      return ListState::Empty;
    if (total == selected)
      return ListState::Saved;
    return total ? ListState::Partial : ListState::First;
  }
};

inline MemoryCounts CountMemory(const History& history, const Choices& live, std::string_view client)
{
  MemoryCounts counts;
  for (const auto& [id, row] : history) {
    auto current = live.find(id);
    if (row.removed) {
      if (current != live.end())
        counts.conflict = true;
      continue;
    }
    // History survives client updates, but a prior client's confirmation cannot be reviewed or restored here.
    if (row.review_required)
      counts.conflict = true;
    if (!row.Remembered(client))
      continue;
    ++counts.total;
    if (current == live.end())
      ++counts.missing;
    else if (current->second != row.confirmed)
      counts.conflict = true;
  }
  return counts;
}

inline ListState SavedList(const History& history, const Choices& live, std::string_view client)
{ return CountMemory(history, live, client).State(live.size()); }

inline std::optional<History> SaveCurrent(const Scope& scope, const History& before, const Choices& live,
                                          const Choices& persisted)
{
  if (!scope.Valid() || live.empty() || live != persisted || SavedList(before, live, scope.client) == ListState::Review)
    return {};
  History next = before;
  if (!ConfirmEdits(next, persisted, live, live, persisted, {}, scope.client)
      || SavedList(next, live, scope.client) != ListState::Saved)
    return {};
  return next;
}

struct OfferFacts {
  std::string                         type;
  int64_t                             store_id{};
  std::optional<int64_t>              standing;
  bool                                store_read{};
  std::optional<int64_t>              native_id, secondary;
  std::optional<std::vector<int64_t>> groups;
};
struct Offer {
  Label       label;
  std::string reason;
  bool        eligible{};
  OfferFacts  facts{};
};
using Catalog = std::map<int64_t, Offer>;

struct ClaimRow {
  int64_t     id;
  Label       label;
  std::string state, detail;
  size_t      name_note_size{};
  bool        changed{}, selected{};
  OfferFacts  facts{};
};
struct Comparison {
  std::vector<ClaimRow> available, unseen, changes;
  // Keep all candidates for diagnostics, even ineligible ones and across categories.
  // This is deliberately separate from the exact-ID restore plan.
  std::map<int64_t, std::vector<int64_t>> namesakes;
  size_t                                  repeated_names{}, co_selected_names{}, unseen_name_matches{};
};

inline Comparison Inspect(const History& history, const Catalog& catalog, const Choices& live, const Choices& backup,
                          const Choices& persisted, bool settled, bool complete)
{
  Comparison                                  result;
  std::map<std::string, std::vector<int64_t>> names;
  for (const auto& [id, offer] : catalog)
    if (!offer.label.name.empty())
      names[NameKey(offer.label.name)].push_back(id);

  for (auto& [name, ids] : names) {
    if (ids.size() < 2)
      continue;
    ++result.repeated_names;
    // A selected namesake is stronger evidence of coexistence than a lower ID.
    auto others = std::ranges::stable_partition(ids, [&](auto id) { return live.contains(id); });
    if (others.begin() - ids.begin() > 1)
      ++result.co_selected_names;
  }

  auto add = [&](int64_t id, const Label& label, const Offer* offer) {
    auto        h        = history.find(id);
    auto*       old      = h == history.end() ? nullptr : &h->second;
    auto        current  = live.find(id);
    auto        saved    = backup.find(id);
    bool        selected = current != live.end();
    bool        excluded = old && old->removed;
    bool        changed  = selected && excluded;
    std::string state    = selected ? "Selected x" + std::to_string(current->second) : "Not selected";
    std::string detail;
    auto        reason = [&](std::string text) {
      if (!detail.empty())
        detail += "  /  ";
      detail += text;
    };
    if (changed)
      state = "Back after removal";
    else if (excluded && !selected)
      state = "Removed by you";
    else if (!selected && old) {
      state = "Missing x" + std::to_string(SelectionQuantity(live, history, id));
      if (saved != backup.end() && saved->second != old->last)
        reason("Backup x" + std::to_string(saved->second));
      changed = true;
    } else if (selected && saved != backup.end() && saved->second != current->second) {
      reason("Backup x" + std::to_string(saved->second));
      changed = true;
    }
    if (old && old->change == Change::Purged && !selected)
      reason("Dropped during store cleanup");
    if (!selected && persisted.contains(id))
      reason("Still saved by game");
    else if (selected && !persisted.contains(id))
      reason("Absent from game save");
    else if (selected && persisted.at(id) != current->second)
      reason("Game save x" + std::to_string(persisted.at(id)));
    if (!settled && !selected && !excluded && old)
      state = "Unresolved";
    if (!offer)
      reason(complete ? "ID absent from loaded offers" : "Store cache incomplete");
    else if (!offer->reason.empty())
      reason(offer->reason);
    if (detail.empty() && !selected && old && !excluded)
      reason("Offer present, cause unknown");
    if (!selected && !excluded && old && old->confirmed)
      reason("Remembered x" + std::to_string(old->confirmed));
    const auto  original_length = detail.size();
    const auto& name            = old && !old->label.name.empty() ? old->label.name : label.name;
    if (!name.empty()) {
      auto found = names.find(NameKey(name));
      if (found != names.end()) {
        const auto& ids   = found->second;
        auto        first = std::find_if(ids.begin(), ids.end(), [&](auto other) { return other != id; });
        if (first != ids.end()) {
          size_t count = ids.size() - (offer && NameKey(offer->label.name) == NameKey(name));
          if (!offer) {
            ++result.unseen_name_matches;
            result.namesakes.emplace(id, ids);
          }
          auto note = "Same name #" + std::to_string(*first);
          if (live.contains(*first))
            note += " (selected)";
          if (count > 1)
            note += " +" + std::to_string(count - 1);
          detail = note + (detail.empty() ? "" : "  /  " + detail);
        }
      }
    }
    auto     note_size = detail.size() - original_length;
    ClaimRow row{id,        label,   std::move(state), std::move(detail),
                 note_size, changed, selected,         offer ? offer->facts : OfferFacts{}};
    if (changed)
      result.changes.push_back(row);
    (offer ? result.available : result.unseen).push_back(std::move(row));
  };
  for (auto& [id, item] : catalog)
    if (item.eligible || history.contains(id))
      add(id, item.label, &item);
  for (auto& [id, r] : history)
    if (!catalog.contains(id))
      add(id, r.label, nullptr);

  for (auto* list : {&result.available, &result.unseen, &result.changes})
    std::ranges::sort(*list, [](auto& a, auto& b) {
      if (a.label.category != b.label.category)
        return a.label.category < b.label.category;
      if (a.label.name != b.label.name)
        return a.label.name < b.label.name;
      return a.id < b.id;
    });
  return result;
}
// If the worker cannot take a sample, show current selections without
// treating an unread catalog as evidence that anything has disappeared.
inline Comparison SelectedOnly(const Choices& live, const Catalog& catalog)
{
  Comparison result;
  for (auto [id, quantity] : live) {
    auto it = catalog.find(id);
    result.available.push_back({id,
                                it == catalog.end() ? Label{} : it->second.label,
                                "Selected x" + std::to_string(quantity),
                                {},
                                0,
                                false,
                                true,
                                {}});
  }
  return result;
}
} // namespace bulk_copy
