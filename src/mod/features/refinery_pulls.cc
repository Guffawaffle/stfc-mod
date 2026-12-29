// [ui] show_refinery_pulls. Each card shows what its own selected tier can buy.
#include "features/refinery_pulls.h"
#include "config.h"
#include "features/features.h"
#include "features/settings_dialog.h"
#include "frame.h"
#include "game/reward_upgrade_progress.h"
#include "game/shop_choices.h"

#include <il2cpp/hook.h>
#include <unity/ui.h>

#include <algorithm>
#include <charconv>

namespace refinery_pulls
{
namespace
{
  using reward_upgrade_progress::ResourceCostData;
  using reward_upgrade_progress::ResourceData;
  using shop_choices::QuantityWidget;
  using Object = il2cpp::Object;

  // GetCostForQuantity returns just one ResourceCostData. Check the original
  // tier too, so a multi-input price or a duplicate can't silently undercount costs.
  std::optional<Price> SelectedPrice(Bundle* bundle, uint32_t quantity)
  {
    auto* prices = bundle->Call<"get_Cost", Object*>();
    if (!prices)
      return {};
    auto  index = Tier(quantity, prices->Call<"get_Count", int32_t>(), [&](int32_t i) -> std::optional<uint32_t> {
      auto* tier = prices->Call<"get_Item", Object*>(i);
      if (!tier)
        return {};
      auto q = tier->TryCall<"get_Quantity", uint32_t()>();
      return q ? std::optional{q.value} : std::nullopt;
    });
    auto* tier  = index ? prices->Call<"get_Item", Object*>(*index) : nullptr;
    auto* costs = tier ? tier->Call<"get_Cost_", Object*>() : nullptr;
    if (!costs || costs->Call<"get_Count", int32_t>() != 1)
      return {};
    auto* resource = costs->Call<"get_Item", Object*>(int32_t{0});
    if (!resource || !il2cpp::Equals(resource->Call<"get_Type", Il2CppString*>(), "resource"))
      return {};
    auto* id = resource->Call<"get_Id", Il2CppString*>();
    if (!id)
      return {};
    const auto text = il2cpp::ToUtf8(id);
    int64_t    key{};
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), key);
    if (ec != std::errc{} || end != text.data() + text.size())
      return {};
    return Price{key, resource->Call<"get_AmountUlong", uint64_t>()};
  }

  std::optional<Balance> ReadBalance(ResourceData* resource)
  {
    if (!resource)
      return {};
    auto id     = resource->TryCall<"get_ID", int64_t()>();
    auto amount = resource->TryCall<"get_Amount", int64_t()>();
    if (!id || !amount)
      return {};
    return Balance{id.value, amount.value};
  }

  std::optional<int64_t> Funded(Bundle* bundle, uint32_t quantity)
  {
    // Even repeatable material refines can have one purchase left this cycle.
    // Count what the inventory funds independently of the current purchase limit.
    if (!quantity || !bundle->Call<"get_IsEligibleForBulkSelection", bool>())
      return {};
    const auto price = SelectedPrice(bundle, quantity);
    auto*      quote = price ? bundle->Call<"GetCostForQuantity", ResourceCostData*>(quantity) : nullptr;
    if (!quote)
      return {};
    const auto cost  = ReadBalance(quote->Call<"get_Cost", ResourceData*>());
    const auto owned = ReadBalance(quote->Call<"get_Owned", ResourceData*>());
    return cost && owned ? Count(*price, *cost, *owned) : std::nullopt;
  }

  // The card owns the badge. Never rewrite the game's localized text or keep
  // card pointers across recycling. Both native labels can outlive a binding.
  constexpr std::string_view kBadge = "CommunityMod_RefineryPulls";

  void Display(TextLocalizer* anchor, bool editing, std::optional<int64_t> count)
  {
    auto* target = unity::Alive(anchor) ? anchor->Target() : nullptr;
    auto* label  = unity::Alive(target) ? target->As<unity::TMP_Text>() : nullptr;
    auto* parent = label ? label->transform() : nullptr;
    if (!parent)
      return;
    auto* existing = parent->Find(kBadge);
    auto* object   = existing ? existing->gameObject() : nullptr;
    if (!count) {
      if (object)
        object->SetActive(false);
      return;
    }

    unity::TMP_Text* text = nullptr;
    il2cpp::GcHandle root;
    if (object) {
      auto* child = existing->Find("Count");
      auto* part  = child ? child->gameObject() : nullptr;
      text        = part ? part->GetComponent<unity::TextMeshProUGUI>() : nullptr;
    } else {
      auto* font = label->font();
      if (!font)
        return;
      auto* rect   = unity::CreateUiObject(kBadge, parent, root);
      object       = root.Get<unity::GameObject>();
      auto* layout = rect && object ? object->AddComponent<unity::LayoutElement>() : nullptr;
      auto* bg     = layout && layout->ExcludeFromLayout() && rect->parent() == parent
                         ? AddDialogImage(object, {0.025f, 0.055f, 0.075f, 0.92f})
                         : nullptr;
      if (bg && bg->TryCall<"set_raycastTarget">(false)) {
        constexpr unity::Vector2 size{142, 30};
        // Leave room for the game's warning triangle and the edit-mode caption.
        rect->Place({.5f, 1}, {.5f, 1}, {.5f, 0}, size, {0, editing ? 40.f : 24.f});
        text = AddDialogText(rect, "Count", font, 21, size, {0, 0}, unity::TMP_Text::Alignment::Center);
        if (text) {
          text->SetEnableWordWrapping(false);
          text->SetColor({1, 1, 1, 1});
        }
      }
    }
    if (!object)
      return;
    auto* value = il2cpp::NewString(Label(*count));
    if (!text || !value || !text->TryCall<"set_raycastTarget">(false)
        || !text->TryCall<"set_text", void(Il2CppString*)>(value)) {
      object->SetActive(false);
      unity::Destroy(object);
      return;
    }
    object->SetActive(true);
  }

  void Hide(QuantityWidget* widget)
  {
    Display(widget->QuantityLabel(false), false, {});
    Display(widget->QuantityLabel(true), true, {});
  }

  void Refresh(QuantityWidget* widget, std::optional<uint32_t> preview)
  {
    if (ModSessionSuspended() || !shop_choices::Refinery(Hub::CurrentSection()))
      return;
    auto* context = widget->shopSectionContext();
    auto* bundle  = widget->Context();
    if (!Config::Get().ui.show_refinery_pulls || !context || !bundle) {
      Hide(widget);
      return;
    }
    auto editing = context->TryCall<"get_IsInBulkSelectionMode", bool()>();
    if (!editing) {
      Hide(widget);
      return;
    }
    // The +/- handlers pass the preview straight to the setter before Confirm.
    const auto quantity = preview ? *preview : context->Call<"GetBulkSelectionBundleQuantity", uint32_t>(bundle);
    const auto count    = Funded(bundle, quantity);
    Display(widget->QuantityLabel(!editing.value), !editing.value, {});
    Display(widget->QuantityLabel(editing.value), editing.value, count);
  }

  void BundleQuantitySelectionWidget_SetQuantityTextAndButtons_Hook(auto original, QuantityWidget* _this, uint32_t q)
  {
    original(_this, q);
    Refresh(_this, q);
  }

  void BundleQuantitySelectionWidget_OnRefineryDirtyFlagsChanged_Hook(auto original, QuantityWidget* _this,
                                                                      int32_t flags)
  {
    original(_this, flags);
    if (NeedsRefresh(flags))
      Refresh(_this, {});
  }

  void BundleQuantitySelectionWidget_OnAboutToReleaseContext_Hook(auto original, QuantityWidget* _this)
  {
    Hide(_this);
    original(_this);
  }

  bool InstallRefineryPulls()
  {
    using Class = QuantityWidget::Class;
    // An inherited method also runs for widgets without the quantity fields.
    auto entry = [](const il2cpp::Method& method) {
      return method && method.Info()->klass == Class::Raw() ? il2cpp::CheckedEntry(method) : nullptr;
    };
    il2cpp::HookSet hooks("RefineryPulls");
    IL2CPP_STAGE_AT(hooks, entry(Class::Method<void(uint32_t)>("SetQuantityTextAndButtons")),
                    BundleQuantitySelectionWidget_SetQuantityTextAndButtons_Hook);
    IL2CPP_STAGE_AT(hooks, entry(Class::Method<void(int32_t)>("OnRefineryDirtyFlagsChanged")),
                    BundleQuantitySelectionWidget_OnRefineryDirtyFlagsChanged_Hook);
    IL2CPP_STAGE_AT(hooks, entry(Class::Method<void()>("OnAboutToReleaseContext")),
                    BundleQuantitySelectionWidget_OnAboutToReleaseContext_Hook);
    return hooks.Commit();
  }
} // namespace
} // namespace refinery_pulls

const Feature kRefineryPulls{"RefineryPulls", &Config::Patches::miscpatches, refinery_pulls::InstallRefineryPulls,
                             nullptr, InstallRequirement::kOptional};
