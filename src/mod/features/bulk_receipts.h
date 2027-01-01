#pragma once
#include "features/bulk_cooldowns.h"
#include "features/bulk_probe.h"
#include "features/bulk_trace.h"
#include "features/features.h"
#include "frame.h"
#include <il2cpp/hook.h>

// Observe the game's own request and grant lifecycle. A submitted cost is
// not proof of a debit, and successful submission is not a delivered reward.
namespace bulk_copy
{
inline Scope CurrentScope(std::string key)
{
  auto user = shop_choices::User();
  if (user.empty())
    return {};
  return {data_sync::DestinationFingerprint(File::Config(), user), shop_choices::Version(), std::move(key)};
}
} // namespace bulk_copy
namespace bulk_copy::receipts
{
using probe::Json;
using probe::Object;
using namespace shop_choices;
using Container =
    il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimsDataContainer">;
struct Claim : Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimData">;
};
enum class Request : int32_t { Succeeded = 2 };
using Clock = std::chrono::steady_clock;
struct Receipt {
  il2cpp::GcHandle claim;
  Scope            scope;
  Json             request;
  cooldowns::Capture timers;
  Clock::time_point  next_check = Clock::now() + std::chrono::milliseconds(200);
  Clock::time_point  expires    = Clock::now() + std::chrono::seconds(60);
};
inline thread_local bool game_thread{};
// Only outstanding timer candidates keep a managed claim alive. Release on
// completion, timeout, disable or session reset. No IDs or bodies are copied.
inline auto& Active()
{
  static auto& active = *new std::vector<Receipt>;
  return active;
}

inline Json GrantedItem(Object* item)
{
  return {{"type", probe::Value<"get_Type", int32_t>(item)},
          {"count", probe::Value<"get_Count", int64_t>(item)},
          {"item", probe::Child<"get_Params">(item, [](Object* params) -> Json {
             return {{"ref", probe::Value<"get_RefId", int64_t>(params)},
                     {"amount", probe::Value<"get_Amount", int64_t>(params)},
                     {"level", probe::Value<"get_Level", int32_t>(params)}};
           })}};
}
inline Json Orders(Claim* claim)
{
  return probe::List<"get_Orders">(claim, [](Object* order) -> Json {
    return {{"items",
             probe::List<"get_OrderItems">(order,
                                           [](Object* item) -> Json {
                                             return {{"bundle", probe::Value<"get_BundleId", uint32_t>(item)},
                                                     {"version", probe::Value<"get_BundleVersion", uint32_t>(item)},
                                                     {"content", probe::Child<"get_Content">(item, probe::Content)}};
                                           })},
            {"grant", probe::Child<"get_Grant">(order, [](Object* grant) -> Json {
               return {{"state", probe::Value<"get_State", int32_t>(grant)},
                       {"requires_sync", probe::Value<"get_RequiresSync", bool>(grant)},
                       {"delta", probe::Child<"get_Delta">(grant, [](Object* delta) -> Json {
                          return probe::List<"get_Notifications">(delta, [](Object* notification) -> Json {
                            return probe::Child<"get_PlatformChestParams">(notification, [](Object* params) -> Json {
                              return probe::List<"get_ChestsContents">(params, [](Object* chest) -> Json {
                                return probe::List<"get_Items">(chest, GrantedItem);
                              });
                            });
                          });
                        })}};
             })}};
  });
}

// Read only order identity and creation time before the separate, budgeted
// deep reward probe. A truncated reward tree must not hide a complete receipt.
inline Json OrderTimes(Claim* claim)
{
  probe::ReadLimit budget(1024, std::chrono::steady_clock::now() + std::chrono::milliseconds(2));
  auto             rows = probe::List<"get_Orders">(claim, [](Object* order) -> Json {
    auto created = cooldowns::Timestamp<"get_Created">(order);
    return {{"created_ms", created.value_or(0)},
            {"items", probe::List<"get_OrderItems">(order, [](Object* item) -> Json {
               return {{"bundle", probe::Value<"get_BundleId", uint32_t>(item)},
                       {"version", probe::Value<"get_BundleVersion", uint32_t>(item)}};
             })}};
  });
  return budget.truncated ? Json(nullptr) : std::move(rows);
}

