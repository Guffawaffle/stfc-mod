#pragma once

#include "features/bulk_review.h"
#include "features/bulk_view.h"
#include "features/dropdown_controls.h"
#include "features/store_input.h"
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
  // Both references belong to this particular binding. Recycling, even
  // back to the same bundle, destroys the decoration and retires the pick.
  struct Pick {
    int64_t saved{}, offer{};
    il2cpp::GcHandle widget, decoration;

    std::optional<store_input::OfferBounds> Bounds(CanvasController* canvas) const
    {
      auto* tile   = widget.Get<BundleDataWidget>();
      auto* root   = decoration.Get<unity::GameObject>();
      auto* bundle = unity::ActiveAndEnabled(tile) ? tile->Context() : nullptr;
      if (!bundle || bundle->BundleId() != offer || !unity::Alive(root) || !root->activeInHierarchy()
          || !unity::Alive(canvas) || CanvasController::Of(tile) != canvas)
        return {};
      auto* rect   = root->GetComponent<unity::RectTransform>();
      auto* host   = canvas->transform();
      auto* parent = host ? host->As<unity::RectTransform>() : nullptr;
      if (!rect || !parent)
        return {};
      const auto canvas_rect = parent->rect();
      auto       measure     = [&](unity::RectTransform* target) -> std::optional<store_input::OfferBounds> {
        if (!target)
          return {};
        auto corner = [&](unity::Vector3 point) -> il2cpp::CallResult<unity::Vector3> {
          const auto world = target->TryCall<"TransformPoint", unity::Vector3(unity::Vector3)>(point);
          if (!world)
            return {};
          return parent->TryCall<"InverseTransformPoint", unity::Vector3(unity::Vector3)>(world.value);
        };
        const auto r = target->rect();
        const auto a = corner({r.x, r.y + r.height, 0}), b = corner({r.x + r.width, r.y, 0});
        if (!a || !b)
          return {};
        const float top = canvas_rect.y + canvas_rect.height;
        return store_input::OfferBounds{a.value.x - canvas_rect.x, top - a.value.y, b.value.x - canvas_rect.x,
                                        top - b.value.y};
      };
      const auto card = measure(rect);
      if (!card || !card->ChipInside({0, 0, canvas_rect.width, canvas_rect.height}))
        return {};

      // A live tile can scroll behind the sidebar without being recycled.
      // Ask only about this pick's ancestors at layout cadence and on input.
      auto* mask_type   = unity::RectMask2D::Class::TypeObject();
      auto* scroll_type = unity::ScrollRect::Class::TypeObject();
      if (!mask_type || !scroll_type)
        return {};
      auto ancestor = [&](Il2CppReflectionType* type) {
        return rect->TryCall<"GetComponentInParent", unity::Component*(Il2CppReflectionType*, bool)>(type, false);
      };
      const auto mask   = ancestor(mask_type);
      const auto scroll = ancestor(scroll_type);
      if (!mask || !scroll)
        return {};
      auto visible = [&](unity::Transform* clip) {
        auto bounds = unity::Alive(clip) ? measure(clip->As<unity::RectTransform>()) : std::nullopt;
        return bounds && card->ChipInside(*bounds);
      };
      unity::Transform* checked = nullptr;
      if (mask.value) {
        auto* component = mask.value->As<unity::RectMask2D>();
        if (!component)
          return {};
        const auto active = unity::TryActiveAndEnabled(component);
        if (!active)
          return {};
        if (active.value) {
          checked = mask.value->transform();
          if (!visible(checked))
            return {};
        }
      }
      if (scroll.value) {
        auto* component = scroll.value->As<unity::ScrollRect>();
        if (!component)
          return {};
        const auto viewport = component->TryCall<"get_viewport", unity::RectTransform*()>();
        if (!viewport)
          return {};
        // Unity uses the ScrollRect's own transform when its viewport is unset.
        auto* clip = viewport.value ? viewport.value : scroll.value->transform();
        if (!clip || (clip != checked && !visible(clip)))
          return {};
      }
      return card;
    }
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
    int                                      count{}, identified{}, fallback{}, groups{};
    std::string                              receiver, binding;
    std::map<std::string, unity::Transform*> anchors;
    TabTitles                                titles;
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

  static Sidebar Inspect(unity::GameObject* host, shop_choices::Context* context, bool factions,
                         const std::map<std::string, size_t>& wanted, bool read_titles)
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
      if (factions) {
        auto* faction = data ? data->As<FactionRowData>() : nullptr;
        if (!faction && faction_rows && data && list->DataItem(i) == data)
          faction = il2cpp::At(faction_rows, i);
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
        if (!value && selected && selected.value == i)
          value = context->TryCall<"get_ShopCategory", Category()>();
        if (value)
          key = NameKey(CategoryKey(Clean(CategoryName(value.value)), 0));
        if (!key.starts_with("refining "))
          key.clear();
      }
      if (!key.empty())
        ++result.identified;
      else if (!factions && !read_titles) {
        // Display-only fallback for localized/custom button contexts.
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
      if (read_titles) {
        auto [it, unique] = result.titles.emplace(key, RowTitle(obj));
        if (!unique)
          it->second.clear();
      } else {
        auto [it, unique] = result.anchors.emplace(key, component->transform());
        if (!unique)
          it->second = nullptr;
      }
    }
    return result;
  }

public:
  static TabTitles Titles(unity::GameObject* host, shop_choices::Context* context, bool factions,
                          const std::map<std::string, size_t>& wanted)
  { return Inspect(host, context, factions, wanted, true).titles; }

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
        return Pick{index_.offers.at(card.offer).saved, card.offer, il2cpp::GcHandle::Weak(widget),
                    il2cpp::GcHandle::Weak(card.root.Get<unity::GameObject>())};
    }
    return {};
  }
};
} // namespace bulk_copy
