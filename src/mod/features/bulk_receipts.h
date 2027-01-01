#pragma once
#include "features/bulk_cooldowns.h"
#include "features/bulk_probe.h"
#include "features/bulk_trace.h"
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
using Service = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Content", "ShopClaimsService">;
enum class Request : int32_t { Succeeded = 2 };
struct Receipt {
  il2cpp::GcHandle claim;
  Scope            scope;
  Json             request;
  cooldowns::Capture timers;
};
inline thread_local bool game_thread{};
// Bounded weak identities, never claim/order IDs or request bodies.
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
  const bool         record  = Config::Get().ui.show_refinery_pulls;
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
  if (record)
    spdlog::info("[PullCooldown] {} requested={} candidates={} other={} unknown={}", scope.key, items.size(),
                 timers.candidates.size(), timers.other, timers.unknown);
  auto costs  = probe::List<"get_ResourceCosts">(claim, [](Object* entry) -> Json {
    return probe::Child<"get_Cost">(entry, [](Object* resource) -> Json {
      return {{"resource", probe::Value<"get_ID", int64_t>(resource)},
              {"amount", probe::Value<"get_Amount", int64_t>(resource)}};
    });
  });
  auto handle = il2cpp::GcHandle::Weak(claim);
  if (!handle)
    return;
  auto& active = Active();
  std::erase_if(active, [&](const auto& r) { return !r.claim.Get() || r.claim.Get() == claim; });
  if (active.size() >= 64)
    active.erase(active.begin());
  active.push_back({std::move(handle),
                    std::move(scope),
                    {{"started_ms", started}, {"items", std::move(items)}, {"requested_costs", std::move(costs)}},
                    std::move(timers)});
}
inline void ObserveResult(Claim* claim, bool finished)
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
  auto state               = probe::Value<"get_RequestState", int32_t>(claim);
  auto grant               = probe::Value<"get_RewardAcquisitionState", int32_t>(claim);
  auto doc                 = it->request;
  doc["event"]             = finished ? "claim_finished" : "claim_request";
  doc["request_state"]     = state;
  doc["acquisition_state"] = grant;
  doc["rewarded_orders"]   = probe::Value<"get_RewardedOrderCount", int32_t>(claim);
  if (finished && !it->timers.candidates.empty() && Config::Get().ui.show_refinery_pulls) {
    if (cooldowns::Settled(state, grant)) {
      const auto settled = trace::Time();
      it->timers.Finish(it->scope, it->request, OrderTimes(claim), settled);
    } else
      spdlog::info("[PullCooldown] {} skipped=unsettled request={} acquisition={}", it->scope.key, state.dump(),
                   grant.dump());
  }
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
  spdlog::info("[BulkSelections] {} {} items={} request={} acquisition={}", it->scope.key,
               finished ? "finish" : "result", doc.at("items").size(), state.dump(), grant.dump());
  trace::Event(it->scope, std::move(doc));
  if (finished)
    active.erase(it);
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
inline void Complete(auto original, Claim* claim, Request state)
{
  original(claim, state);
  try {
    ObserveResult(claim, false);
  } catch (...) {
  }
}
inline bool Finish(auto original, Object* service, Claim* claim)
{
  const auto finished = original(service, claim);
  try {
    if (finished)
      ObserveResult(claim, true);
  } catch (...) {
  }
  return finished;
}
inline bool Install()
{
  il2cpp::HookSet hooks("ClaimReceipts");
  // The shared registration runs before either purchase path submits. Small
  // property setters such as Initialise may be inlined by the client.
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Container::Method<bool(Claim*)>("TryCreateClaim")),
                  ShopClaimsDataContainer_TryCreateClaim_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Claim::Class::Method<void(Request)>("MarkRequestCompleted")), Complete);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Service::Method<bool(Claim*)>("TryFinishClaim")), Finish);
  return hooks.Commit();
}
} // namespace bulk_copy::receipts