inline void Start(Claim* claim)
{
  if (!game_thread || ModSessionSuspended() || !claim)
    return;
  auto section = Hub::CurrentSection();
  if (!shop_choices::Refinery(section) && section != SectionID::Shop_MainFactions)
    return;
  auto* manager = Manager::Existing();
  if (!manager)
    return;
  auto scope = CurrentScope(std::string(section == SectionID::Shop_MainFactions ? Factions : bulk_copy::Refinery));
  if (!scope.Valid())
    return;
  // The receipt hooks can install independently of the quantity widgets.
  // Never arm a cooldown watch when its in-game switch is unavailable.
  const bool record = Config::Get().ui.show_refinery_pulls && FeatureInstalled("RefineryPulls", true);
  const auto         started = trace::Time();
  const auto         until   = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
  cooldowns::Capture timers;
  bool valid = true;
  auto items = probe::List<"get_ClaimItems">(claim, [&](Object* item) -> Json {
    auto bundle   = item->TryCall<"get_Bundle", Bundle*()>();
    auto quantity = item->TryCall<"get_Quantity", uint32_t()>();
    if (!bundle || !bundle.value || !quantity || !quantity.value
        || !manager->CheckStore(bundle.value, scope.key).value) {
      valid = false;
      return nullptr;
    }
    auto id = bundle.value->TryCall<"get_BundleId", int64_t()>();
    if (!id || id.value <= 0) {
      valid = false;
      return nullptr;
    }
    if (record) {
      // A second purchase supersedes an unresolved timer for the same offer.
      std::erase_if(cooldowns::Queue(), [&](const auto& entry) {
        return entry.second.scope == scope && entry.second.purchase.id == id.value;
      });
      if (std::chrono::steady_clock::now() < until)
        timers.Before(bundle.value, id.value, quantity.value, started);
      else
        ++timers.unknown;
    }
    return {{"bundle", id.value}, {"quantity", quantity.value}};
  });
  if (!valid || !items.is_array() || items.empty()
      || std::ranges::any_of(items, [](const Json& v) { return v.is_null(); })) {
    if (record)
      spdlog::info("[PullCooldown] {} skipped=unreadable_request", scope.key);
    return;
  }
  auto costs  = probe::List<"get_ResourceCosts">(claim, [](Object* entry) -> Json {
    return probe::Child<"get_Cost">(entry, [](Object* resource) -> Json {
      return {{"resource", probe::Value<"get_ID", int64_t>(resource)},
              {"amount", probe::Value<"get_Amount", int64_t>(resource)}};
    });
  });
  auto handle = timers.candidates.empty() ? il2cpp::GcHandle::Weak(claim) : il2cpp::GcHandle::Strong(claim);
  if (!handle) {
    if (record)
      spdlog::warn("[PullCooldown] {} skipped=claim_handle", scope.key);
    return;
  }
  auto& active = Active();
  std::erase_if(active, [&](const auto& r) { return !r.claim.Get() || r.claim.Get() == claim; });
  if (active.size() >= 64) {
    if (!active.front().timers.candidates.empty())
      spdlog::warn("[PullCooldown] Pending claim limit reached");
    active.erase(active.begin());
  }
  active.push_back({std::move(handle),
                    std::move(scope),
                    {{"started_ms", started}, {"items", std::move(items)}, {"requested_costs", std::move(costs)}},
                    std::move(timers)});
  if (record) {
    const auto& r = active.back();
    spdlog::info("[PullCooldown] {} requested={} candidates={} other={} unknown={}", r.scope.key,
                 r.request.at("items").size(), r.timers.candidates.size(), r.timers.other, r.timers.unknown);
  }
}
inline void Publish(Claim* claim, const Receipt& receipt, const Json& state, const Json& grant, bool finished)
{
  auto doc                 = receipt.request;
  doc["event"]             = finished ? "claim_finished" : "claim_request";
  doc["request_state"]     = state;
  doc["acquisition_state"] = grant;
  doc["rewarded_orders"]   = probe::Value<"get_RewardedOrderCount", int32_t>(claim);
  // Preserve the early request outcome, but collect the nested grants once
  // at settlement, when both the order and acquisition state are final.
  if (finished && state == int(Request::Succeeded)) {
    probe::ReadLimit budget(4096, std::chrono::steady_clock::now() + std::chrono::milliseconds(2));
    doc["orders"] = Orders(claim);
    if (budget.truncated) {
      doc["orders"]           = nullptr;
      doc["orders_truncated"] = true;
    }
  }
  spdlog::info("[BulkSelections] {} {} items={} request={} acquisition={}", receipt.scope.key,
               finished ? "finish" : "result", doc.at("items").size(), state.dump(), grant.dump());
  trace::Event(receipt.scope, std::move(doc));
}

enum class Signal { kResult, kRemoved, kCheck };

