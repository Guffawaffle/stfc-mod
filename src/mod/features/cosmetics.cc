// [ui] new_cosmetics_first: the avatar, frame and player title tabs list the items that show the game's "new" marker
// first, each group in the game's own order. The lists are ordered once, when the screen opens, so an item stays in
// place when its marker clears while the screen is open.

#include "config.h"
#include "features/features.h"

#include "game/cosmetics.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>

#include <cstdint>
#include <vector>

namespace
{
// --- Ordering ---

bool CosmeticIsNew(NewFlagsManager* flags, UserCosmeticContext* item)
{
  if (!item)
    return false;
  const auto id = item->NewFlagID();
  if (id < 0)
    return false;
  bool is_new = false;
  return flags->IsKnown(NewFlagType::InventoryItemCosmetics, id, is_new) && is_new;
}

// Moves the new items of `list` to its front, keeping the order within both groups. The items are read from a managed
// copy, which keeps each one referenced while the list is rewritten. True when an item moved.
bool MoveNewCosmeticsFirst(il2cpp::List<UserCosmeticContext*>* list, NewFlagsManager* flags)
{
  const int32_t count = list ? list->Count() : 0;
  auto          copy  = count > 1 ? il2cpp::GcHandle::Strong(list->GetRange(0, count)) : il2cpp::GcHandle{};
  auto*         items = copy.Get<il2cpp::List<UserCosmeticContext*>>();
  if (!items)
    return false;
  std::vector<UserCosmeticContext*> fresh;
  std::vector<UserCosmeticContext*> rest;
  bool                              moved = false;
  for (auto* item : il2cpp::Items(items)) {
    if (CosmeticIsNew(flags, item)) {
      moved = moved || !rest.empty();
      fresh.push_back(item);
    } else {
      rest.push_back(item);
    }
  }
  if (!moved)
    return false;
  int32_t index = 0;
  for (auto* item : fresh)
    list->Set(index++, item);
  for (auto* item : rest)
    list->Set(index++, item);
  return true;
}

// --- Hooks ---

// The section director fills the context each time the screen opens, before the screen binds it.
void PlayerAvatarsSelectionContext_Populate_Hook(auto original, PlayerAvatarsSelectionContext* _this,
                                                 Il2CppObject* avatars, Il2CppObject* frames,
                                                 Il2CppObject* player_titles, Il2CppObject* default_frame,
                                                 Il2CppObject* default_player_title, Il2CppObject* user_profile)
{
  original(_this, avatars, frames, player_titles, default_frame, default_player_title, user_profile);
  if (!Config::Get().ui.new_cosmetics_first)
    return;
  auto  flags_root = il2cpp::GcHandle::Strong(NewFlagsManager::Existing());
  auto* flags      = flags_root.Get<NewFlagsManager>();
  if (!flags)
    return;
  auto selection = il2cpp::GcHandle::Strong(_this->Selection());
  bool moved     = false;
  for (auto* list : il2cpp::Items(selection.Get<PlayerAvatarsSelectionContext::SelectionArray>()))
    moved = MoveNewCosmeticsFirst(list, flags) || moved;
  // The equipped item is found by position, so its position is read again from the new order.
  if (moved)
    _this->UpdateIndices();
}

bool InstallNewCosmeticsFirst()
{
  il2cpp::HookSet hooks("NewCosmeticsFirst");
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(
          PlayerAvatarsSelectionContext::Class::Method<PlayerAvatarsSelectionContext::PopulateSignature>("Populate")),
      PlayerAvatarsSelectionContext_Populate_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kNewCosmeticsFirst{"NewCosmeticsFirst", &Config::Patches::cosmeticsorthooks, InstallNewCosmeticsFirst};
