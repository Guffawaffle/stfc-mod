#include "game/card_details.h"
#include "features/features.h"
#include "features/settings_dialog.h"
#include "frame.h"

#include <algorithm>
#include <il2cpp/hook.h>
#include <vector>

namespace card_details
{
namespace
{
  // The native lists recycle widgets, including between popup types. Track only visible
  // decorations. Invalidate on release or a new binding, never by item index or a frame scan.
  struct Decoration {
    il2cpp::GcHandle owner, object;
    std::string      key;
  };
  using Decorations = std::vector<Decoration>;
  auto& cards       = *new Decorations;
  auto& rows        = *new Decorations;
  void  Discard(unity::GameObject* object)
  {
    if (unity::Alive(object)) {
      object->SetActive(false);
      unity::Destroy(object);
    }
  }
  void Remove(Decorations& live, il2cpp::Object* owner)
  {
    std::erase_if(live, [&](const Decoration& d) {
      if (d.owner.Get() && d.owner.Get() != owner)
        return false;
      Discard(d.object.Get<unity::GameObject>());
      return true;
    });
  }

  void Refresh(Decorations& live, il2cpp::Object* owner, std::string key, auto create)
  {
    auto       matching = std::ranges::find_if(live, [&](const Decoration& d) { return d.owner.Get() == owner; });
    const bool found    = matching != live.end();
    auto       update   = Rebind(found ? std::string_view(matching->key) : std::string_view{},
                                 found && unity::Alive(matching->object.template Get<unity::GameObject>()), key);
    if (update == Change::Keep)
      return;
    if (found)
      Remove(live, owner);
    if (update == Change::Clear)
      return;
    if (auto* object = create(key)) {
      Decoration d{il2cpp::GcHandle::Weak(owner), il2cpp::GcHandle::Weak(object), std::move(key)};
      if (d.owner && d.object)
        live.push_back(std::move(d));
      else
        Discard(object);
    }
  }

  unity::GameObject* CountLabel(Card* card, const std::string& value)
  {
    auto* art    = card->Field<"_imageSelector", ImageSelector*>();
    auto* image  = unity::Alive(art) ? art->Target() : nullptr;
    auto* name   = card->Field<"_nameTextLocalizer", TextLocalizer*>();
    auto* target = unity::Alive(name) ? name->Target() : nullptr;
    auto* label  = target ? target->As<unity::TMP_Text>() : nullptr;
    if (!unity::Alive(image) || !unity::Alive(label) || !label->font())
      return nullptr;
    // Stay inside the artwork, clear of the native footer/progress and name.
    constexpr unity::Vector2 size{96, 22};
    auto*                    object = AddDialogPart(image->transform(), "CommunityMod_HavenShards", size, {});
    auto*                    bg     = AddDialogImage(object, {.03f, .10f, .16f, .88f});
    auto*                    rect   = bg ? object->GetComponent<unity::RectTransform>() : nullptr;
    auto*                    text =
        rect ? AddDialogText(rect, "Shards", label->font(), 16, size, {}, unity::TMP_Text::Alignment::Center) : nullptr;
    if (!text) {
      Discard(object);
      return nullptr;
    }
    bg->SetRaycastTarget(false);
    rect->Place({.5f, 0}, {.5f, 0}, {.5f, 0}, size, {0, 3});
    text->SetText(value);
    if (text->GetPreferredValues(1000, 30).x > size.x - 4) {
      text->SetFontSize(13);
      if (text->GetPreferredValues(1000, 30).x > size.x - 4) {
        Discard(object);
        return nullptr;
      }
    }
    return object;
  }

  void Data(auto original, Card* card)
  {
    original(card);
    if (ModSessionSuspended())
      return;
    Roots      roots;
    const auto context = card->TryCall<"get_Context", PlanetaryBaseBuildingData*>();
    auto       label   = context && roots.Keep(context.value) ? Count(context.value, roots) : std::string{};
    Refresh(cards, card, std::move(label), [card](const auto& value) { return CountLabel(card, value); });
  }
  void Unbind(auto original, Card* card)
  {
    Remove(cards, card);
    original(card);
  }

