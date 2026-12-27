#pragma once

#include "fleet.h"
#include "system_alerts.h"
#include "ui.h"
#include <optional>
#include <string>

struct ToastFleetObserver : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.HUD", "ToastFleetObserver">;
};

// Owned scalars only. Missing or malformed payloads leave the native/generic notification path intact.
struct IncomingPlayerAttack {
  int64_t     fleet_id{};
  int32_t     slot{-1};
  std::string attacker, event_id;
};
std::optional<IncomingPlayerAttack> ReadIncomingPlayerAttack(Toast* toast);
// Binding readiness only; no payload read, account preference access or notification delivery.
bool IncomingPlayerAttackAvailable();

namespace system_alerts
{
struct MiningSlot : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "IMiningSlot">;
};

inline std::optional<Occupation> MiningVisit(FleetPlayerData* fleet, int64_t id)
{
  if (!fleet)
    return {};
  const auto mining = fleet->TryCall<"get_MiningData", MiningSlot*>();
  auto       root   = il2cpp::GcHandle::Strong(mining ? mining.value : nullptr);
  auto*      slot   = root.Get<MiningSlot>();
  if (!slot)
    return {};
  const auto owner = slot->TryCall<"get_DeployedFleetId", int64_t>();
  const auto key   = slot->TryCall<"get_SlotId", int64_t>();
  const auto known = slot->TryCall<"get_HasOccupyTime", bool>();
  if (!owner || owner.value != id || !key || key.value <= 0 || !known || !known.value)
    return {};
  struct UtcDate {
    uint64_t data;
  };
  static const auto* getter =
      il2cpp::detail::MethodCall<UtcDate()>::Resolve(MiningSlot::Class::Raw(), "get_OccupyTimeUtc", false);
  using DateTime = il2cpp::Class<"mscorlib", "System", "DateTime">;
  if (!getter || !il2cpp::detail::ValueClassMatches(getter->return_type, DateTime::Raw(), sizeof(int64_t)))
    return {};
  const auto date = slot->TryCall<"get_OccupyTimeUtc", UtcDate>();
  if (!date)
    return {};
  const auto since = static_cast<int64_t>(date.value.data & UINT64_C(0x3fffffffffffffff));
  return since ? std::optional<Occupation>{{key.value, since}} : std::nullopt;
}

struct Challenge : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "WaveDefenseChallenge">;
};
enum class WaveStatus : int32_t { OnGoing = 2 };
struct Defense : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "WaveDefenseData">;
};
struct WaveManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.WaveDefense", "WaveDefenseManager">;

  bool Started(WaveStarts& starts)
  {
    const auto active  = TryCall<"GetCurrentWaveDefense", Defense*>();
    auto       owner   = il2cpp::GcHandle::Strong(active ? active.value : nullptr);
    auto*      defense = owner.Get<Defense>();
    if (!defense)
      return false;
    const auto status = defense->TryCall<"get_Status", WaveStatus>();
    if (!status || status.value != WaveStatus::OnGoing)
      return false;
    const auto data      = defense->TryCall<"get_OngoingChallenge", Challenge*>();
    auto       game      = il2cpp::GcHandle::Strong(data ? data.value : nullptr);
    auto*      challenge = game.Get<Challenge>();
    if (!challenge)
      return false;
    const auto id   = challenge->TryCall<"get_Id", int64_t>();
    const auto wave = challenge->TryCall<"get_CurrentWave", int32_t>();
    return id && wave && starts.Accept(id.value, wave.value);
  }
};
} // namespace system_alerts
