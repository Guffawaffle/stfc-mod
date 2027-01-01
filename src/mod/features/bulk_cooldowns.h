#pragma once
#include "config.h"
#include "features/bulk_probe.h"
#include "features/bulk_trace.h"
#include "features/pull_cooldowns.h"
#include "game/native_datetime.h"

namespace bulk_copy::cooldowns
{
using probe::Object;
using pull_cooldowns::Awards;
using pull_cooldowns::Candidates;
using pull_cooldowns::Json;
using pull_cooldowns::Millis;
using pull_cooldowns::Purchase;
using pull_cooldowns::Settled;
using pull_cooldowns::Window;
using Clock = std::chrono::steady_clock;

template <il2cpp::Name Getter> inline std::optional<int64_t> Timestamp(Object* owner)
{
  auto stamp = owner->TryCall<Getter, Object*()>();
  if (!stamp)
    return {};
  if (!stamp.value)
    return 0;
  Object* time    = stamp.value;
  auto    seconds = time->TryCall<"get_Seconds", int64_t()>();
  auto    nanos   = time->TryCall<"get_Nanos", int32_t()>();
  if (!seconds || !nanos)
    return {};
  return Millis(seconds.value, nanos.value);
}

inline std::optional<Window> ReadWindow(Bundle* bundle)
{
  auto details = bundle->TryCall<"get_OfferDetails", Object*()>();
  if (!details || !details.value)
    return {};
  auto configured = details.value->TryCall<"get_CooldownConfigured", bool()>();
  if (!configured)
    return {};
  if (!configured.value)
    return Window{};
  auto count  = details.value->TryCall<"get_ValidCount", int32_t()>();
  auto active = bundle->TryCall<"get_HasActiveCooldown", bool()>();
  auto opens  = Timestamp<"get_ValidFromTimestamp">(details.value);
  if (!count || !active || !opens)
    return {};
  return Window{true, active.value, count.value, *opens};
}

inline Json Price(Bundle* bundle, uint32_t quantity)
{
  probe::ReadLimit budget(96);
  auto             prices = probe::Prices(bundle);
  if (budget.truncated || !prices.is_array())
    return nullptr;
  // The game represents some free offers with no cost tiers.
  if (prices.empty())
    return quantity == 1 ? Json::array() : Json(nullptr);
  return review::Quote({{"prices", std::move(prices)}}, quantity);
}

inline std::optional<int64_t> TimerDeadline(Bundle* bundle)
{
  auto timer = bundle->TryCall<"get_CooldownTimerData", Object*()>();
  if (!timer || !timer.value)
    return {};
  auto due = timer.value->TryCall<"get_DueTime", game_time::DateTime()>();
  return due ? pull_cooldowns::UtcMillis(due.value.data) : std::nullopt;
}

struct Watch {
  Scope             scope;
  Purchase          purchase;
  Clock::time_point expires;
  unsigned          tries{};
};
inline auto& Queue()
{
  static auto& pending = *new std::multimap<Clock::time_point, Watch>;
  return pending;
}

inline void Write(const Watch& watch, std::string_view state, int64_t now, int64_t opens = 0)
{
  const auto& p   = watch.purchase;
  Json        doc = {{"event", state},
                     {"at_ms", now},
                     {"client", watch.scope.client},
                     {"store", watch.scope.key},
                     {"bundle", p.id},
                     {"version", p.award.version},
                     {"quantity", p.offer.quantity},
                     {"price", p.offer.price},
                     {"started_ms", p.started},
                     {"finished_ms", p.finished},
                     {"order_ms", p.award.created}};
  if (opens) {
    doc["opens_ms"]    = opens;
    doc["interval_ms"] = opens - p.award.created;
  }
  trace::Submit({trace::Path(watch.scope, "cooldowns.jsonl"), std::move(doc), {}});
}

struct Capture {
  Candidates candidates;
  unsigned   unknown{}, other{};
  void       Before(Bundle* bundle, int64_t id, uint32_t quantity, int64_t started)
  {
    auto window = ReadWindow(bundle);
    if (!window) {
      ++unknown;
      return;
    }
    if (!window->Ready(started)) {
      ++other;
      return;
    }
    auto price = Price(bundle, quantity);
    if (!price.is_array()) {
      ++unknown;
      return;
    }
    candidates.emplace(id, pull_cooldowns::Offer{quantity, std::move(price), window->opens});
  }

