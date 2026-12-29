#pragma once

#include "features/bulk_review.h"
#include "features/bulk_view.h"
#include "features/dropdown_controls.h"
#include "game/shop_choices.h"
#include <spdlog/spdlog.h>

namespace bulk_copy
{
// All objects here are owned by a single bound shop header. Only the
// small comparison button intercepts a tap. Tab markers and borders never do.
class OfferIndicators : protected DropdownControls
{
  static constexpr unity::Color amber{1.f, .71f, .24f, 1};
  static constexpr unity::Color ink{.12f, .10f, .065f, .98f};
  struct Card {
    il2cpp::GcHandle widget, root, toggle;
    int64_t          offer{};
  };
  std::vector<Card>             cards_;
  std::vector<il2cpp::GcHandle> tabs_;
  review::Indicators            index_;
  bool                          editing_{};

  static unity::RectTransform* Overlay(unity::Transform* parent, il2cpp::GcHandle& handle)
  {
    auto* rect   = unity::CreateUiObject("CommunityMod_ClaimIndicator", parent, handle);
    auto* obj    = handle.Get<unity::GameObject>();
    auto* layout = rect && obj ? obj->AddComponent<unity::LayoutElement>() : nullptr;
    return layout && layout->ExcludeFromLayout() ? rect : nullptr;
  }

  static bool Stripe(unity::RectTransform* root, unity::Vector2 lo, unity::Vector2 hi, unity::Vector2 size)
  {
    il2cpp::GcHandle handle;
    auto*            rect  = unity::CreateUiObject("Edge", root, handle);
    auto*            obj   = handle.Get<unity::GameObject>();
    auto*            image = rect ? AddDialogImage(obj, amber) : nullptr;
    if (!image || !image->TryCall<"set_raycastTarget">(false))
      return false;
    rect->Place(lo, hi, lo, size, {});
    obj->SetActive(true);
    return true;
  }

  bool Decorate(Card& card, unity::Transform* parent, std::string_view caption)
  {
    auto* rect = Overlay(parent, card.root);
    if (!rect)
      return false;
    rect->Place({0, 0}, {1, 1}, {.5f, .5f}, {}, {});
    if (!Stripe(rect, {0, 0}, {1, 0}, {0, 2}) || !Stripe(rect, {0, 1}, {1, 1}, {0, 2})
        || !Stripe(rect, {0, 0}, {0, 1}, {2, 0}) || !Stripe(rect, {1, 0}, {1, 1}, {2, 0}))
      return false;
    // Keep the title, eye, quantity controls, pull estimate and action button clear.
    il2cpp::GcHandle chip;
    auto*            face = Part(rect, chip, "Compare", 0, 0, 166, 36, ink);
    if (!face || !Text(face, caption, 0, 0, 166, 36, 18, Align::Center, amber))
      return false;
    face->Place({.5f, .54f}, {.5f, .54f}, {.5f, .5f}, {166, 36}, {});
    auto* obj   = chip.Get<unity::GameObject>();
    card.toggle = Button(obj);
    if (!card.toggle)
      return false;
    obj->SetActive(true);
    card.root.Get<unity::GameObject>()->SetActive(!editing_);
    return true;
  }

  void Tab(unity::Transform* parent, size_t count)
  {
    il2cpp::GcHandle root;
    auto*            rect    = Overlay(parent, root);
    auto*            obj     = root.Get<unity::GameObject>();
    auto*            diamond = rect ? AddDialogPart(rect, "Diamond", {22, 22}, {}) : nullptr;
    auto*            bg      = diamond ? AddDialogImage(diamond, amber) : nullptr;
    auto*            text =
        bg ? AddDialogText(rect, "Count", font_.Get<il2cpp::Object>(), 16, {32, 26}, {}, Align::Center) : nullptr;
    if (!text || !bg->TryCall<"set_raycastTarget">(false) || !text->TryCall<"set_raycastTarget">(false))
      return Destroy(root);
    rect->Place({1, 0}, {1, 0}, {.5f, .5f}, {32, 32}, {-20, 20});
    diamond->transform()->SetLocalEulerAngles({0, 0, 45});
    text->SetColor(ink);
    text->SetText(count > 9 ? "9+" : std::to_string(count));
    obj->SetActive(true);
    tabs_.push_back(std::move(root));
  }

  void ClearTabs()
  {
    for (auto& tab : tabs_)
      Destroy(tab);
    tabs_.clear();
  }

public:
  struct Pick {
    int64_t saved{}, offer{};
  };

  void Clear()
  {
    index_ = {};
    ClearTabs();
    for (auto& card : cards_)
      Destroy(card.root);
    cards_.clear();
    font_.Reset();
  }

