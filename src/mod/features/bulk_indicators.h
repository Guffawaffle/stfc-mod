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
  std::string                   tab_status_;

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
    tab_status_.clear();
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
    spdlog::debug("[BulkSelections] Bound marked offer, visible={}", cards_.size());
  }

private:
  // The list and transforms are borrowed for this synchronous visit only.
  struct Sidebar {
    SelectableList*                          list{};
    int                                      count{}, selected{-1}, identified{}, fallback{}, groups{};
    std::string                              receiver, binding;
    std::map<std::string, unity::Transform*> anchors;
    std::map<std::string, TabDestination>    routes;
  };

  static std::string RowTitle(unity::GameObject* obj)
  {
    // The actual sidebar can say "GS-31" for "refining emperors vault".
    // Ignore count badges. Text is for display only, never for navigation.
    for (auto* text : il2cpp::Items(obj->GetComponentsInChildren<unity::TMP_Text>(false))) {
      auto value = text->TryCall<"get_text", Il2CppString*()>();
      if (value && value.value) {
        auto title = Clean(il2cpp::ToUtf8(value.value));
        if (title.find_first_not_of("0123456789+ !") != title.npos)
          return title;
      }
    }
    return {};
  }

  static bool Selectable(shop_choices::CategoryRow* element)
  {
    if (!unity::ActiveAndEnabled(element) || !shop_choices::CategoryRow::Class::HasField<"_button", unity::Button*>())
      return false;
    auto* button = element->Field<"_button", unity::Button*>();
    return unity::ActiveAndEnabled(button) && button->IsInteractable() && button->gameObject()->activeInHierarchy();
  }

  static Sidebar Inspect(unity::GameObject* host, shop_choices::Context* context, bool factions,
                         const std::map<std::string, size_t>& wanted, bool links)
  {
    using namespace shop_choices;
    Sidebar result;
    if (wanted.empty() || !context || !unity::Alive(host))
      return result;
    auto* list = result.list = SidebarList(host, context, factions);
    auto* rows   = unity::Alive(list) ? list->Get<"Instances", il2cpp::List<il2cpp::Object*>*>() : nullptr;
    auto  count = result.count = rows ? rows->Get<"Count", int32_t>() : 0;
    if (count < 1 || count > 512)
      return result;
    auto*                                    faction_rows = factions ? FactionTabs(context, list, count) : nullptr;
    auto                                     selected     = list->TryCall<"get_SelectedIndex", int32_t()>();
    auto* categories = !factions && selected ? RefineryTabs(context, list, count, selected.value) : nullptr;
    if (selected && selected.value >= 0 && selected.value < count)
      result.selected = selected.value;
    // Some skins bind the row receiver to a button context. Prefer the
    // managed category property on the boxed struct, then the active tab.
    for (int i = 0; i < count; ++i) {
      auto  entry     = rows->TryCall<"get_Item", il2cpp::Object*(int32_t)>(i);
      auto* row       = entry ? entry.value : nullptr;
      auto* component = row ? row->As<unity::Component>() : nullptr;
      auto* obj       = unity::Alive(component) ? component->gameObject() : nullptr;
      if (!obj)
        continue;
      auto* element = row->As<CategoryRow>();
      if (!element)
        element = obj->GetComponent<CategoryRow>();
      if (!element)
        element = obj->GetComponentInChildren<CategoryRow>();
      auto* data = unity::Alive(element) ? element->Get<"Context", il2cpp::Object*>() : nullptr;
      if (result.receiver.empty()) {
        result.receiver = il2cpp::ClassName(row->klass);
        result.binding  = data ? il2cpp::ClassName(data->klass) : "none";
      }
      std::string key;
      bool        bound{};
      if (factions) {
        auto* faction = data ? data->As<FactionRowData>() : nullptr;
        if (!faction && faction_rows && data && list->DataItem(i) == data)
          faction = il2cpp::At(faction_rows, i);
        bound = faction != nullptr;
        if (!faction && selected && selected.value == i)
          faction = context->Get<"SelectedFactionData", FactionRowData*>();
        auto id = faction ? faction->Get<"ID", int64_t>() : 0;
        if (id > 0)
          key = CategoryKey("factions", id);
      } else {
        auto* group = data ? data->As<BoxedGroup>() : nullptr;
        auto  value = group ? group->TryCall<"get_Category", Category()>() : il2cpp::CallResult<Category>{};
        if (!value && categories) {
          value = categories->Group(i);
          if (value)
            ++result.groups;
        }
        bound = value.succeeded;
        if (!value && selected && selected.value == i)
          value = context->TryCall<"get_ShopCategory", Category()>();
        if (value)
          key = NameKey(CategoryKey(Clean(CategoryName(value.value)), 0));
        if (!key.starts_with("refining "))
          key.clear();
      }
      if (!key.empty())
        ++result.identified;
      else if (!factions && !links) {
        // Display-only fallback for localized/custom button contexts. Reject
        // duplicates and never infer a selection target from visible text.
        for (auto* text : il2cpp::Items(obj->GetComponentsInChildren<unity::TMP_Text>(false))) {
          auto value = text->TryCall<"get_text", Il2CppString*()>();
          if (!value || !value.value)
            continue;
          auto label = NameKey(Clean(il2cpp::ToUtf8(value.value)));
          for (const auto& [category, _] : wanted)
            if (!label.empty() && NameKey(CategoryTitle(category)) == label)
              key = category;
        }
        if (!key.empty())
          ++result.fallback;
      }
      if (key.empty() || !wanted.contains(key))
        continue;
      if (links) {
        const bool enabled = bound && result.selected >= 0 && (i == result.selected || Selectable(element));
        result.routes[key].Observe(RowTitle(obj), i, enabled);
      } else {
        auto [it, unique] = result.anchors.emplace(key, component->transform());
        if (!unique)
          it->second = nullptr;
      }
    }
    return result;
  }