inline void ObserveResult(Claim* claim, Signal signal)
{
  if (!game_thread || ModSessionSuspended() || !claim)
    return;
  auto& active = Active();
  auto  it     = std::ranges::find_if(active, [&](auto& r) { return r.claim.Get() == claim; });
  if (it == active.end())
    return;
  if (CurrentScope(it->scope.key) != it->scope) {
    active.erase(it);
    return;
  }
  const auto state = probe::Value<"get_RequestState", int32_t>(claim);
  const auto grant = probe::Value<"get_RewardAcquisitionState", int32_t>(claim);
  if (signal == Signal::kResult) {
    Publish(claim, *it, state, grant, false);
    return;
  }
  const bool settled = cooldowns::Settled(state, grant);
  if (signal == Signal::kCheck && !settled)
    return;

  // A removal callback and the frame check can see the same purchase.
  // Consume the observation once, keeping the handle until all reads finish.
  auto receipt = std::move(*it);
  active.erase(it);
  if (!receipt.timers.candidates.empty() && Config::Get().ui.show_refinery_pulls) {
    const auto source = signal == Signal::kRemoved ? "removed" : "frame";
    if (settled) {
      const auto finished = trace::Time();
      const auto orders   = OrderTimes(claim);
      spdlog::info("[PullCooldown] {} settled={} orders={}", receipt.scope.key, source, orders.size());
      receipt.timers.Finish(receipt.scope, receipt.request, orders, finished);
    } else
      spdlog::info("[PullCooldown] {} skipped=unsettled request={} acquisition={}", receipt.scope.key, state.dump(),
                   grant.dump());
  }
  Publish(claim, receipt, state, grant, true);
}

// An off-thread callback cannot read the store. Check one outstanding
// candidate on the game thread, independent of the rewards presentation.
inline void Tick()
{
  auto& active = Active();
  if (active.empty())
    return;
  const auto now     = Clock::now();
  const bool enabled = Config::Get().ui.show_refinery_pulls;
  std::erase_if(active, [&](const Receipt& r) {
    const bool watching = !r.timers.candidates.empty();
    if (watching && enabled && now >= r.expires)
      spdlog::info("[PullCooldown] {} skipped=receipt_timeout", r.scope.key);
    return now >= r.expires || (watching && !enabled);
  });
  for (auto& r : active) {
    if (r.timers.candidates.empty() || r.next_check > now)
      continue;
    r.next_check = now + std::chrono::milliseconds(250);
    ObserveResult(r.claim.Get<Claim>(), Signal::kCheck);
    return;
  }
}
inline bool ShopClaimsDataContainer_TryCreateClaim_Hook(auto original, Object* _this, Claim* claim)
{
  const bool accepted = original(_this, claim);
  try {
    if (accepted)
      Start(claim);
  } catch (...) {
    spdlog::warn("[PullCooldown] Claim observation failed");
  }
  return accepted;
}
inline bool ShopClaimsDataContainer_TryRecordClaimResult_Hook(auto original, Object* _this, Claim* claim, Request state)
{
  const bool accepted = original(_this, claim, state);
  try {
    if (accepted)
      ObserveResult(claim, Signal::kResult);
  } catch (...) {
    spdlog::warn("[PullCooldown] Unable to read purchase result");
  }
  return accepted;
}
inline bool ShopClaimsDataContainer_TryRemoveActiveClaim_Hook(auto original, Object* _this, Claim* claim)
{
  const bool removed = original(_this, claim);
  try {
    if (removed)
      ObserveResult(claim, Signal::kRemoved);
  } catch (...) {
    spdlog::warn("[PullCooldown] Unable to read completed purchase");
  }
  return removed;
}
inline bool Install()
{
  il2cpp::HookSet hooks("ClaimReceipts");
  // The shared registration runs before either purchase path submits. Small
  // property setters such as Initialise may be inlined by the client.
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Container::Method<bool(Claim*)>("TryCreateClaim")),
                  ShopClaimsDataContainer_TryCreateClaim_Hook);
  // The service can remove a successful claim directly, bypassing
  // TryFinishClaim. Both paths use the same container before cleanup.
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Container::Method<bool(Claim*, Request)>("TryRecordClaimResult")),
                  ShopClaimsDataContainer_TryRecordClaimResult_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Container::Method<bool(Claim*)>("TryRemoveActiveClaim")),
                  ShopClaimsDataContainer_TryRemoveActiveClaim_Hook);
  return hooks.Commit();
}
} // namespace bulk_copy::receipts
