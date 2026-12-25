#pragma once

// Read-only supplements to the server records. Use existing game services on the main thread.
#include "spec_service.h"

#include <optional>

namespace account_export
{
struct Loyalty : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Loyalty", "LoyaltyManager">;
};
struct SkillParams : il2cpp::Object {
  using Class =
      il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "SelectableSkillSlotSpecParams">;
};
struct SlotSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "SlotSpec">;
};

struct Tiers {
  std::optional<int32_t> syndicate, emerald;
};

inline Tiers CurrentTiers()
{
  Tiers      details;
  const auto singleton = settings_binding::ExistingSingleton<Loyalty>();
  auto       loyalty   = il2cpp::GcHandle::Strong(singleton ? singleton.value : nullptr);
  if (loyalty) {
    auto*      manager = loyalty.Get<Loyalty>();
    const auto tier    = manager->TryCall<"GetCurrentTierNumber", int32_t(bool)>(false);
    if (tier && tier.value >= 0)
      details.syndicate = tier.value;
    const auto alliance = manager->TryCall<"GetCurrentTierNumber", int32_t(bool)>(true);
    if (alliance && alliance.value >= 0)
      details.emerald = alliance.value;
  }
  return details;
}

// A selectable skill slot refers to its commander through its spec. Retry missing specs on a later frame.
inline std::optional<int64_t> SkillOwner(SpecService* specs, int64_t id)
{
  const auto slot = specs->TryCall<"GetSlotSpec", SlotSpec*(int64_t)>(id);
  auto       held = il2cpp::GcHandle::Strong(slot ? slot.value : nullptr);
  if (!held)
    return std::nullopt;
  const auto params   = held.Get<SlotSpec>()->TryCall<"get_SelectableSkillSlotSpecParams", SkillParams*>();
  auto       selected = il2cpp::GcHandle::Strong(params ? params.value : nullptr);
  if (!selected)
    return std::nullopt;
  const auto officer = selected.Get<SkillParams>()->TryCall<"get_OfficerId", int64_t>();
  if (officer && officer.value)
    return officer.value;
  return std::nullopt;
}
} // namespace account_export