  void Finish(const Scope& scope, const Json& request, const Json& orders, int64_t finished)
  {
    Awards     matched;
    const auto started = request.at("started_ms").get<int64_t>();
    auto       reason  = pull_cooldowns::Match(request.at("items"), orders, started, finished, matched);
    if (!reason.empty()) {
      spdlog::info("[PullCooldown] {} skipped={} candidates={}", scope.key, reason, candidates.size());
      return;
    }
    const auto now    = Clock::now();
    size_t     queued = 0;
    for (auto& [id, offer] : candidates) {
      auto& pending = Queue();
      if (pending.size() >= 256) {
        spdlog::warn("[PullCooldown] Queue full. Skipping remaining offers.");
        break;
      }
      Watch watch{scope, {id, std::move(offer), matched.at(id), started, finished}, now + std::chrono::minutes(15)};
      Write(watch, "awarded", finished);
      pending.emplace(now, std::move(watch));
      ++queued;
    }
    spdlog::info("[PullCooldown] {} awarded={} waiting={}", scope.key, matched.size(), queued);
  }
};

// Accept either the lookup result or the actual category entry. The two
// can be refreshed at different times. Both have passed ID and store checks.
inline bool ObserveDeadline(const Watch& watch, Bundle* item, std::string_view source, bool diagnose)
{
  const auto& p      = watch.purchase;
  auto        window = item ? ReadWindow(item) : std::nullopt;
  auto        reason = item ? "window" : "lookup";
  if (window && window->configured && window->active && !window->count) {
    // A timer may already be running before the offer's timestamp changes.
    // Never infer a deadline from the remaining text or a local clock.
    if (window->opens <= std::max(p.award.created, p.offer.previous)) {
      if (auto due = TimerDeadline(item)) {
        window->opens = *due;
        source        = "timer";
      }
    }
    const auto price = Price(item, p.offer.quantity);
    const auto at    = trace::Time();
    if (auto duration = Interval(p, *window, price)) {
      Write(watch, "observed", at, window->opens);
      spdlog::info("[PullCooldown] {} bundle={} quantity={} interval_ms={} seen_after_ms={} source={}", watch.scope.key,
                   p.id, p.offer.quantity, *duration, at - p.finished, source);
      return true;
    }
    if (price.is_array() && price != p.offer.price) {
      Write(watch, "price_changed", at);
      return true;
    }
    reason = price.is_array() ? "deadline" : "price";
  }
  if (diagnose)
    spdlog::info("[PullCooldown] {} bundle={} waiting_for={} source={} active={} count={} opens_ms={}", watch.scope.key,
                 p.id, reason, source, window && window->active, window ? window->count : -1, window ? window->opens : 0);
  return false;
}

// Piggyback on the existing, scoped catalog walk. No extra walk, retained
// bundle or per-frame scan of the store while a receipt is outstanding.
inline void OnOffer(const Scope& scope, int64_t id, Bundle* item)
{
  auto& pending = Queue();
  if (pending.empty() || !Config::Get().ui.show_refinery_pulls)
    return;
  auto it = std::ranges::find_if(pending, [&](const auto& entry) {
    return entry.second.purchase.id == id && entry.second.scope == scope;
  });
  if (it != pending.end() && Clock::now() < it->second.expires && ObserveDeadline(it->second, item, "category", false))
    pending.erase(it);
}

// The store may publish the new deadline before or after settlement. Only
// revisit the awarded IDs, with bounded work and no retained managed objects.
inline void Tick(auto current_scope)
{
  auto& pending = Queue();
  auto  now     = Clock::now();
  if (pending.empty())
    return;
  if (!Config::Get().ui.show_refinery_pulls) {
    pending.clear();
    return;
  }
  if (pending.begin()->first > now)
    return;
  const auto section = Hub::CurrentSection();
  auto*      shop    = shop_choices::Manager::Existing();
  for (int reads = 0; reads < 4 && !pending.empty() && pending.begin()->first <= now; ++reads) {
    if (reads && Clock::now() - now >= std::chrono::microseconds(750))
      break;
    auto        entry = pending.extract(pending.begin());
    auto&       watch = entry.mapped();
    const auto& p     = watch.purchase;
    if (current_scope(watch.scope.key) != watch.scope) {
      spdlog::info("[PullCooldown] {} bundle={} skipped=scope_changed", watch.scope.key, p.id);
      continue;
    }
    if (now >= watch.expires) {
      Write(watch, "expired", trace::Time());
      spdlog::info("[PullCooldown] {} bundle={} no verified deadline", watch.scope.key, p.id);
      continue;
    }
    if (shop
        && (watch.scope.key == Factions ? section == SectionID::Shop_MainFactions : shop_choices::Refinery(section))) {
      if (ObserveDeadline(watch, shop->Find(p.id, watch.scope.key), "lookup", watch.tries == 4 || watch.tries == 11))
        continue;
    }
    auto delay = watch.tries < 4 ? 250 : watch.tries < 12 ? 2000 : 15000;
    ++watch.tries;
    entry.key() = now + std::chrono::milliseconds(delay);
    pending.insert(std::move(entry));
  }
}
} // namespace bulk_copy::cooldowns