  unity::GameObject* Icon(Row* row, const std::string& identifier)
  {
    auto* widget    = row->Field<"_inventoryWidget", il2cpp::Object*>();
    auto* component = widget ? widget->As<unity::Component>() : nullptr;
    if (!unity::Alive(component))
      return nullptr;
    // Inset in the inventory art. Never change the native item, label, price or click area.
    constexpr unity::Vector2 size{30, 30};
    auto*                    object = AddDialogPart(component->transform(), "CommunityMod_ConversionResult", size, {});
    if (!object)
      return nullptr;
    object->SetActive(false);
    auto* image    = AddDialogImage(object, {1, 1, 1, 1});
    auto* selector = image ? object->AddComponent<ImageSelector>() : nullptr;
    auto* rect     = selector ? object->GetComponent<unity::RectTransform>() : nullptr;
    if (!rect) {
      Discard(object);
      return nullptr;
    }
    rect->Place({1, 0}, {1, 0}, {1, 0}, size, {-2, 2});
    image->SetRaycastTarget(false);
    image->SetPreserveAspect(true);
    if (!selector->TryCall<"set_Identifier", void(Il2CppString*)>(il2cpp::NewString(identifier))) {
      Discard(object);
      return nullptr;
    }
    object->SetActive(true);
    if (selector->Target() != image) {
      Discard(object);
      return nullptr;
    }
    return object;
  }

  void RowData(auto original, Row* row)
  {
    original(row);
    if (ModSessionSuspended())
      return;
    const auto context = row->TryCall<"get_Context", PopupItem*>();
    auto*      entry   = context ? context.value : nullptr;
    const auto converter =
        entry ? entry->TryCall<"get_IsArtifactShardsConversion", bool>() : il2cpp::CallResult<bool>{};
    if (!converter || !converter.value) {
      if (!rows.empty())
        Remove(rows, row);
      return;
    }
    Roots roots;
    auto  key = roots.Keep(entry) ? OutputIcon(entry, roots) : std::string{};
    Refresh(rows, row, std::move(key), [row](const auto& value) { return Icon(row, value); });
  }
  void RowRelease(auto original, Row* row)
  {
    if (!rows.empty())
      Remove(rows, row);
    original(row);
  }

  bool InstallShards()
  {
    if (!Card::Class::HasField<"_imageSelector", ImageSelector*>()
        || !Card::Class::HasField<"_nameTextLocalizer", TextLocalizer*>()
        || !Manager::Class::Method<bool(int64_t, int64_t&)>("TryGetOwnedPlanetaryBuildingPiecesAmount"))
      return false;
    il2cpp::HookSet hooks("HavenShards");
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Card::Class::Method<void()>("SetWidgetData")), Data);
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Card::Class::Method<void()>("OnAboutToReleaseContext")), Unbind);
    return hooks.Commit();
  }
  bool InstallResults()
  {
    if (!Row::Class::HasField<"_inventoryWidget", il2cpp::Object*>()
        || !PopupItem::Class::Method<bool()>("get_IsArtifactShardsConversion"))
      return false;
    il2cpp::HookSet hooks("ArtifactConversionIcons");
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Row::Class::Method<void()>("SetWidgetData")), RowData);
    IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Row::Class::Method<void()>("OnAboutToReleaseContext")), RowRelease);
    return hooks.Commit();
  }
} // namespace
} // namespace card_details
const Feature kHavenShards{"HavenShards", &Config::Patches::miscpatches, card_details::InstallShards,
                           nullptr,       InstallRequirement::kOptional, [] {card_details::cards.clear(); }};
const Feature kArtifactConversionIcons{"ArtifactConversionIcons",     &Config::Patches::miscpatches,
                                       card_details::InstallResults,  nullptr,
                                       InstallRequirement::kOptional, [] {card_details::rows.clear(); }};