public:
  static TabLinks Links(unity::GameObject* host, shop_choices::Context* context, bool factions,
                        const std::map<std::string, size_t>& wanted)
  {
    TabLinks links;
    auto     sidebar = Inspect(host, context, factions, wanted, true);
    for (auto& [key, row] : sidebar.routes)
      links.emplace(key, std::move(row.link));
    return links;
  }

  static bool Navigate(unity::GameObject* host, shop_choices::Context* context, bool factions, const std::string& key)
  {
    if (key.empty() || !context || !context->Ready())
      return false;
    auto sidebar = Inspect(host, context, factions, {{key, 1}}, true);
    auto it      = sidebar.routes.find(key);
    if (it == sidebar.routes.end() || !it->second.link.enabled || !unity::Alive(sidebar.list))
      return false;
    const int target = it->second.index;
    if (target == sidebar.selected)
      return true;
    if (!sidebar.list->TryCall<"RequestSelect", void(int32_t, bool)>(target, false))
      return false;
    if (!factions) {
      auto* panel = ScreenManager::RegisteredController<shop_choices::CategorySidebar, shop_choices::Context>(context);
      if (unity::ActiveAndEnabled(panel))
        panel->TryCall<"SnapToSelectedElement", void()>();
    }
    return true;
  }

  void Tabs(unity::GameObject* host, shop_choices::Context* context, bool factions)
  {
    Editing(context);
    ClearTabs();
    if (!Active() || !context || !unity::Alive(host))
      return;
    auto sidebar = Inspect(host, context, factions, index_.categories, false);
    for (auto& [key, anchor] : sidebar.anchors)
      if (anchor)
        Tab(anchor, index_.categories.at(key));
    auto status = fmt::format(
        "{} sidebar={} rows={} identified={} labels={} tab_marks={}/{} model={} receiver={} context={}",
        factions ? "Factions" : "Refinery", unity::Alive(sidebar.list), sidebar.count, sidebar.identified,
        sidebar.fallback, tabs_.size(), index_.categories.size(), sidebar.groups, sidebar.receiver, sidebar.binding);
    if (status != tab_status_)
      spdlog::info("[BulkSelections] {}", tab_status_ = std::move(status));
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
