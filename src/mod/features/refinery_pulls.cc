// [ui] show_refinery_pulls. Each card shows what its own selected tier can buy.
#include "features/refinery_pulls.h"
#include "config.h"
#include "features/bulk_menu.h"
#include "features/features.h"
#include "features/store_input.h"
#include "features/store_prompt.h"
#include "frame.h"
#include "game/reward_upgrade_progress.h"
#include "game/shop_choices.h"

#include <il2cpp/hook.h>
#include <unity/inline_sprites.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <iterator>
#include <utility>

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
    auto amount = resource->TryCall<"get_AmountUlong", uint64_t()>();
    if (!amount || key <= 0)
      return {};
    return Price{key, amount.value};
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

  struct Quote {
    Balance       owned;
    ResourceData* resource;
    int64_t       count;
  };

  std::optional<Quote> ReadQuote(Bundle* bundle, uint32_t quantity, Price price)
  {
    auto* quote = bundle->Call<"GetCostForQuantity", ResourceCostData*>(quantity);
    if (!quote)
      return {};
    auto* resource = quote->Call<"get_Cost", ResourceData*>();
    auto  cost     = ReadBalance(resource);
    auto  owned    = ReadBalance(quote->Call<"get_Owned", ResourceData*>());
    auto  count    = cost && owned ? Count(price, *cost, *owned) : std::nullopt;
    if (!count)
      return {};
    return Quote{*owned, resource, *count};
  }

  std::optional<int64_t> Funded(Bundle* bundle, uint32_t quantity)
  {
    // Purchase limits affect the next batch, not the number the inventory funds.
    if (!quantity || !bundle->Call<"get_IsEligibleForBulkSelection", bool>())
      return {};
    const auto price = SelectedPrice(bundle, quantity);
    const auto quote = price && price->amount ? ReadQuote(bundle, quantity, *price) : std::nullopt;
    return quote ? std::optional{quote->count} : std::nullopt;
  }

  // Register one small outlined chest for all Faction Store cards. TMP keeps
  // the atlas across scenes, so scrolling and rebinding never rebuild it.
  bool ChestIcon()
  {
    // TMP keeps this atlas for the lifetime of the process. A native static
    // destructor could free its GC handle after the Windows runtime exits.
    static auto* const atlas = [] {
      constexpr int                        side = 24;
      std::array<uint8_t, side * side * 4> pixels{};
      for (int y = 3; y <= 20; ++y) {
        for (int x = 1; x <= 22; ++x) {
          const int  edge   = std::min(x - 1, 22 - x);
          const bool rim    = edge < 2 || y < 5 || y >= 19 || y == 12 || y == 13;
          const bool straps = edge == 4 || edge == 5;
          const bool latch  = x >= 10 && x <= 13 && y >= 9 && y <= 14;
          if (edge < y - 17 || !(rim || straps || latch))
            continue;
          const auto i  = (y * side + x) * 4;
          pixels[i]     = 184;
          pixels[i + 1] = 235;
          pixels[i + 2] = pixels[i + 3] = 255;
        }
      }
      auto texture = il2cpp::GcHandle::Strong(unity::Texture2D::FromRgba32(side, side, pixels));
      constexpr unity::inline_sprites::GlyphRect tile[] = {{0, 0, side, side}};
      return new il2cpp::GcHandle(unity::inline_sprites::RegisterAtlas(
          il2cpp::NewString(kChestAtlas), texture.Get<unity::Texture2D>(), tile, {1.15f, .82f}));
    }();
    return unity::Alive(atlas->Get());
  }

  // Retain only what is needed to restore the game's own text on release.
  struct Caption {
    il2cpp::GcHandle label;
    Strip            strip;

    void Render(unity::TMP_Text* text, std::optional<int64_t> count, uint32_t faction_quantity = 0)
    {
      auto value = text->TryCall<"get_text", Il2CppString*()>();
      if (!value || !value.value)
        return;
      if (count && faction_quantity && (!text->Get<"richText", bool>() || !ChestIcon()))
        count.reset();
      const auto current = il2cpp::ToUtf8(value.value);
      auto       next    = strip;
      const auto result  = next.Update(current, count, faction_quantity);
      if (result != current) {
        auto* rendered = il2cpp::NewString(result);
        if (!rendered || !text->TryCall<"set_text", void(Il2CppString*)>(rendered))
          return;
        // Check the actual font on change only. A long exact count must
        // never run into another offer or be truncated to a different value.
        if (count && faction_quantity && !FitsFactionStrip(text->preferredWidth())) {
          auto* original = il2cpp::NewString(next.native);
          if (original && text->TryCall<"set_text", void(Il2CppString*)>(original))
            next.rendered = next.native;
        }
      }
      strip = std::move(next);
    }
  };
  auto& captions = *new std::vector<Caption>;

  void ChestStrip(TextLocalizer* anchor, std::optional<int64_t> count, uint32_t faction_quantity = 0)
  {
    auto* target = unity::Alive(anchor) ? anchor->Target() : nullptr;
    auto* label  = unity::Alive(target) ? target->As<unity::TMP_Text>() : nullptr;
    if (!label)
      return;
    auto pos =
        std::find_if(captions.begin(), captions.end(), [label](const Caption& c) { return c.label.Get() == label; });
    if (!count) {
      if (pos != captions.end()) {
        pos->Render(label, {});
        captions.erase(pos);
      }
      return;
    }
    if (pos == captions.end()) {
      auto weak = il2cpp::GcHandle::Weak(label);
      if (!weak)
        return;
      std::erase_if(captions, [](const Caption& c) { return !c.label.Get(); });
      captions.push_back({std::move(weak), {}});
      pos = std::prev(captions.end());
    }
    pos->Render(label, count, faction_quantity);
  }

  // In selection mode the chest strip is replaced by +/- controls. Keep
  // the existing preview separate so their native quantity stays numeric.
  constexpr std::string_view kBadge = "CommunityMod_RefineryPulls";

  void Preview(TextLocalizer* anchor, std::optional<int64_t> count)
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
        rect->Place({.5f, 1}, {.5f, 1}, {.5f, 0}, size, {0, 40.f});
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

  // --- Stock shared by multiple selected offers in the current tab ---

  std::string Plain(std::string text, std::string_view kind, int64_t id)
  {
    text = bulk_copy::Clean(text);
    if (text.empty() || text.find('<') != std::string::npos)
      return std::string(kind) + " " + std::to_string(id);
    return text;
  }

  Shared ReadShared(RefineSelectionHeader* header)
  {
    auto* shop    = shop_choices::Manager::Existing();
    auto* context = shop_choices::CurrentContext(header);
    auto  tab     = shop_choices::BulkTab::Read(shop, context);
    if (!tab)
      return {};

    // Resolve the entire selection against the native cache, independent
    // of the search filter and pooled card widgets. Don't request a batch
    // or localize names on the usual tab with no shared inputs.
    struct Entry {
      int32_t  index;
      uint32_t quantity;
      Price    price;
    };
    std::map<int64_t, Entry> entries;
    std::set<int64_t>        inputs;
    bool                     shared = false;
    for (int32_t i = 0; i < tab->count; ++i) {
      auto* item = tab->At(i);
      if (!item)
        return {};
      const auto id = item->BundleId();
      auto       q  = tab->Quantity(id);
      if (!q || id <= 0)
        return {};
      if (!*q)
        continue;
      if (!item->Call<"get_IsEligibleForBulkSelection", bool>())
        return {};
      auto price = SelectedPrice(item, *q);
      if (!price || !entries.emplace(id, Entry{i, *q, *price}).second)
        return {};
      if (price->amount && !inputs.insert(price->resource).second)
        shared = true;
    }
    if (!shared || entries.size() != static_cast<size_t>(tab->selected))
      return {};

    auto* batch = tab->FirstBatch(shop);
    if (!batch)
      return {};
    auto size = batch->TryCall<"get_Count", int32_t()>();
    if (!size)
      return {};
    Selection                      selection;
    std::map<int64_t, std::string> names;
    for (const auto& [id, e] : entries) {
      auto* item = tab->At(e.index);
      if (!item || item->BundleId() != id)
        return {};
      uint32_t next{};
      auto     found = batch->TryCall<"TryGetValue", bool(Bundle*, uint32_t&)>(item, next);
      if (!found || (found.value && !next))
        return {};
      Balance balance{};
      if (e.price.amount) {
        auto quote = ReadQuote(item, e.quantity, e.price);
        if (!quote)
          return {};
        balance = quote->owned;
        if (!names.contains(balance.resource)) {
          auto* spec = quote->resource->Call<"get_Spec", ResourceSpec*>();
          names.emplace(balance.resource, Plain(shop_choices::MaterialName(spec), "Resource", balance.resource));
        }
      }
      if (!selection.Add(id, e.quantity, found.value ? next : 0u, e.price, balance))
        return {};
    }
    auto groups = std::move(selection).Finish(tab->selected, size.value);
    for (auto& [key, m] : groups) {
      m.name = names.at(key);
      for (auto& row : m.offers) {
        auto* item = tab->At(entries.at(row.id).index);
        if (!item || item->BundleId() != row.id)
          return {};
        row.name = Plain(item->LocalizedName(), "Offer", row.id);
      }
    }
    return groups;
  }

  // Each material is its own opener. The details are a sibling of the
  // buttons, so scrolling or clicking the text cannot toggle another row.
  struct MaterialButton : DropdownMenu {
    int64_t id;

    bool Create(unity::RectTransform* bar, il2cpp::Object* font, int64_t key, const Material& m, float x, float w,
                float h, bool faction)
    {
      id         = key;
      font_      = il2cpp::GcHandle::Strong(font);
      auto* cell = Part(bar, root_, "Material", x, 2, w, h, {.06f, .17f, .24f, 1});
      if (!font_ || !cell)
        return false;
      const float half = h * .5f;
      if (!Text(cell, m.name, 56, 0, w - 104, half, 18, Align::Left, kDialogTextColor)
          || !Text(cell, SetsLabel(m.Sets()), 56, half, w - 104, half, 20, Align::Left))
        return false;
      bulk_copy::Menu::Icon(cell, id, half - 18, 36);
      // Keep the material arrow inside the cell so it cannot cover a store card below it.
      auto* tab = Part(cell, arrow_, "Chevron", w - 44, 0, 44, h, blue);
      if (!tab || !DrawChevron(tab, false))
        return false;
      // The chevron rotates 180 degrees around its pivot on expansion.
      tab->Place({1, .5f}, {1, .5f}, {.5f, .5f}, {44, h}, {-22, 0});
      arrow_.Get<unity::GameObject>()->SetActive(true);
      PointUp(faction);
      auto* object = root_.Get<unity::GameObject>();
      opener_      = Button(object);
      if (!opener_)
        return false;
      object->SetActive(true);
      return true;
    }

    bool Pressed()
    {
      if (!Expanded())
        return false;
      opener_.Get<unity::Toggle>()->SetIsOn(false);
      return true;
    }

    void Indicate(bool selected, bool faction)
    { PointUp(selected != faction); }
  };

  // The input was polled before Frame. Keep ownership outside the bar so
  // rebuilding it cannot turn a dismiss or page click into a bulk claim.
  store_input::DrawerInput details_input;
  class CostLine : private DropdownControls
  {
    il2cpp::GcHandle            header_, panel_, pager_;
    std::vector<MaterialButton> buttons_;
    Shared                      groups_;
    Expansion                   expanded_;
    bool                        faction_{};
    float                                 width_{}, height_{}, bottom_{};
    float                                 header_width_{}, header_height_{};
    std::chrono::steady_clock::time_point next_size_check_{};

    // Measure on refresh or interaction, never on every frame. Disabled
    // buttons still need the same clearance as enabled ones.
    static float FreeRight(RefineSelectionHeader* header, unity::RectTransform* parent, const unity::Rect& area)
    {
      float edge = area.x + area.width / 2;
      for (auto* control : header->ActionControls()) {
        auto* object = unity::Alive(control) ? control->gameObject() : nullptr;
        if (!object || !object->activeInHierarchy())
          continue;
        auto*      t      = control->transform();
        const auto bounds = unity::RectTransformUtility::OwnBounds(parent, t ? t->As<unity::RectTransform>() : nullptr);
        if (!bounds || !(bounds.value.extents.x > 0))
          return 0;
        const float right = bounds.value.center.x + bounds.value.extents.x;
        if (!std::isfinite(right))
          return 0;
        edge = std::max(edge, right);
      }
      return edge > area.x + area.width / 2 ? area.x + area.width - edge : 0;
    }

    bool Bar()
    {
      auto*      owner = root_.Get<unity::GameObject>();
      auto*      rect  = owner->GetComponent<unity::RectTransform>();
      const auto page  = BarPage::For(width_, groups_.size(), expanded_.page);
      if (!rect || !page.count)
        return false;
      auto entry = std::next(groups_.begin(), page.first);
      for (size_t i = 0; i < page.count; ++i, ++entry) {
        if (!buttons_.emplace_back().Create(rect, font_.Get<il2cpp::Object>(), entry->first, entry->second,
                                            2 + float(i) * page.cell, page.cell - 2, height_ - 4, faction_))
          return false;
      }
      if (page.pages > 1) {
        il2cpp::GcHandle part;
        auto* next  = Part(rect, part, "MoreMaterials", width_ - page.pager, 2, page.pager - 2, height_ - 4, blue);
        auto  label = std::to_string(expanded_.page + 1) + "/" + std::to_string(page.pages) + " >";
        if (!next || !Text(next, label, 0, 0, page.pager - 2, height_ - 4, 18, Align::Center))
          return false;
        auto* button = part.Get<unity::GameObject>();
        pager_       = Button(button);
        if (!pager_)
          return false;
        button->SetActive(true);
      }
      owner->SetActive(true);
      return true;
    }

    // Measure in the bar's own units. Refinery opens down from the title,
    // Faction Store opens up from the footer. Keep long lists scrollable.
    bool Details(RefineSelectionHeader* header, const Material& material)
    {
      auto* canvas = CanvasController::Of(header);
      auto* host   = unity::Alive(canvas) ? canvas->transform() : nullptr;
      auto* bar    = root_.Get<unity::GameObject>()->GetComponent<unity::RectTransform>();
      auto  bounds = unity::RectTransformUtility::OwnBounds(bar, host ? host->As<unity::RectTransform>() : nullptr);
      if (!bounds || !bar)
        return false;
      const auto& box   = bounds.value;
      const float space = box.extents.y + (faction_ ? box.center.y : -box.center.y) - height_ - 16;
      if (!(space >= 100))
        return false;
      auto* view   = Part(bar, panel_, "MaterialDetails", 0, 0, width_, 100, {.035f, .095f, .14f, 1});
      auto* object = panel_.Get<unity::GameObject>();
      if (!view || !object->AddComponent<unity::RectMask2D>())
        return false;
      const float w         = width_ - 32;
      auto*       label     = AddDialogText(view, "Costs", font_.Get<il2cpp::Object>(), 20, {w, 100}, {}, Align::Left);
      auto*       transform = label ? label->transform() : nullptr;
      auto*       text      = transform ? transform->As<unity::RectTransform>() : nullptr;
      if (!text)
        return false;
      label->SetRichText(true);
      label->SetEnableAutoSizing(false);
      label->SetEnableWordWrapping(true);
      const auto body = Breakdown(material);
      label->SetText(body);
      // Let TMP initialize the font and parse the text before sizing the mask.
      object->SetActive(true);
      const auto  preferred = label->TryCall<"get_preferredHeight", float()>();
      const float full      = BreakdownHeight(body, preferred ? preferred.value : 0.f);
      if (!std::isfinite(full))
        return false;
      const float visible = std::min({full, space, 450.f});
      const float anchor  = faction_ ? 1.f : 0.f;
      view->Place({1, anchor}, {1, anchor}, {1, 1 - anchor}, {width_, visible}, {});
      text->Place({.5f, 1}, {.5f, 1}, {.5f, 1}, {w, full}, {});
      if (visible < full) {
        object->SetActive(false);
        auto* scroll = object->AddComponent<unity::ScrollRect>();
        if (!scroll || !scroll->TryCall<"set_viewport", void(unity::RectTransform*)>(view)
            || !scroll->TryCall<"set_content", void(unity::RectTransform*)>(text)
            || !scroll->TryCall<"set_horizontal", void(bool)>(false)
            || !scroll->TryCall<"set_vertical", void(bool)>(true)
            || !scroll->TryCall<"set_movementType", void(int32_t)>(2)
            || !scroll->TryCall<"set_scrollSensitivity", void(float)>(1.f))
          return false;
        object->SetActive(true);
      }
      return true;
    }

  public:
    bool Visible() const
    { return static_cast<bool>(root_); }

    bool Open() const
    { return static_cast<bool>(panel_); }

    void Close()
    {
      details_input.BeforeChange(Open(), false, [] { return unity::Time::frameCount(); });
      Destroy(panel_);
      expanded_.resource = 0;
      for (auto& button : buttons_)
        button.Indicate(false, faction_);
    }

    void Clear()
    {
      details_input.BeforeChange(Open(), false, [] { return unity::Time::frameCount(); });
      Destroy(root_);
      *this = {};
    }

    bool Attached(RefineSelectionHeader* header) const
    { return header && header_.Get() == header && unity::Alive(root_.Get()); }

    bool Resized(RefineSelectionHeader* header)
    {
      if (!faction_)
        return false;
      const auto now = std::chrono::steady_clock::now();
      if (now < next_size_check_)
        return false;
      next_size_check_ = now + std::chrono::milliseconds(250);
      auto* t          = header->transform();
      auto* rect       = t ? t->As<unity::RectTransform>() : nullptr;
      if (!rect)
        return true;
      const auto area = rect->rect();
      return area.width != header_width_ || area.height != header_height_;
    }

    // Resource zero is reserved for the next page. Ignore input while the
    // Claim List or another store prompt owns the controls.
    std::optional<int64_t> Clicked()
    {
      std::optional<int64_t> click;
      for (auto& button : buttons_)
        if (button.Pressed())
          click = button.id;
      if (auto* more = pager_.Get<unity::Toggle>(); unity::Alive(more) && more->isOn()) {
        more->SetIsOn(false);
        click = 0;
      }
      details_input.BeforeChange(false, click.has_value(), [] { return unity::Time::frameCount(); });
      if ((click || Open()) && (BulkClaimMenuOpen() || store_prompt::Active())) {
        Close();
        return {};
      }
      return click;
    }

    bool Draw(RefineSelectionHeader* header, Shared groups, bool faction, std::optional<int64_t> click)
    {
      if (groups.empty()) {
        Clear();
        return true;
      }
      auto* transform = header->transform();
      auto* parent    = transform ? transform->As<unity::RectTransform>() : nullptr;
      if (!parent)
        return false;
      const auto  area  = parent->rect();
      const auto  bar   = faction ? FactionBar::Fit(area.width, area.height, FreeRight(header, parent, area))
                                  : FactionBar{std::min(704.f, area.width - 32.f), -5};
      const float width = bar.width;
      if (!(width >= 330.f))
        return false;

      // A rebind wins over an input from the previous tab, even when its
      // material happened to be at the same screen position.
      size_t page = 0;
      if (Attached(header) && groups == groups_ && faction == faction_ && width == width_ && bar.bottom == bottom_
          && (!faction || (header_width_ == area.width && header_height_ == area.height))) {
        if (!click)
          return true;
        if (*click) {
          Destroy(panel_);
          expanded_.Toggle(*click);
          for (auto& button : buttons_)
            button.Indicate(button.id == expanded_.resource, faction);
          if (expanded_.resource && !Details(header, groups_.at(expanded_.resource)))
            Close();
          return true;
        }
        expanded_.Advance(BarPage::For(width, groups.size(), expanded_.page).pages);
        page = expanded_.page;
      }
      Clear();
      auto* status = header->StatusText();
      auto* target = unity::Alive(status) ? status->Target() : nullptr;
      auto* label  = unity::Alive(target) ? target->As<unity::TMP_Text>() : nullptr;
      if (!label || !label->font())
        return false;
      header_        = il2cpp::GcHandle::Weak(header);
      font_          = il2cpp::GcHandle::Strong(label->font());
      width_         = width;
      height_        = faction ? 46.f : 56.f;
      bottom_        = bar.bottom;
      header_width_  = area.width;
      header_height_ = area.height;
      faction_       = faction;
      groups_        = std::move(groups);
      expanded_.page = page;
      auto* rect     = Part(parent, root_, "CommunityMod_SharedCost", 0, 0, width_, height_, edge);
      auto* owner    = root_.Get<unity::GameObject>();
      auto* layout   = rect ? owner->AddComponent<unity::LayoutElement>() : nullptr;
      if (!layout || !layout->ExcludeFromLayout() || !header_ || !font_)
        return false;
      if (faction)
        rect->Place({1, 0}, {1, 0}, {1, 0}, {width_, height_}, {-FactionBar::gap, bottom_});
      else
        rect->Place({1, 0}, {1, 0}, {1, 1}, {width_, height_}, {-20, bottom_});
      return Bar();
    }
  };

  auto& line = *new CostLine;
  bool  dirty{};

  void Frame()
  {
    if (ModSessionSuspended())
      return;
    if (!dirty && !line.Visible())
      return;
    auto* header = CurrentBulkSelectionHeader();
    if (!Config::Get().ui.show_refinery_pulls || !unity::ActiveAndEnabled(header)) {
      dirty = header && Config::Get().ui.show_refinery_pulls;
      if (line.Visible())
        line.Clear();
      return;
    }
    if (line.Visible() && !line.Attached(header)) {
      line.Clear();
      dirty = true;
    }
    const auto clicked = line.Visible() ? line.Clicked() : std::nullopt;
    if (std::exchange(dirty, false) || clicked || line.Resized(header)) {
      auto       section = Hub::CurrentSection();
      const bool faction = section == SectionID::Shop_MainFactions;
      if ((!faction && !shop_choices::Refinery(section)) || !line.Draw(header, ReadShared(header), faction, clicked)) {
        line.Clear();
        return;
      }
    }
  }

  void Forget()
  {
    dirty         = false;
    line          = {};
    details_input = {};
    captions.clear();
  }

  void Hide(QuantityWidget* widget)
  {
    ChestStrip(widget->QuantityLabel(false), {});
    Preview(widget->QuantityLabel(true), {});
  }

  void Refresh(QuantityWidget* widget, std::optional<uint32_t> setter)
  {
    if (ModSessionSuspended())
      return;
    auto section = Hub::CurrentSection();
    if (!shop_choices::Refinery(section) && section != SectionID::Shop_MainFactions)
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
    const bool faction = section == SectionID::Shop_MainFactions;
    // The +/- handlers pass the preview straight to the setter before Confirm.
    const auto selected = setter ? *setter : context->Call<"GetBulkSelectionBundleQuantity", uint32_t>(bundle);
    const auto quantity = DisplayQuantity(selected, faction, editing.value, [&] {
      auto* choices = context->Get<"BulkSelectionContainer", shop_choices::Container*>();
      return choices ? choices->FactionQuantity(bundle) : 0u;
    });
    const auto count    = Funded(bundle, quantity);
    ChestStrip(widget->QuantityLabel(false), editing.value ? std::nullopt : count, faction ? quantity : 0u);
    if (!faction)
      Preview(widget->QuantityLabel(true), editing.value ? count : std::nullopt);
  }

  using CardBind = QuantityBind<QuantityWidget>;

  void BundleQuantitySelectionWidget_OnDidBindContext_Hook(auto original, QuantityWidget* _this)
  {
    std::optional<uint32_t> quantity;
    {
      CardBind bind(_this);
      original(_this);
      if (!bind.widget)
        return; // A nested release or rebind took ownership of this card.
      quantity = bind.quantity;
    }
    // Both stores localize the info label after the setter. Apply the count
    // before returning control to Unity, even if the frame tick already ran.
    if (ModSessionSuspended())
      return;
    if (quantity)
      Refresh(_this, quantity);
    else
      Hide(_this);
  }

  void BundleQuantitySelectionWidget_SetQuantityTextAndButtons_Hook(auto original, QuantityWidget* _this, uint32_t q)
  {
    auto* bind = CardBind::Find(_this);
    if (bind)
      bind->quantity = q;
    original(_this, q);
    if (!bind)
      Refresh(_this, q);
  }

  void BundleQuantitySelectionWidget_OnRefineryDirtyFlagsChanged_Hook(auto original, QuantityWidget* _this,
                                                                      int32_t flags)
  {
    original(_this, flags);
    if (NeedsRefresh(flags)) {
      dirty = true;
      if (!CardBind::Find(_this))
        Refresh(_this, {});
    }
  }

  void BundleQuantitySelectionWidget_OnAboutToReleaseContext_Hook(auto original, QuantityWidget* _this)
  {
    CardBind::Release(_this);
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
    IL2CPP_STAGE_AT(hooks, entry(Class::Method<void()>("OnDidBindContext")),
                    BundleQuantitySelectionWidget_OnDidBindContext_Hook);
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

void PullsAheadSelectionChanged()
{ refinery_pulls::dirty = true; }

bool PullsAheadDetailsOpen()
{
  return refinery_pulls::details_input.Owns(refinery_pulls::line.Open(), [] { return unity::Time::frameCount(); });
}

void ClosePullsAheadDetails()
{ refinery_pulls::line.Close(); }

const Feature kRefineryPulls{"RefineryPulls",       &Config::Patches::miscpatches, refinery_pulls::InstallRefineryPulls,
                             refinery_pulls::Frame, InstallRequirement::kOptional, refinery_pulls::Forget};
