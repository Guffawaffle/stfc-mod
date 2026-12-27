#pragma once

#include "background_task.h"
#include "features/bulk_economy.h"
#include "features/bulk_history.h"
#include "features/bulk_review.h"
#include "file.h"
#include "local_files.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <mutex>
#include <spdlog/spdlog.h>

namespace bulk_copy::trace
{
using economy::Json;
namespace fs           = std::filesystem;
constexpr size_t Limit = 16 * 1024 * 1024;
inline fs::path  ScienceTracePath(std::string_view group, const std::string& name)
{ return File::Path(File::Config()).parent_path() / "science" / group / name; }
inline fs::path Path(const Scope& scope, std::string_view suffix)
{ return ScienceTracePath("claims", scope.owner + "-" + scope.key + "." + std::string(suffix)); }
inline int64_t Time()
{
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

struct Findings {
  std::map<int64_t, std::string> lines;
  std::map<int64_t, std::string> comparisons;
  review::Items                  review_items;
  review::Items                  remembered;
  std::atomic<bool>              ready{};
  bool                           failed{};
  void                           Finish(bool success)
  {
    failed = !success;
    ready.store(true, std::memory_order_release);
  }
};
using Result = std::shared_ptr<Findings>;

// Paths and all observations are copied on the game thread. Neither the worker
// nor its output queue may own managed handles or call into the game.
struct Job {
  fs::path path;
  Json     data;
  Result   result;
};
inline std::string Bytes(const Json& doc)
{ return doc.dump(-1, ' ', false, Json::error_handler_t::replace); }

inline bool Append(const fs::path& path, const Json& data)
{
  auto bytes = Bytes(data);
  if (bytes.size() >= Limit)
    return false;
  std::error_code ec;
  if (fs::exists(path, ec) && fs::file_size(path, ec) + bytes.size() + 1 > Limit) {
    auto old = path;
    old.replace_extension(".1.jsonl");
    fs::remove(old, ec);
    if (ec)
      return false;
    fs::rename(path, old, ec);
    if (ec)
      return false;
  }
  std::ofstream out(path, std::ios::binary | std::ios::app);
  out << bytes << '\n';
  return bool(out.flush());
}

inline Json Previous(const fs::path& path)
{
  std::error_code ec;
  if (!fs::exists(path, ec) || fs::file_size(path, ec) > Limit || ec)
    return {};
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return {};
  return Json::parse(in, nullptr, false);
}

inline void Annotate(Findings& result, int64_t id, const Json& details, uint32_t qty, const Json* before,
                     int64_t candidate = 0)
{
  if (!qty)
    return;
  auto        quote = economy::ReadQuote(details, qty);
  std::string text;
  if (!quote)
    text = "Efficiency unavailable";
  else if (!before)
    text = fmt::format("Cost {} for x{}  ·  Baseline", quote->cost, qty);
  else {
    const auto old    = economy::ReadQuote(*before, qty);
    auto       change = old ? economy::Efficiency(*old, *quote) : std::nullopt;
    if (change)
      text = fmt::format("x{}  ·  Efficiency {:+.1f}%", qty, std::abs(*change) < .05 ? 0. : *change);
    else
      text = "Efficiency not comparable";
  }
  if (candidate)
    text = fmt::format("Possible #{}  ·  {}", candidate, text);
  result.lines[id] = std::move(text);
}

// Keep each bracket's actual prior terms. Switching the selection must not
// consume another bracket's comparison or fabricate a price/reward pair.
inline void RememberTerms(Json& row, const Json& old, uint32_t selected)
{
  const auto& before = old.at("details");
  const auto& now    = row.at("details");
  const bool  rewards =
      before.contains("rewards") && now.contains("rewards") && before.at("rewards") != now.at("rewards");
  row.erase("previous_details");
  row.erase("previous_by_quantity");
  const bool prices = before.contains("prices") && now.contains("prices") && before.at("prices") != now.at("prices");
  if (!rewards && !prices && !old.contains("previous_by_quantity") && !old.contains("previous_details"))
    return;
  Json previous = Json::object();
  auto remember = [&](uint32_t quantity) {
    const auto key = std::to_string(quantity);
    auto       a   = prices ? review::Quote(before, quantity) : Json(nullptr);
    auto       b   = prices ? review::Quote(now, quantity) : Json(nullptr);
    if (rewards || (a.is_array() && b.is_array() && a != b))
      previous[key] = before;
    else if (auto* prior = review::Entry(old, "previous_by_quantity", key))
      previous[key] = *prior;
    else if (!old.contains("previous_by_quantity") && old.contains("previous_details"))
      previous[key] = old.at("previous_details");
  };
  if (now.contains("prices") && now.at("prices").is_array())
    for (const auto& price : now.at("prices"))
      if (price.is_object() && price.contains("quantity") && price.at("quantity").is_number_integer())
        if (auto q = price.at("quantity").get<uint32_t>(); q && q != selected)
          remember(q);
  if (selected) {
    remember(selected);
    if (auto it = previous.find(std::to_string(selected)); it != previous.end())
      row["previous_details"] = *it;
  }
  if (!previous.empty())
    row["previous_by_quantity"] = std::move(previous);
}

// Build one change set per observation and retain the last distinct terms
// across identical reads. No trace ever participates in a restore decision.
inline Json Compare(Json& doc, Json& prior, Findings& findings)
{
  auto&      offers = doc.at("offers");
  auto&      loaded = doc.at("loaded");
  const bool valid  = prior.is_object() && prior["store"] == doc.at("store")
                      && (prior["version"] == 1 || prior["version"] == 2) && prior["offers"].is_object();
  if (!valid)
    prior = Json{{"offers", Json::object()}};
  auto& old  = prior["offers"];
  Json  diff = {{"at_ms", doc.at("at_ms")},  {"client", doc.at("client")}, {"complete", doc.at("complete")},
                {"changed", Json::object()}, {"added", Json::array()},     {"absent", Json::array()}};
  if (prior.contains("progress") && prior["progress"] != doc.at("progress"))
    diff["previous_progress"] = prior["progress"];
  if (!prior.contains("progress") || prior["progress"] != doc.at("progress"))
    diff["progress"] = doc.at("progress");
  using Key   = std::pair<std::string, std::string>;
  auto family = [](const Json& row) -> Key {
    return {row.value("category", ""), economy::Family(row.value("name", ""))};
  };
  std::map<Key, std::vector<std::string>> current;
  std::map<Key, size_t>                   earlier;
  for (auto& [id, row] : loaded.items())
    if (row.value("bulk_eligible", Json(nullptr)) == true)
      current[family(row)].push_back(id);
  const auto& previousLoaded = prior.contains("loaded") && prior.at("loaded").is_object() ? prior.at("loaded") : old;
  for (auto& [id, row] : previousLoaded.items())
    if (row.is_object() && row.value("bulk_eligible", Json(nullptr)) == true && !row.value("absent", false))
      ++earlier[family(row)];
  for (auto& [id, row] : offers.items()) {
    int64_t bid{};
    if (!Number(id, bid) || !row.contains("details"))
      continue;
    auto&       terms  = row["details"];
    const auto  qty    = row.value("selected", 0u);
    const Json* before = nullptr;
    auto        it     = old.find(id);
    if (it == old.end() || !it->is_object() || !it->contains("details"))
      diff["added"].push_back(id);
    else {
      auto then = economy::Terms(*it);
      auto now  = economy::Terms(row);
      if (then != now)
        diff["changed"][id] = {{"before", then}, {"after", now}};
      const auto* tracked = review::Entry(doc, "tracked", id);
      RememberTerms(row, *it, qty ? qty : tracked ? tracked->value("quantity", 0u) : 0u);

      if (row.contains("previous_details"))
        before = &row.at("previous_details");
    }
    if (qty)
      Annotate(findings, bid, terms, qty, before);
  }
  for (auto& [id, row] : old.items())
    if (row.is_object() && !loaded.contains(id) && !row.value("absent", false))
      diff["absent"].push_back(id);
  // A missing row needs its own exact historical terms. The single current
  // candidate is still a hypothesis, even with a matching category and name.
  for (auto& [id, meta] : doc.at("tracked").items()) {
    if (loaded.contains(id) || !old.contains(id) || !old[id].is_object())
      continue;
    auto& row       = old[id];
    row["absent"]   = true;
    auto        key = family(row);
    const auto& ids = current[key];
    int64_t     bid{}, other{};
    // The first snapshot may finish before the drawer opens. Carry
    // forward the observed transition, never infer one from a refresh.
    const bool unique = ids.size() == 1 && earlier[key] <= 1 && !key.second.empty();
    const bool fresh  = unique && !previousLoaded.contains(ids.front()) && !row.contains("possible_id")
                        && !old.contains(ids.front()) && previousLoaded.contains(id);
    const bool repeat = unique && !previousLoaded.contains(id) && row.value("possible_id", "") == ids.front();
    row.erase("possible_id");
    if ((fresh || repeat) && doc.at("complete") == true && Number(id, bid) && Number(ids.front(), other)
        && offers.contains(ids.front()) && row.contains("details") && offers[ids.front()].contains("details")
        && !meta.value("removed", false)) {
      auto& candidate = offers[ids.front()];
      if (!candidate.value("selected", 0u)) {
        row["possible_id"] = ids.front();
        Annotate(findings, bid, candidate.at("details"), meta.at("quantity").get<uint32_t>(), &row.at("details"),
                 other);
      }
    }
    offers[id] = std::move(row);
  }
  return diff;
}

inline bool Write(Job& job)
{
  std::error_code ec;
  fs::create_directories(job.path.parent_path(), ec);
  if (ec)
    return false;
  if (!job.result)
    return Append(job.path, job.data);
  auto path = [&](std::string_view suffix) {
    auto p = job.path;
    p.replace_extension();
    p.replace_extension(suffix);
    return p;
  };
  auto& doc = job.data;
  if (doc.at("complete") != true) {
    // Keep a cold store sample separate from the last complete comparison.
    auto        partial = Bytes(doc);
    std::string error;
    spdlog::info("[BulkSelections] Partial catalog, retaining last complete baseline");
    return partial.size() <= Limit && data_sync::ReplaceFileContents(path("partial.json"), partial, error);
  }
  auto prior = Previous(job.path);
  auto diff  = Compare(doc, prior, *job.result);
  try {
    job.result->review_items = review::Assess(doc, prior, Previous(path("matches.json")));
    review::ResolveNotices(
        job.result->review_items, doc, job.result->comparisons,
        [](std::string_view version) { return data_sync::DestinationFingerprint("claim-notice-1", version); },
        &job.result->remembered);
    spdlog::info(
        "[BulkSelections] {} review={} restorable={} warnings={}", doc.at("store").get<std::string>(),
        job.result->review_items.size(),
        std::ranges::count_if(job.result->review_items, [](auto& pair) { return pair.second.recoverable; }),
        std::ranges::count_if(job.result->review_items, [](auto& pair) { return !pair.second.warning.empty(); }));
  } catch (const Json::exception&) {
    spdlog::warn("[BulkSelections] Incomplete offer evidence, skipping recovery review");
    return false;
  }
  const auto bytes = Bytes(doc);
  if (bytes.size() > Limit)
    return false;
  std::string error;
  if (!diff["changed"].empty() || !diff["added"].empty() || !diff["absent"].empty() || diff.contains("progress")) {
    // Include every newly observed version on disk even if the offer disappears next time.
    Json initial = Json::object();
    for (auto& id : diff.at("added"))
      initial[id.get<std::string>()] = economy::Terms(doc.at("offers").at(id.get<std::string>()));
    diff["first_seen"] = std::move(initial);
    if (!Append(path("versions.jsonl"), diff))
      return false;
  }
  if (!data_sync::ReplaceFileContents(job.path, bytes, error))
    return false;
  if (!doc.at("matches").empty() && !data_sync::ReplaceFileContents(path("matches.json"), bytes, error))
    return false;
  spdlog::info("[BulkSelections] {} detailed={} added={} changed={} missing={} progress_changed={}",
               doc.at("store").get<std::string>(), doc.at("captured").get<size_t>(), diff["added"].size(),
               diff["changed"].size(), diff["absent"].size(), diff.contains("previous_progress"));
  return true;
}

struct Queue {
  std::mutex      lock;
  std::deque<Job> pending;
  bool            active{};
};
inline void Drain(Queue& q)
{
  for (;;) {
    Job job;
    {
      std::lock_guard guard(q.lock);
      if (q.pending.empty()) {
        q.active = false;
        return;
      }
      job = std::move(q.pending.front());
      q.pending.pop_front();
    }
    try {
      if (Write(job)) {
        if (job.result)
          job.result->Finish(true);
        continue;
      }
    } catch (...) {
    }
    if (job.result)
      job.result->Finish(false);
    spdlog::warn("[BulkSelections] Could not write local diagnostics");
  }
}

inline void Submit(Job job)
{
  static auto&    q = *new Queue;
  std::lock_guard guard(q.lock);
  if (q.pending.size() >= 128
      || (job.result && std::ranges::count_if(q.pending, [](auto& j) { return bool(j.result); }) >= 3)) {
    spdlog::warn("[BulkSelections] Local diagnostics queue full");
    if (job.result)
      job.result->Finish(false);
    return;
  }
  q.pending.emplace_back(std::move(job));
  if (!q.active) {
    try {
      auto task = mod_tasks::RunBackground([] { Drain(q); });
      q.active  = true;
    } catch (...) {
      q.pending.pop_back();
      throw;
    }
  }
}
inline void Event(const Scope& scope, Json doc)
{
  if (!scope.Valid())
    return;
  doc["at_ms"]  = Time();
  doc["client"] = scope.client;
  Submit({Path(scope, "events.jsonl"), std::move(doc), {}});
}
} // namespace bulk_copy::trace