  bool Active() const
  { return index_.count != 0; }
  void Editing(shop_choices::Context* context)
  {
    const auto mode = context ? context->TryCall<"get_IsInBulkSelectionMode", bool()>() : il2cpp::CallResult<bool>{};
    bool       hide = !mode || mode.value;
    if (editing_ == hide)
      return;
    editing_ = hide;
    for (auto& card : cards_)
      if (auto* root = card.root.Get<unity::GameObject>(); unity::Alive(root))
        root->SetActive(!hide);
  }
  void Bind(BundleDataWidget* widget, bool bound, CanvasController* canvas)
  {
    if (!Active())
      return;
    auto* bundle   = bound && unity::Alive(widget) ? widget->Context() : nullptr;
    auto  id       = bundle ? bundle->BundleId() : 0;
    auto  existing = std::ranges::find_if(cards_, [&](const Card& c) { return c.widget.Get() == widget; });
    if (existing != cards_.end()) {
      if (id == existing->offer && unity::Alive(existing->root.Get()))
        return;
      Destroy(existing->root);
      cards_.erase(existing);
    }
    auto found = index_.offers.find(id);
    if (!bundle || found == index_.offers.end() || !unity::Alive(canvas) || CanvasController::Of(widget) != canvas)
      return;
    auto* component = widget->As<unity::Component>();
    auto* parent    = component ? component->transform() : nullptr;
    Card  card;
    card.widget = il2cpp::GcHandle::Weak(widget);
    card.offer  = id;
    if (!parent || !card.widget || !Decorate(card, parent, found->second.caption))
      return Destroy(card.root);
    cards_.push_back(std::move(card));
  }

  void Tabs(unity::GameObject* host, shop_choices::Context* context, bool factions)
  {
    using namespace shop_choices;
    Editing(context);
    ClearTabs();
    if (!Active() || !context || !unity::Alive(host))
      return;
    auto* list = SidebarList(host, factions);
    if (!unity::Alive(list))
      return;
    auto* rows  = list->Get<"Instances", il2cpp::List<il2cpp::Object*>*>();
    int   count = rows ? rows->Count() : 0;
    if (count < 1 || count > 512)
      return;
    auto* faction_rows = factions ? FactionTabs(context, list, count) : nullptr;
    for (int i = 0; i < count; ++i) {
      auto* row       = il2cpp::At(rows, i);
      auto* component = row ? row->As<unity::Component>() : nullptr;
      auto* obj       = unity::Alive(component) ? component->gameObject() : nullptr;
      auto* element   = obj ? obj->GetComponent<CategoryRow>() : nullptr;
      auto* data      = unity::Alive(element) ? element->Get<"Context", il2cpp::Object*>() : nullptr;
      if (!data || !obj)
        continue;
      std::string key;
      if (factions) {
        auto* faction = data->As<FactionRowData>();
        if (!faction && faction_rows && list->DataItem(i) == data)
          faction = il2cpp::At(faction_rows, i);
        auto id = faction ? faction->Get<"ID", int64_t>() : 0;
        if (id > 0)
          key = CategoryKey("factions", id);
      } else if (auto* group = data->As<BoxedGroup>(); group && BoxedGroup::Class::HasField<"_category", Category>()) {
        key = NameKey(CategoryKey(CategoryName(group->Field<"_category", Category>()), 0));
      }
      auto found = index_.categories.find(key);
      if (found != index_.categories.end() && component->transform())
        Tab(component->transform(), found->second);
    }
  }

  void Set(review::Indicators index, CanvasController* canvas, shop_choices::Context* context, il2cpp::Object* font,
           bool factions)
  {
    if (index == index_)
      return;
    Clear();
    auto* host = unity::Alive(canvas) ? canvas->gameObject() : nullptr;
    if (!index.count || !host || !unity::Alive(font))
      return;
    index_ = std::move(index);
    font_  = il2cpp::GcHandle::Strong(font);
    Tabs(host, context, factions);
    // Seed existing cards once per changed result. Further cards come from
    // the store's own bind/release events, including scroll recycling.
    if (!index_.offers.empty())
      for (auto* card : il2cpp::Items(host->GetComponentsInChildren<BundleDataWidget>(false)))
        Bind(card, true, canvas);
    spdlog::info("[BulkSelections] {} review={} tab_marks={}/{} visible_marks={}", factions ? "Factions" : "Refinery",
                 index_.count, tabs_.size(), index_.categories.size(), cards_.size());
  }

  std::optional<Pick> Clicked(CanvasController* canvas)
  {
    if (editing_)
      return {};
    for (auto& card : cards_) {
      auto* toggle = card.toggle.Get<unity::Toggle>();
      if (!unity::Alive(toggle) || !toggle->isOn())
        continue;
      toggle->SetIsOn(false);
      auto* widget = card.widget.Get<BundleDataWidget>();
      auto* bundle = unity::ActiveAndEnabled(widget) ? widget->Context() : nullptr;
      if (bundle && bundle->BundleId() == card.offer && CanvasController::Of(widget) == canvas)
        return Pick{index_.offers.at(card.offer).saved, card.offer};
    }
    return {};
  }
};
} // namespace bulk_copy
