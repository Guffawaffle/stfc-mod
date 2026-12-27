// Search boxes the mod adds to game lists that lack one. The mod builds each box itself, so it shows whichever screens
// have been opened, and the focus_search shortcut focuses it like the game's own. Matching ignores case and
// symbols, and every word must appear, in any order.
// - [ui] artifact_search: a search box and a "Hide max" checkbox in the Artifact Gallery, left of the sort dropdown.
//   The checkbox hides artifacts at their maximum level and keeps its state for the session. The filter runs after
//   the gallery sorts, by trimming the sorted copy of the artifact list that its tiles show, so the sort dropdown
//   and the gallery's own refreshes keep it.
// - [ui] exocomp_search: a search box left of Store and any visible Clear button on the Exocomps screen.
//   The list is regenerated from a filtered copy each time the game fills it.
// - [ui] ship_can_build: a "Can build" checkbox beside the ship construction list's search box that hides hulls
//   without all their blueprints or schematics. The sort receives a shorter input, then applies the stock filters.
// - [ui] tech_search: a search box left of the sort dropdown on the Forbidden Tech and Chaos Tech screen. The grid is
//   regenerated from a filtered copy each time the screen sorts it.
// - [ui] store_search: searches offer names, Event Store group titles, and offers inside those groups. The visible
//   cards are regenerated from a filtered copy each time the store regenerates them.

#include "config.h"
#include "features/checkbox.h"
#include "features/event_store_search.h"
#include "features/features.h"
#include "features/idle_search.h"
#include "features/officer_hide_max.h"
#include "features/officer_preset_search.h"
#include "features/search_focus.h"
#include "frame.h"
#include "text.h"

#include "game/app.h"
#include "game/artifacts.h"
#include "game/battle.h"
#include "game/consumables.h"
#include "game/inventory.h"
#include "game/officers.h"
#include "game/server.h"
#include "game/spec_service.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
template <typename Class> auto SearchHookEntry(const il2cpp::Method& method)
{ return method && method.Info()->klass == Class::Raw() ? il2cpp::CheckedEntry(method) : nullptr; }

// Space between the controls and the sort dropdown, in the dropdown's units.
constexpr float kArtifactSearchGap = 12.0f;
// The checkbox's label width, and its box's size as a share of the dropdown's height.
constexpr float kHideMaxLabelWidth = 130.0f;
constexpr float kHideMaxBoxShare   = 0.6f;
// A search box's width as a multiple of its height, where it has the room.
constexpr float kSearchBoxHeights = 5.0f;

// The gallery screen and the controls added to it. Weak: the gallery owns them and may destroy them.
il2cpp::GcHandle artifact_observed_gallery;
il2cpp::GcHandle artifact_gallery;
il2cpp::GcHandle artifact_context;
il2cpp::GcHandle artifact_controls_parent;
il2cpp::GcHandle artifact_search_box;
il2cpp::GcHandle artifact_hide_max;
// The search the gallery list is filtered by; empty for none.
std::string artifact_query;
// Whether max-level artifacts are hidden, kept across visits to the gallery.
bool artifact_hide_max_on = false;
// Failed creation is retried when the screen, parent, or setting changes.
bool artifact_search_failed   = false;
bool artifact_hide_max_failed = false;
// The artifact_search setting as the gallery list was last filtered.
bool artifact_filter_enabled = true;
// The gallery list is filtered again once it is on screen: when the gallery comes back, the game can rebuild its
// list without the sort that applies the filter.
bool artifact_refresh_pending = false;
// The last section shown other than the gallery, to tell a return from an artifact's details from a new visit.
SectionID artifact_previous_section{};
bool      artifact_on_screen = false;
// The native sorted result before the active filter trimmed it, and the context that owns that result.
il2cpp::GcHandle artifact_trimmed_context;
il2cpp::GcHandle artifact_trimmed_list;
il2cpp::GcHandle artifact_unfiltered;

ArtifactHallInventoryViewController* ArtifactGallery()
{
  auto* gallery = artifact_gallery.Get<ArtifactHallInventoryViewController>();
  return unity::Alive(gallery) ? gallery : nullptr;
}

unity::TMP_InputField* ArtifactSearchBox()
{
  auto* box = artifact_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

unity::Toggle* ArtifactHideMax()
{
  auto* toggle = artifact_hide_max.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// --- Filter ---

// Names read for a search, quoted for the log, so a filter that keeps nothing or everything shows what it compared.
std::string SearchSample(const std::vector<std::string>& names)
{
  std::string joined;
  for (const auto& name : names)
    joined += (joined.empty() ? "\"" : ", \"") + name + "\"";
  return joined.empty() ? "none" : joined;
}

// Keeps the artifacts whose names match the search, and that are below their maximum level when `hide_max`, in their
// sorted order.
void FilterArtifacts(ArtifactHallInventoryContext* context, il2cpp::List<Artifact*>* sorted, std::string_view query,
                     bool hide_max)
{
  std::vector<Artifact*> matches;
  const int32_t          count = sorted->Count();
  for (auto* artifact : *sorted) {
    if (!artifact || (hide_max && artifact->IsMaxLevel()))
      continue;
    const auto name = query.empty() ? std::string{} : artifact->Name();
    if (name.empty() || SearchMatches(name, query))
      matches.push_back(artifact);
  }
  if (std::cmp_equal(matches.size(), count))
    return;
  auto unfiltered = il2cpp::GcHandle::Strong(sorted->GetRange(0, count));
  auto owner      = il2cpp::GcHandle::Weak(context);
  auto list       = il2cpp::GcHandle::Weak(sorted);
  if (!unfiltered || !owner || !list || ModSessionSuspended() || !Config::Get().ui.artifact_search
      || artifact_context.Get() != context || query != StripAsciiWhitespace(artifact_query)
      || hide_max != artifact_hide_max_on || context->artifacts().sortedList != sorted)
    return;
  artifact_trimmed_context = std::move(owner);
  artifact_trimmed_list    = std::move(list);
  artifact_unfiltered      = std::move(unfiltered);
  sorted->Clear();
  for (auto* artifact : matches)
    sorted->Add(artifact);
}

void RestoreArtifactFilter()
{
  auto context    = il2cpp::GcHandle::Strong(artifact_trimmed_context.Get<ArtifactHallInventoryContext>());
  auto unfiltered = std::move(artifact_unfiltered);
  auto list       = std::move(artifact_trimmed_list);
  artifact_trimmed_context.Reset();
  if (!context || !unfiltered || !list)
    return;
  const auto data = context.Get<ArtifactHallInventoryContext>()->artifacts();
  if (!data.sortedList || data.sortedList != list.Get() || data.sortedList == data.rawList)
    return;
  data.sortedList->Clear();
  for (auto* artifact : *unfiltered.Get<il2cpp::List<Artifact*>>())
    data.sortedList->Add(artifact);
}

void ArtifactHallInventoryContext_Sort_Hook(auto original, ArtifactHallInventoryContext* _this)
{
  if (!ModSessionSuspended() && artifact_trimmed_context.Get<ArtifactHallInventoryContext>() == _this)
    RestoreArtifactFilter();
  original(_this);

  if (ModSessionSuspended() || !artifact_on_screen || artifact_context.Get<ArtifactHallInventoryContext>() != _this
      || !Config::Get().ui.artifact_search)
    return;
  const std::string query(StripAsciiWhitespace(artifact_query));
  if (query.empty() && !artifact_hide_max_on)
    return;
  auto* gallery = ArtifactGallery();
  if (!gallery || gallery->Context() != _this || !CanvasController::OnScreen(gallery))
    return;
  const auto data = _this->artifacts();
  if (!data.rawList || !data.sortedList || data.rawList == data.sortedList) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[ArtifactSearch] the gallery shows its artifact list directly; not filtering it");
    return;
  }
  FilterArtifacts(_this, data.sortedList, query, artifact_hide_max_on);
}

// Sorts the gallery again, which applies the search, and regenerates its tiles from the result.
bool RefreshArtifactGallery(ArtifactHallInventoryViewController* gallery, ArtifactHallInventoryContext* context)
{
  if (!context || !unity::Alive(gallery->artifactsList()))
    return false;
  context->Sort();
  if (ModSessionSuspended() || ArtifactGallery() != gallery || gallery->Context() != context)
    return false;
  auto* list  = gallery->artifactsList();
  auto* shown = context->Artifacts();
  if (!unity::Alive(list) || !shown)
    return false;
  list->Rebuild(gallery, shown);
  return true;
}

// --- Search boxes ---

unity::RectTransform* SearchRectOf(il2cpp::Object* component)
{
  auto* as_component = component ? component->As<unity::Component>() : nullptr;
  auto* transform    = as_component ? as_component->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

// The first text below `transform` or its nearest ancestor that has one, for the box to take its font from.
unity::TMP_Text* SearchFontSource(unity::Transform* transform)
{
  for (int32_t depth = 0; transform && depth < 8; ++depth, transform = transform->parent())
    if (auto* object = transform->gameObject())
      if (auto* text = object->GetComponentInChildren<unity::TextMeshProUGUI>(); text && text->font())
        return text;
  return nullptr;
}

constexpr std::string_view kSearchBoxName = "CommunityMod_SearchBox";

template <typename T> T* FindSearchControl(unity::RectTransform* parent, std::string_view name)
{
  if (!unity::Alive(parent))
    return nullptr;
  auto* child   = parent->Find(name);
  auto* object  = unity::Alive(child) ? child->gameObject() : nullptr;
  auto* control = object ? object->GetComponent<T>() : nullptr;
  return unity::Alive(control) ? control : nullptr;
}

// A completed control belongs to its parent. Discard a partial hierarchy on any early return.
struct SearchControlRoot {
  il2cpp::GcHandle object;
  bool             complete = false;

  ~SearchControlRoot()
  {
    if (auto* root = object.Get<unity::GameObject>(); root && !complete)
      unity::Destroy(root);
  }
};

unity::RectTransform* CreateSearchPart(std::string_view name, unity::RectTransform* parent, il2cpp::GcHandle& object)
{
  auto* rect = unity::CreateUiObject(name, parent, object);
  if (!rect)
    if (auto* orphan = object.Get<unity::GameObject>())
      unity::Destroy(orphan);
  return rect;
}

// A stretched child of `parent`, inset horizontally and vertically. Inactive until the caller is done with it.
unity::RectTransform* AddSearchPart(unity::RectTransform* parent, std::string_view name, unity::Vector2 inset,
                                    il2cpp::GcHandle& object)
{
  auto* rect = CreateSearchPart(name, parent, object);
  if (rect)
    rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {-2.0f * inset.x, -2.0f * inset.y}, {0.0f, 0.0f});
  return rect;
}

unity::TMP_Text* AddSearchText(unity::RectTransform* area, std::string_view name, il2cpp::Object* font, float font_size,
                               unity::Color color, il2cpp::GcHandle& object)
{
  auto* rect = AddSearchPart(area, name, {}, object);
  auto* text = rect ? object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font);
  text->SetFontSize(font_size);
  text->SetColor(color);
  text->SetAlignment(unity::TMP_Text::Alignment::Left);
  text->SetEnableWordWrapping(false);
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  return text;
}

enum class SearchBoxStyle { Default, EventStore };

// Builds a search box under `parent`, out of any layout: a grey frame around a dark field, with a "Search"
// placeholder, in the font of the nearest text. Built rather than copied from a game screen, so it does not depend on
// which screens have been opened. The caller places it. Null on failure, with `failure` saying why.
unity::TMP_InputField* CreateSearchBox(unity::RectTransform* parent, const char*& failure,
                                       SearchBoxStyle style = SearchBoxStyle::Default)
{
  failure = nullptr;
  if (auto* existing = FindSearchControl<unity::TMP_InputField>(parent, kSearchBoxName))
    return existing;

  auto* font_source = SearchFontSource(parent);
  if (!font_source) {
    failure = "no text nearby to take a font from";
    return nullptr;
  }
  auto*       font        = font_source->font();
  const float source_size = font_source->fontSize();
  // Event Store cards can supply a title font taller than the 40-unit search field's masked text area.
  const bool  event_store    = style == SearchBoxStyle::EventStore;
  const float font_size      = event_store ? std::min(source_size, 24.0f) : source_size;
  const float vertical_inset = event_store ? 4.0f : 8.0f;
  failure = "a Unity UI class is missing";
  // Only the root is kept; the hierarchy owns the parts once they are parented.
  SearchControlRoot root;
  il2cpp::GcHandle  fill, area, text_object, placeholder_object;
  auto*             root_rect = unity::CreateUiObject(kSearchBoxName, parent, root.object);
  auto*             object    = root.object.Get<unity::GameObject>();
  auto*             frame     = root_rect ? object->AddComponent<unity::Image>() : nullptr;
  if (!frame)
    return nullptr;
  frame->SetColor({0.45f, 0.5f, 0.55f, 1.0f});
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);

  auto* fill_rect  = AddSearchPart(root_rect, "Fill", {1.5f, 1.5f}, fill);
  auto* fill_image = fill_rect ? fill.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!fill_image)
    return nullptr;
  fill_image->SetColor({0.04f, 0.07f, 0.1f, 1.0f});
  fill_image->SetRaycastTarget(false);

  auto* area_rect = AddSearchPart(root_rect, "Text Area", {8.0f, vertical_inset}, area);
  if (!area_rect || !area.Get<unity::GameObject>()->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* placeholder =
      AddSearchText(area_rect, "Placeholder", font, font_size, {0.55f, 0.6f, 0.65f, 1.0f}, placeholder_object);
  auto* text = AddSearchText(area_rect, "Text", font, font_size, {0.92f, 0.94f, 0.96f, 1.0f}, text_object);
  if (!placeholder || !text)
    return nullptr;
  placeholder->SetText("Search");

  auto* input = object->AddComponent<unity::TMP_InputField>();
  if (!input)
    return nullptr;
  input->SetTargetGraphic(frame);
  input->SetTextViewport(area_rect);
  input->SetTextComponent(text);
  input->SetPlaceholder(placeholder);
  input->SetFontAsset(font);
  input->SetPointSize(font_size);
  input->SetCaretColor({0.92f, 0.94f, 0.96f, 1.0f});
  for (auto* part : {&fill, &area, &placeholder_object, &text_object})
    part->Get<unity::GameObject>()->SetActive(true);
  object->SetActive(true);
  root.complete = true;
  failure       = nullptr;
  return input;
}

// Places the controls, children of the sort dropdown kept out of any layout, at the dropdown's height and from right
// to left: the search box, then the checkbox. The first starts left of whichever is further left, the dropdown or the
// info button beside it. The info button's edge is measured where it is drawn, in the dropdown's own space, so this
// runs every frame the gallery shows: the header's layout settles after the screen opens, and the info button can
// come and go.
void PlaceArtifactControls(ArtifactHallInventoryViewController* gallery)
{
  auto* sort      = gallery->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  if (!sort_rect)
    return;
  const auto sort_area = sort_rect->rect();
  // The right edge of the next control, as an offset from the dropdown's left edge, where the controls are anchored.
  float right = 0.0f;
  auto* info  = gallery->infoButton();
  if (auto* info_rect = unity::Alive(info) && info->isActiveAndEnabled() ? SearchRectOf(info) : nullptr) {
    const auto info_area = info_rect->rect();
    const auto info_left = info_rect->TransformPoint({info_area.x, info_area.y + info_area.height / 2.0f, 0.0f});
    right                = std::min(right, sort_rect->InverseTransformPoint(info_left).x - sort_area.x);
  }
  right -= kArtifactSearchGap;
  const float height = sort_area.height;

  const auto place = [&](il2cpp::Object* control, float width) {
    if (auto* rect = SearchRectOf(control)) {
      rect->Place({0.0f, 0.5f}, {0.0f, 0.5f}, {1.0f, 0.5f}, {width, height}, {right, 0.0f});
      right -= width + kArtifactSearchGap;
    }
  };
  if (auto* box = ArtifactSearchBox())
    place(box, kSearchBoxHeights * height);
  if (auto* toggle = ArtifactHideMax())
    place(toggle, kHideMaxBoxShare * height + kArtifactSearchGap + kHideMaxLabelWidth);
}

// Adds the box under the sort dropdown. Null when something is missing, which then says what.
const char* CreateArtifactSearchBox(unity::RectTransform* parent)
{
  const char* failure = nullptr;
  auto*       box     = CreateSearchBox(parent, failure);
  if (!box)
    return failure;
  artifact_search_box = il2cpp::GcHandle::Weak(box);
  spdlog::info("[ArtifactSearch] added the search box to the Artifact Gallery");
  return nullptr;
}

// --- Hide max checkbox ---

unity::Image* AddHideMaxImage(unity::RectTransform* parent, std::string_view name, unity::Color color, float inset)
{
  il2cpp::GcHandle object;
  auto*            rect  = CreateSearchPart(name, parent, object);
  auto*            owner = object.Get<unity::GameObject>();
  auto*            image = rect && owner ? owner->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return nullptr;
  rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.5f, 0.5f}, {-2.0f * inset, -2.0f * inset}, {0.0f, 0.0f});
  image->SetColor(color);
  image->SetRaycastTarget(false);
  owner->SetActive(true);
  return image;
}

} // namespace

// Builds a checkbox under `parent`, out of any layout: a square box with a checkmark, and `label` in `font`, sized for
// `height`. Clicking either toggles it. The caller places it. Null on failure, with `failure` saying why.
unity::Toggle* CreateModCheckbox(unity::RectTransform* parent, std::string_view name, std::string_view label_text,
                                 il2cpp::Object* font, float height, bool on, const char*& failure, float box_y,
                                 float label_gap)
{
  failure = nullptr;
  if (auto* existing = FindSearchControl<unity::Toggle>(parent, name)) {
    existing->SetIsOn(on);
    return existing;
  }

  const float side = kHideMaxBoxShare * height;
  failure          = "the checkbox could not be drawn";
  // The hierarchy owns the children once parented; only the toggle is returned.
  SearchControlRoot root;
  il2cpp::GcHandle  box_object, label_object;
  auto*             root_rect = unity::CreateUiObject(name, parent, root.object);
  auto*             object    = root.object.Get<unity::GameObject>();
  if (!root_rect || !object)
    return nullptr;
  auto* toggle = object->AddComponent<unity::Toggle>();
  auto* layout = object->AddComponent<unity::LayoutElement>();
  if (!toggle || !layout)
    return nullptr;
  layout->SetIgnoreLayout(true);

  auto* box_rect = CreateSearchPart("Box", root_rect, box_object);
  auto* box      = box_object.Get<unity::GameObject>();
  auto* border   = box_rect && box ? box->AddComponent<unity::Image>() : nullptr;
  if (!border)
    return nullptr;
  box_rect->Place({0.0f, 0.5f}, {0.0f, 0.5f}, {0.0f, 0.5f}, {side, side}, {0.0f, box_y});
  border->SetColor({0.55f, 0.75f, 0.9f, 1.0f});
  if (!AddHideMaxImage(box_rect, "Fill", {0.04f, 0.09f, 0.14f, 1.0f}, 2.0f))
    return nullptr;
  auto* check = AddHideMaxImage(box_rect, "Check", {0.3f, 0.8f, 1.0f, 1.0f}, side / 4.0f);
  box->SetActive(true);

  if (!check)
    return nullptr;
  if (!label_text.empty()) {
    auto* label_rect = CreateSearchPart("Label", root_rect, label_object);
    auto* label_root = label_object.Get<unity::GameObject>();
    auto* label      = label_rect && label_root ? label_root->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!label)
      return nullptr;
    label_rect->Place({0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 0.5f}, {-(side + label_gap), 0.0f}, {side + label_gap, 0.0f});
    label->SetFont(font);
    label->SetFontSize(0.45f * height);
    label->SetAlignment(unity::TMP_Text::Alignment::Left);
    label->SetColor({1.0f, 1.0f, 1.0f, 1.0f});
    label->SetEnableWordWrapping(false);
    label->SetText(label_text);
    label_root->SetActive(true);
  }

  toggle->SetTargetGraphic(border);
  toggle->SetGraphic(check);
  toggle->SetIsOn(on);
  object->SetActive(true);
  root.complete = true;
  failure       = nullptr;
  return toggle;
}

namespace
{
constexpr std::string_view kArtifactHideMaxName = "CommunityMod_HideMaxArtifacts";

// Builds the Hide max checkbox under the sort dropdown, in the dropdown's font. Null when built, otherwise what is
// missing.
const char* CreateHideMaxCheckbox(unity::RectTransform* parent)
{
  auto* object    = parent->gameObject();
  auto* sort_text = object ? object->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto* font      = sort_text ? sort_text->font() : nullptr;
  if (!font)
    return "the sort dropdown has no label to take the font from";
  const char* failure = nullptr;
  auto*       toggle  = CreateModCheckbox(parent, kArtifactHideMaxName, "Hide max", font, parent->rect().height,
                                          artifact_hide_max_on, failure);
  if (!toggle)
    return failure;
  artifact_hide_max = il2cpp::GcHandle::Weak(toggle);
  spdlog::info("[ArtifactSearch] added the Hide max checkbox to the Artifact Gallery");
  return nullptr;
}

void ShowArtifactSearchBox(bool show)
{
  for (auto* control :
       {static_cast<il2cpp::Object*>(ArtifactSearchBox()), static_cast<il2cpp::Object*>(ArtifactHideMax())})
    if (auto* component = control ? control->As<unity::Component>() : nullptr)
      if (auto* object = component->gameObject())
        object->SetActive(show);
}

void ArtifactHallInventoryViewController_OnDidBindCanvasContext_Hook(auto                                 original,
                                                                     ArtifactHallInventoryViewController* _this)
{
  auto owner = il2cpp::GcHandle::Strong(_this);
  original(_this);
  artifact_observed_gallery = il2cpp::GcHandle::Weak(owner.Get<ArtifactHallInventoryViewController>());
  artifact_refresh_pending  = true;
}

ArtifactHallInventoryViewController* ArtifactSearchOwner()
{
  auto* gallery = ArtifactGallery();
  auto* context = artifact_context.Get<ArtifactHallInventoryContext>();
  return Config::Get().ui.artifact_search && artifact_on_screen && gallery && context && gallery->Context() == context
             ? gallery
             : nullptr;
}

bool InstallArtifactSearch()
{
  using Context = ArtifactHallInventoryContext::Class;
  using Gallery = ArtifactHallInventoryViewController::Class;
  il2cpp::HookSet hooks("ArtifactSearch");
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Context>(Context::Method<void()>("Sort")),
                  ArtifactHallInventoryContext_Sort_Hook);
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Gallery>(Gallery::Method<void()>("OnDidBindCanvasContext")),
                  ArtifactHallInventoryViewController_OnDidBindCanvasContext_Hook);
  if (!hooks.Commit())
    return false;
  search_focus::Fields().RegisterCustom<ArtifactSearchOwner, ArtifactSearchBox>({SectionID::ArtifactHall_Inventory});
  return true;
}

// Follows the box's text, and the setting, while the gallery is on screen.
void ArtifactSearchFrame()
{
  auto* gallery  = ArtifactGallery();
  auto* observed = artifact_observed_gallery.Get<ArtifactHallInventoryViewController>();
  if (!unity::Alive(observed) || !CanvasController::OnScreen(observed))
    observed = gallery && CanvasController::OnScreen(gallery) ? gallery : nullptr;
  if (!observed) {
    if (!gallery && !artifact_on_screen && artifact_previous_section != SectionID::ArtifactHall_Details)
      return;
    artifact_on_screen = false;
    if (const auto section = Hub::CurrentSection(); section != SectionID::ArtifactHall_Inventory)
      artifact_previous_section = section;
    return;
  }
  const bool new_visit = !artifact_on_screen || observed != gallery;
  artifact_on_screen   = true;
  if (observed != gallery) {
    artifact_gallery = il2cpp::GcHandle::Weak(observed);
    gallery          = observed;
  }
  auto* context = gallery->Context();
  if (context != artifact_context.Get<ArtifactHallInventoryContext>()) {
    RestoreArtifactFilter();
    artifact_context         = il2cpp::GcHandle::Weak(context);
    artifact_refresh_pending = true;
  }
  if (new_visit) {
    if (artifact_previous_section != SectionID::ArtifactHall_Details)
      artifact_query.clear();
    artifact_previous_section = SectionID::ArtifactHall_Inventory;
    artifact_refresh_pending  = true;
  }

  const bool enabled         = Config::Get().ui.artifact_search;
  auto*      sort            = gallery->sortWidget();
  auto*      parent          = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  const bool parent_changed  = parent != artifact_controls_parent.Get<unity::RectTransform>();
  const bool setting_changed = enabled != artifact_filter_enabled;
  if (parent_changed) {
    ShowArtifactSearchBox(false);
    artifact_controls_parent = il2cpp::GcHandle::Weak(parent);
    artifact_search_box      = il2cpp::GcHandle::Weak(FindSearchControl<unity::TMP_InputField>(parent, kSearchBoxName));
    artifact_hide_max        = il2cpp::GcHandle::Weak(FindSearchControl<unity::Toggle>(parent, kArtifactHideMaxName));
  }
  if (new_visit || parent_changed || setting_changed) {
    artifact_search_failed   = false;
    artifact_hide_max_failed = false;
  }

  bool box_added    = false;
  bool toggle_added = false;
  // A visible header can provide the font and layout for either control.
  if (enabled && parent && !ArtifactSearchBox() && !artifact_search_failed) {
    if (const char* failure = CreateArtifactSearchBox(parent)) {
      artifact_search_failed = true;
      static bool warned     = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[ArtifactSearch] no search box: {}", failure);
    } else {
      box_added = true;
    }
  }
  if (enabled && parent && parent->rect().height > 0 && !ArtifactHideMax() && !artifact_hide_max_failed) {
    if (const char* failure = CreateHideMaxCheckbox(parent)) {
      artifact_hide_max_failed = true;
      static bool warned       = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[ArtifactSearch] no Hide max checkbox: {}", failure);
    } else {
      toggle_added = true;
    }
  }
  auto* box    = ArtifactSearchBox();
  auto* toggle = ArtifactHideMax();
  if (box && (new_visit || parent_changed || box_added))
    box->SetText(artifact_query);
  if (toggle && (parent_changed || toggle_added))
    toggle->SetIsOn(artifact_hide_max_on);
  if (parent_changed || setting_changed || box_added || toggle_added)
    ShowArtifactSearchBox(enabled);
  if (enabled)
    PlaceArtifactControls(gallery);

  // The checkbox keeps its state while the setting is off, so it comes back as it was.
  const bool hide_max = enabled && toggle ? toggle->isOn() : artifact_hide_max_on;
  auto       text     = enabled && box ? box->text() : std::string();
  // Only a change in the words changes the filter; trailing spaces while typing do not.
  const auto query = StripAsciiWhitespace(text);
  const bool changed =
      setting_changed || hide_max != artifact_hide_max_on || query != StripAsciiWhitespace(artifact_query);
  const bool needs_filter =
      (enabled && (hide_max || !query.empty())) || (context && artifact_trimmed_context.Get() == context);
  artifact_query          = std::move(text);
  artifact_hide_max_on    = hide_max;
  artifact_filter_enabled = enabled;
  if (changed || artifact_refresh_pending)
    artifact_refresh_pending = needs_filter && !RefreshArtifactGallery(gallery, context);
}

void ResetArtifactSearch()
{
  artifact_observed_gallery.Reset();
  artifact_gallery.Reset();
  artifact_context.Reset();
  artifact_controls_parent.Reset();
  artifact_search_box.Reset();
  artifact_trimmed_context.Reset();
  artifact_trimmed_list.Reset();
  artifact_unfiltered.Reset();
  artifact_query.clear();
  artifact_hide_max.Reset();
  artifact_hide_max_on      = false;
  artifact_search_failed    = false;
  artifact_hide_max_failed  = false;
  artifact_filter_enabled   = true;
  artifact_refresh_pending  = false;
  artifact_previous_section = {};
  artifact_on_screen        = false;
}
// --- Exocomps ---

// The Exocomps screen's right-hand panel and the box added above its list. Weak: the panel owns the box.
il2cpp::GcHandle exocomp_observed_panel;
il2cpp::GcHandle exocomp_panel;
il2cpp::GcHandle exocomp_controls_parent;
il2cpp::GcHandle exocomp_search_box;
// The search the owned exocomp list is filtered by; empty for none.
std::string exocomp_query;
// The exocomp_search setting as the list was last filtered.
bool exocomp_filter_enabled = true;
bool exocomp_on_screen      = false;
bool exocomp_bind_pending   = false;
bool exocomp_search_failed  = false;
// A previously visited panel can keep its filtered list while a different one is on screen.
std::vector<il2cpp::GcHandle> filtered_exocomp_lists;

ConsumableItemsViewController* ExocompPanel()
{
  auto* panel = exocomp_panel.Get<ConsumableItemsViewController>();
  return unity::Alive(panel) ? panel : nullptr;
}

unity::TMP_InputField* ExocompSearchBox()
{
  auto* box = exocomp_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The exocomp's name as the list shows it, in the player's language, or its spec's English name when that cannot
// be built.
std::string ExocompName(InventoryItem* item, std::string_view identifier, std::string_view category)
{
  auto* spec = item->ConsumableSpec();
  if (const int64_t loca_id = item->GetLocaId(); loca_id > 0 && identifier.contains("{0}")) {
    // The name's own {0} is the buff's value, as the list fills it.
    auto* value = spec ? il2cpp::Box(ConsumableManager::GetConsumableBuffRankedValueAtPlayerLevel(spec)) : nullptr;
    auto  name  = LocaleUtilities::Localize(identifier, category, il2cpp::Box(loca_id), value);
    // An unknown identifier localizes to itself.
    std::string key(identifier);
    key.replace(key.find("{0}"), 3, std::to_string(loca_id));
    if (!name.empty() && name != key)
      return name;
  }
  return spec ? spec->Name() : std::string();
}

// Regenerates the list from a copy of what the game put in it, without the exocomps that do not match. The game's
// own list is left whole.
void FilterExocomps(ConsumableItemsViewController* panel)
{
  const std::string query(StripAsciiWhitespace(exocomp_query));
  if (query.empty() || !Config::Get().ui.exocomp_search)
    return;
  auto*         list  = panel->inventoryItemList();
  auto*         shown = list ? list->data() : nullptr;
  const int32_t count = shown ? shown->Count() : 0;
  auto          copy  = count > 0 ? il2cpp::GcHandle::Strong(shown->GetRange(0, count)) : il2cpp::GcHandle{};
  auto*         kept  = copy.Get<il2cpp::List<il2cpp::Object*>>();
  if (!kept)
    return;
  auto*      settings   = panel->consumableLocaleSettings();
  auto*      name       = settings ? settings->ConsumableNameIdentifierContext() : nullptr;
  const auto identifier = name ? name->Identifier() : std::string();
  const auto category   = name ? name->Category() : std::string();
  for (int32_t index = count - 1; index >= 0; --index) {
    auto* item  = (*kept)[index];
    auto* entry = item ? item->As<InventoryItem>() : nullptr;
    const auto name  = entry ? ExocompName(entry, identifier, category) : std::string{};
    if (!name.empty() && !SearchMatches(name, query))
      kept->RemoveAt(index);
  }
  if (kept->Count() != count && !ModSessionSuspended() && ExocompPanel() == panel && panel->inventoryItemList() == list
      && unity::Alive(list) && list->data() == shown && Config::Get().ui.exocomp_search
      && query == StripAsciiWhitespace(exocomp_query)) {
    if (list->ClearAndGenerateContents(panel, kept) && !ModSessionSuspended())
      filtered_exocomp_lists.push_back(il2cpp::GcHandle::Weak(list));
  }
}

void ConsumableItemsViewController_UpdateInventoryItemsForSelectedSlotIndex_Hook(auto original,
                                                                                 ConsumableItemsViewController* _this,
                                                                                 int32_t                        index)
{
  auto owner = il2cpp::GcHandle::Strong(_this);
  original(_this, index);
  auto* panel = owner.Get<ConsumableItemsViewController>();
  if (ModSessionSuspended() || !unity::Alive(panel))
    return;
  auto* list = panel->inventoryItemList();
  std::erase_if(filtered_exocomp_lists,
                [list](const il2cpp::GcHandle& entry) { return entry.Get() == list || !unity::Alive(entry.Get()); });
  if (exocomp_on_screen && ExocompPanel() == panel && CanvasController::OnScreen(panel))
    FilterExocomps(panel);
}

// The Clear button's RectTransform while it shows, for a slot whose exocomp can be removed; null while it is hidden.
unity::RectTransform* ShownExocompClearButton(ConsumableItemsViewController* panel)
{
  auto* clear = panel->clearSlotButton();
  if (!unity::Alive(clear) || !unity::ActiveAndEnabled(clear))
    return nullptr;
  auto* rect   = SearchRectOf(clear);
  auto* holder = rect ? rect->parent() : nullptr;
  auto* object = holder ? holder->gameObject() : nullptr;
  auto* fade   = object ? object->GetComponent<unity::CanvasGroup>() : nullptr;
  if (unity::Alive(fade)) {
    const auto alpha = fade->TryCall<"get_alpha", float()>();
    if (alpha && alpha.value <= 0.0f)
      return nullptr;
  }
  return rect;
}

// Puts the box between the header's title and the buttons, at the store button's height, measured where they are
// drawn: the panel's layout settles after the screen opens, and the title and the Clear button change with the slot.
void PlaceExocompSearchBox(ConsumableItemsViewController* panel, unity::TMP_InputField* box)
{
  auto* store       = panel->storeButton();
  auto* store_rect  = unity::Alive(store) ? SearchRectOf(store) : nullptr;
  auto* parent      = store_rect ? store_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* box_rect    = SearchRectOf(box);
  if (!parent_rect || !box_rect)
    return;
  const auto store_area  = store_rect->rect();
  const auto parent_area = parent_rect->rect();
  const auto store_left  = parent_rect->InverseTransformPoint(
      store_rect->TransformPoint({store_area.x, store_area.y + store_area.height / 2.0f, 0.0f}));
  const float height = store_area.height;
  float       right  = store_left.x;
  if (auto* clear_rect = ShownExocompClearButton(panel)) {
    const auto clear_area = clear_rect->rect();
    const auto clear_left = parent_rect->InverseTransformPoint(
        clear_rect->TransformPoint({clear_area.x, clear_area.y + clear_area.height / 2.0f, 0.0f}));
    right = std::min(right, clear_left.x);
  }
  right -= kArtifactSearchGap;
  // The title's right edge, from the width its text needs; without one, half the header stays clear.
  float left   = parent_area.x + parent_area.width / 2.0f;
  auto* title  = panel->selectedCategoryText();
  auto* target = title ? title->Target() : nullptr;
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  if (auto* text_rect = text && unity::Alive(text) ? SearchRectOf(text) : nullptr) {
    const auto text_area = text_rect->rect();
    const auto text_end  = parent_rect->InverseTransformPoint(text_rect->TransformPoint(
        {text_area.x + std::min(text->preferredWidth(), text_area.width), text_area.y, 0.0f}));
    left                 = text_end.x + 2.0f * kArtifactSearchGap;
  }
  const float width = std::max(right - left, 2.0f * height);
  // Anchored at the parent's centre.
  box_rect->Place(
      {0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
      {right - (parent_area.x + parent_area.width / 2.0f), store_left.y - (parent_area.y + parent_area.height / 2.0f)});
}

void ShowExocompSearchBox(bool show)
{
  auto* box = ExocompSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

void ConsumableItemsViewController_OnDidBindCanvasContext_Hook(auto original, ConsumableItemsViewController* _this)
{
  auto owner = il2cpp::GcHandle::Strong(_this);
  original(_this);
  exocomp_observed_panel = il2cpp::GcHandle::Weak(owner.Get<ConsumableItemsViewController>());
  exocomp_bind_pending   = true;
}

ConsumableItemsViewController* ExocompSearchOwner()
{ return Config::Get().ui.exocomp_search && exocomp_on_screen && !exocomp_bind_pending ? ExocompPanel() : nullptr; }

bool InstallExocompSearch()
{
  using Panel = ConsumableItemsViewController::Class;
  il2cpp::HookSet hooks("ExocompSearch");
  IL2CPP_STAGE_AT(hooks,
                  SearchHookEntry<Panel>(Panel::Method<void(int32_t)>("UpdateInventoryItemsForSelectedSlotIndex")),
                  ConsumableItemsViewController_UpdateInventoryItemsForSelectedSlotIndex_Hook);
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Panel>(Panel::Method<void()>("OnDidBindCanvasContext")),
                  ConsumableItemsViewController_OnDidBindCanvasContext_Hook);
  if (!hooks.Commit())
    return false;
  search_focus::Fields().RegisterCustom<ExocompSearchOwner, ExocompSearchBox>({SectionID::Consumables});
  return true;
}

// Follows the box's text, and the setting, while the panel is on screen.
void ExocompSearchFrame()
{
  auto*      panel            = ExocompPanel();
  auto*      observed         = exocomp_observed_panel.Get<ConsumableItemsViewController>();
  const bool observed_visible = unity::Alive(observed) && CanvasController::OnScreen(observed);
  if (!observed_visible)
    observed = panel && CanvasController::OnScreen(panel) ? panel : nullptr;
  if (!observed) {
    exocomp_on_screen = false;
    return;
  }
  const bool rebound   = observed_visible && std::exchange(exocomp_bind_pending, false);
  const bool new_visit = !exocomp_on_screen || observed != panel || rebound;
  exocomp_on_screen    = true;
  if (observed != panel) {
    exocomp_panel = il2cpp::GcHandle::Weak(observed);
    panel         = observed;
  }

  const bool enabled         = Config::Get().ui.exocomp_search;
  auto*      store           = panel->storeButton();
  auto*      button          = unity::Alive(store) ? SearchRectOf(store) : nullptr;
  auto*      parent          = button ? button->parent() : nullptr;
  auto*      rect            = parent ? parent->As<unity::RectTransform>() : nullptr;
  const bool parent_changed  = rect != exocomp_controls_parent.Get<unity::RectTransform>();
  const bool setting_changed = enabled != exocomp_filter_enabled;
  if (parent_changed) {
    ShowExocompSearchBox(false);
    exocomp_controls_parent = il2cpp::GcHandle::Weak(rect);
    exocomp_search_box      = il2cpp::GcHandle::Weak(FindSearchControl<unity::TMP_InputField>(rect, kSearchBoxName));
  }
  if (parent_changed || new_visit || setting_changed)
    exocomp_search_failed = false;

  auto* box       = ExocompSearchBox();
  bool  box_added = false;
  if (enabled && rect && !box && !exocomp_search_failed) {
    const char* failure = nullptr;
    box                 = CreateSearchBox(rect, failure);
    if (box) {
      exocomp_search_box = il2cpp::GcHandle::Weak(box);
      box_added          = true;
      spdlog::info("[ExocompSearch] added the search box to the Exocomps screen");
    } else {
      exocomp_search_failed = true;
      static bool warned    = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[ExocompSearch] no search box: {}", failure);
    }
  }
  if (box && (new_visit || parent_changed || box_added))
    box->SetText(new_visit ? std::string_view{} : std::string_view(exocomp_query));
  if (parent_changed || setting_changed || box_added)
    ShowExocompSearchBox(enabled);
  if (enabled && box)
    PlaceExocompSearchBox(panel, box);

  auto       text        = enabled && box ? box->text() : std::string();
  const bool changed     = StripAsciiWhitespace(text) != StripAsciiWhitespace(exocomp_query);
  exocomp_query          = std::move(text);
  exocomp_filter_enabled = enabled;
  // The game fills the list again, which runs the filter.
  const auto retained_filter = [&] {
    auto* list = panel->inventoryItemList();
    return list && std::ranges::any_of(filtered_exocomp_lists, [list](const il2cpp::GcHandle& entry) {
             return entry.Get() == list;
           });
  };
  if (changed || (new_visit && retained_filter()))
    panel->UpdateInventoryItemsForSelectedSlotIndex(panel->selectedSlotIndex());
}

void ResetExocompSearch()
{
  exocomp_observed_panel.Reset();
  exocomp_panel.Reset();
  exocomp_controls_parent.Reset();
  exocomp_search_box.Reset();
  exocomp_query.clear();
  exocomp_filter_enabled = true;
  exocomp_on_screen      = false;
  exocomp_bind_pending   = false;
  exocomp_search_failed  = false;
  filtered_exocomp_lists.clear();
}
// --- Battle log ---

// The Inbox's Battle Reports tab and the box added to it. Weak: the tab owns the box.
il2cpp::GcHandle battle_log_view;
il2cpp::GcHandle battle_log_search_box;
// The search the reports are filtered by; empty for none.
std::string battle_log_query;
// The battlelog_search setting as the list was last filtered.
bool battle_log_filter_enabled = true;
bool battle_log_search_shown   = false;
// Each report's names by report id, built as reports are filtered. A report's names do not change.
std::unordered_map<int64_t, std::string> battle_log_names;

InboxCombatReportsViewController* BattleLogView()
{
  auto* view = battle_log_view.Get<InboxCombatReportsViewController>();
  return unity::Alive(view) ? view : nullptr;
}

unity::TMP_InputField* BattleLogSearchBox()
{
  auto* box = battle_log_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

// The names a report's row stands for: each side's player or NPC, the enemy's alliance tag and name, and each side's
// ship.
const std::string& BattleLogNames(BattleResultHeader* header)
{
  const int64_t id = header->ID();
  if (battle_log_names.size() >= 1024)
    battle_log_names.clear();
  if (auto found = battle_log_names.find(id); id && found != battle_log_names.end())
    return found->second;
  std::string names;
  const auto  add = [&](const std::string& name) {
    // NPCs without a name of their own localize to "Unknown".
    if (!name.empty() && name != "Unknown")
      names += (names.empty() ? "" : " ") + name;
  };
  for (auto* profile : {header->PlayerUserProfile(), header->EnemyUserProfile()})
    if (profile) {
      const auto name = il2cpp::ToUtf8(profile->name());
      add(name.empty() ? BattleEnemyName(profile->locaId()) : name);
    }
  if (auto* alliance = header->EnemyAllianceProfile()) {
    add(il2cpp::ToUtf8(alliance->tag()));
    add(il2cpp::ToUtf8(alliance->name()));
  }
  add(BattleHullName(header, header->PlayerShipHullId()));
  add(BattleHullName(header, header->EnemyShipHullId()));
  return battle_log_names.insert_or_assign(id, std::move(names)).first->second;
}

// Regenerates the rows from a copy of what the tab put in its list, without the reports that do not match. The
// Inbox's own list is left whole.
void FilterBattleReports(InboxCombatReportsViewController* view)
{
  const auto query = StripAsciiWhitespace(battle_log_query);
  if (query.empty() || !Config::Get().ui.battlelog_search || !BattleLogSearchBox() || BattleLogView() != view)
    return;
  auto*         list  = view->selectableList();
  auto*         shown = list ? list->Data() : nullptr;
  const int32_t count = shown ? shown->Count() : 0;
  auto*         kept  = count > 0 ? shown->GetRange(0, count) : nullptr;
  if (!kept)
    return;
  for (int32_t index = count - 1; index >= 0; --index) {
    auto* item   = (*kept)[index];
    auto* header = item ? item->As<BattleResultHeader>() : nullptr;
    // Anything that is not a report header stays, and so does a report without names to match.
    const std::string* names = header ? &BattleLogNames(header) : nullptr;
    if (names && !names->empty() && !SearchMatches(*names, query))
      kept->RemoveAt(index);
  }
  if (kept->Count() != count) {
    auto* provider = list->provider();
    list->ClearAndGenerateContents(provider ? provider : view, kept);
  }
}

void InboxCombatReportsViewController_PopulateBattleReportList_Hook(auto                              original,
                                                                    InboxCombatReportsViewController* _this)
{
  original(_this);
  FilterBattleReports(_this);
}

// Puts the box left of the buttons under the list, at their height, and clear of the capacity count where that shares
// their row. Measured where they are drawn, in the tab's space: the tab's layout settles after it opens. The buttons
// hide while no report is ticked but keep their place, so a hidden one still marks the row.
void PlaceBattleLogSearchBox(InboxCombatReportsViewController* view, unity::TMP_InputField* box)
{
  auto* box_rect  = SearchRectOf(box);
  auto* parent    = box_rect ? box_rect->parent() : nullptr;
  auto* view_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!view_rect)
    return;
  // A point of `rect`, as a share of its width and height, in the space of the box's parent.
  const auto at = [&](unity::RectTransform* rect, float x, float y) {
    const auto area = rect->rect();
    return view_rect->InverseTransformPoint(
        rect->TransformPoint({area.x + x * area.width, area.y + y * area.height, 0.0f}));
  };
  // The leftmost button.
  unity::RectTransform* button = nullptr;
  for (auto* candidate : {view->exportButton(), view->markAsReadButton()})
    if (auto* rect = candidate && unity::Alive(candidate) ? SearchRectOf(candidate) : nullptr)
      if (!button || at(rect, 0.0f, 0.5f).x < at(button, 0.0f, 0.5f).x)
        button = rect;
  if (!button) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[BattleLogSearch] the Battle Reports tab has no buttons to place the search box by");
    return;
  }
  const auto  bottom = at(button, 0.0f, 0.0f);
  const auto  top    = at(button, 0.0f, 1.0f);
  const float height = top.y - bottom.y;
  const float right  = bottom.x - kArtifactSearchGap;
  float       left   = right - kSearchBoxHeights * height;
  auto*       count  = view->capacityWidget();
  if (auto* rect = count && unity::ActiveAndEnabled(count) ? SearchRectOf(count) : nullptr) {
    const auto count_end = at(rect, 1.0f, 0.5f);
    if (count_end.x < right && count_end.y > bottom.y && count_end.y < top.y)
      left = std::max(left, count_end.x + kArtifactSearchGap);
  }
  const float width     = std::max(right - left, 2.0f * height);
  const auto  view_area = view_rect->rect();
  // Anchored at the parent's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                  {right - (view_area.x + view_area.width / 2.0f),
                   (top.y + bottom.y) / 2.0f - (view_area.y + view_area.height / 2.0f)});
}

void ShowBattleLogSearchBox(bool show)
{
  battle_log_search_shown = show;
  auto* box               = BattleLogSearchBox();
  if (auto* object = box ? box->gameObject() : nullptr)
    object->SetActive(show);
}

void InboxCombatReportsViewController_AboutToShow_Hook(auto original, InboxCombatReportsViewController* _this)
{
  // Keep the query when returning from a report. A rebuilt tab must never inherit an invisible filter.
  if (BattleLogView() != _this || !BattleLogSearchBox())
    battle_log_query.clear();
  original(_this);
  if (BattleLogView() != _this) {
    battle_log_search_box.Reset();
    battle_log_names.clear();
  }
  battle_log_view = il2cpp::GcHandle::Weak(_this);
  if (!Config::Get().ui.battlelog_search) {
    ShowBattleLogSearchBox(false);
    return;
  }
  if (BattleLogSearchBox()) {
    ShowBattleLogSearchBox(true);
    return;
  }
  // The box goes in the buttons' row, which is drawn over the list on a canvas of its own: added to the tab itself, it
  // would show faintly through the row.
  auto*       button      = _this->markAsReadButton();
  auto*       button_rect = button && unity::Alive(button) ? SearchRectOf(button) : nullptr;
  auto*       row         = button_rect ? button_rect->parent() : nullptr;
  auto*       parent      = row ? row->As<unity::RectTransform>() : SearchRectOf(_this);
  const char* failure     = parent ? nullptr : "the Battle Reports tab has no transform to add the search box to";
  auto*       box         = parent ? CreateSearchBox(parent, failure) : nullptr;
  if (!box) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[BattleLogSearch] no search box: {}", failure);
    return;
  }
  battle_log_search_box   = il2cpp::GcHandle::Weak(box);
  battle_log_search_shown = true;
  box->SetText(battle_log_query);
  PlaceBattleLogSearchBox(_this, box);
  // Where it went, in its parent's space, to tell an off-screen box from a missing one.
  if (auto* rect = SearchRectOf(box)) {
    const auto area = rect->rect();
    const auto at   = rect->anchoredPosition();
    const auto tab  = parent->rect();
    spdlog::info("[BattleLogSearch] added the search box to the Inbox's battle reports: {:.0f}x{:.0f} at ({:.0f}, "
                 "{:.0f}) from the centre of its {:.0f}x{:.0f} parent",
                 area.width, area.height, at.x, at.y, tab.width, tab.height);
  }
}

bool InstallBattleLogSearch()
{
  using View = InboxCombatReportsViewController::Class;
  il2cpp::HookSet hooks("BattleLogSearch");
  IL2CPP_STAGE(hooks, View::Method("PopulateBattleReportList", 0),
               InboxCombatReportsViewController_PopulateBattleReportList_Hook);
  IL2CPP_STAGE(hooks, View::Method("AboutToShow", 0), InboxCombatReportsViewController_AboutToShow_Hook);
  return hooks.Commit();
}

// Follows the box's text, and the setting, while the tab is on screen.
void BattleLogSearchFrame()
{
  auto* view = BattleLogView();
  auto* box  = view ? BattleLogSearchBox() : nullptr;
  if (!box || !CanvasController::OnScreen(view))
    return;
  const bool enabled = Config::Get().ui.battlelog_search;
  if (enabled != battle_log_search_shown)
    ShowBattleLogSearchBox(enabled);
  if (enabled)
    PlaceBattleLogSearchBox(view, box);
  auto       text = enabled ? box->text() : std::string();
  const bool changed =
      enabled != battle_log_filter_enabled || StripAsciiWhitespace(text) != StripAsciiWhitespace(battle_log_query);
  battle_log_query          = std::move(text);
  battle_log_filter_enabled = enabled;
  // The tab fills its list again, which runs the filter.
  if (changed)
    view->PopulateBattleReportList();
}

void ResetBattleLogSearch()
{
  battle_log_view.Reset();
  battle_log_search_box.Reset();
  battle_log_query.clear();
  battle_log_filter_enabled = true;
  battle_log_search_shown   = false;
  battle_log_names.clear();
}

// --- Stores ---

// A store search box's size, in the store screen's units.
constexpr float kStoreSearchWidth  = 320.0f;
constexpr float kStoreSearchHeight = 40.0f;
constexpr float    kStoreSearchMinWidth    = 150.0f;
constexpr float    kRefinerySearchWidth    = 360.0f;
constexpr float    kRefinerySearchHeight   = 44.0f;
constexpr float    kRefineryActionGap      = 28.0f;
constexpr uint32_t kStoreFilterRetryFrames = 30;
constexpr uint8_t  kStoreFilterAttempts    = 2;

// The visible store canvas can contain multiple lists. The field is attached to one of them.
struct StoreSearchList {
  il2cpp::GcHandle controller;
  std::string      last_query;
  uint32_t         retry_frames = 0;
  uint8_t          attempts     = 0;
  std::optional<bool> event_store_titles;
};

std::vector<StoreSearchList> store_lists;
il2cpp::GcHandle             store_canvas;
il2cpp::GcHandle             store_screen;
il2cpp::GcHandle             store_search_parent;
il2cpp::GcHandle             store_search_box;
SectionID                    store_section = SectionID::AppInit;
std::string                  store_search_text;
std::string                  store_query;
event_store_search::OfferReturn store_offer_return;
uint32_t                     store_probe_retry_frames = 0;
uint32_t                     store_box_retry_frames   = 0;
// Card names by bundle id, built as cards are filtered. The language only changes with a restart.
std::unordered_map<int64_t, std::string> store_names;
std::unordered_map<std::string, std::string> store_bucket_names;

bool IsTournamentHub(SectionID section)
{ return section == SectionID::Tournament_Group_Selection || section == SectionID::Tournament_Selection; }

bool IsEventStoreTab(ShopListScrollerViewController* store)
{
  auto* tournament = store->TournamentShop();
  // IsStoreSection reads ShopContext before checking the selected tab.
  return tournament && tournament->ShopContext() && tournament->IsStoreSection();
}

auto FindStoreSearchList(ShopListScrollerViewController* store)
{
  return std::ranges::find_if(store_lists,
                              [store](const StoreSearchList& entry) { return entry.controller.Get() == store; });
}

ShopListScrollerViewController* StoreScreen()
{
  auto* store = store_screen.Get<ShopListScrollerViewController>();
  return store && unity::Alive(store->As<unity::Behaviour>()) ? store : nullptr;
}

unity::TMP_InputField* StoreSearchBox()
{
  auto* box = store_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

void SetStoreSearchVisible(unity::TMP_InputField* box, bool visible)
{
  if (auto* object = box ? box->gameObject() : nullptr;
      unity::Alive(object) && object->Get<"activeSelf", bool>() != visible)
    object->SetActive(visible);
}

void ForgetStoreSearchBox()
{
  SetStoreSearchVisible(StoreSearchBox(), false);
  store_search_box.Reset();
  store_box_retry_frames = 0;
}

CanvasController* VisibleStoreCanvas(ShopListScrollerViewController* store)
{
  auto* view = store ? store->As<unity::Behaviour>() : nullptr;
  if (!view || !unity::ActiveAndEnabled(view))
    return nullptr;
  auto* canvas = CanvasController::Of(view);
  return unity::Alive(canvas) && canvas->Visible() ? canvas : nullptr;
}

bool IsCurrentStoreList(ShopListScrollerViewController* store)
{
  auto* canvas = store_canvas.Get<CanvasController>();
  return canvas && store_section == Hub::CurrentSection() && VisibleStoreCanvas(store) == canvas
         && (!IsTournamentHub(store_section) || IsEventStoreTab(store));
}

// The card's name as the store shows it: the name text for the bundle's type, with the bundle id as its parameter.
std::string_view StoreCardName(Bundle* bundle)
{
  const int64_t id = bundle->BundleId();
  if (auto found = store_names.find(id); found != store_names.end())
    return found->second;
  std::string name;
  auto*       settings = BundleDataLocaleSettings::SharedSettings();
  if (auto* context = settings ? settings->GetNameContext(bundle->BundleType()) : nullptr) {
    const auto id_text    = std::to_string(id);
    const auto identifier = context->Identifier();
    name                  = LocaleUtilities::Localize(identifier, context->Category(),
                                                      reinterpret_cast<Il2CppObject*>(il2cpp::NewString(id_text)));
    auto key              = identifier;
    if (const auto parameter = key.find("{0}"); parameter != std::string::npos)
      key.replace(parameter, 3, id_text);
    if (name == key || name == identifier)
      name.clear();
  }
  if (name.empty()) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[StoreSearch] no name for offer {}; offers without one are not filtered", id);
    return {};
  }
  return store_names.emplace(id, std::move(name)).first->second;
}

std::string_view StoreBucketName(BundleBucket* group)
{
  auto* bucket         = group->Bucket();
  auto* translation_id = bucket ? bucket->TransId() : nullptr;
  auto  key            = il2cpp::ToUtf8(translation_id);
  if (key.empty())
    return {};
  if (auto found = store_bucket_names.find(key); found != store_bucket_names.end())
    return found->second;
  // BundleBucketWidget uses the bucket's translation id in this category for the displayed title.
  auto* context = il2cpp::New<LocaleTextContext>(translation_id, il2cpp::NewString("buckets"));
  auto  name    = context ? il2cpp::ToUtf8(Localizer::Localise(context)) : std::string{};
  if (name.empty() || name == key)
    return {};
  return store_bucket_names.emplace(std::move(key), std::move(name)).first->second;
}

struct StoreSearchCard {
  Bundle*       offer = nullptr;
  BundleBucket* group = nullptr;
};

struct EventStoreOfferMatches {
  il2cpp::List<Bundle*>* source = nullptr;
  std::vector<Bundle*>   offers;
};

StoreSearchCard ReadStoreSearchCard(il2cpp::Object* item, bool event_store)
{
  if (!item)
    return {};
  auto* card = item->As<BundleContext>();
  if (auto* group = event_store && card ? card->BundleBucket() : nullptr)
    return {.group = group};
  return {.offer = card ? card->Bundle() : item->As<Bundle>()};
}

std::string_view StoreSearchTitle(const StoreSearchCard& card)
{
  if (card.group)
    return StoreBucketName(card.group);
  return card.offer ? StoreCardName(card.offer) : std::string_view{};
}

// A row with no readable group or offer title stays visible but cannot establish that the list is searchable.
std::optional<bool> StoreCardMatches(const StoreSearchCard& card, std::string_view query,
                                     EventStoreOfferMatches* expanded = nullptr)
{
  const auto title = StoreSearchTitle(card);
  bool       matched = !title.empty() && (query.empty() || SearchMatches(title, query));
  if (matched && !expanded)
    return true;
  bool has_title = !title.empty();
  if (card.group) {
    auto* bundles = card.group->Bundles();
    for (auto* offer : il2cpp::Items(bundles)) {
      const auto name = offer ? StoreCardName(offer) : std::string_view{};
      if (name.empty())
        continue;
      has_title = true;
      if (query.empty() || SearchMatches(name, query)) {
        if (!expanded)
          return true;
        matched = true;
        if (!expanded->source)
          expanded->source = bundles;
        expanded->offers.push_back(offer);
      }
    }
  }
  return has_title ? std::optional{matched} : std::nullopt;
}

bool HasEventStoreTitles(ShopListScrollerViewController* store)
{
  auto*         list  = store->bundleScroller();
  auto*         data  = list ? list->data() : nullptr;
  const int32_t count = data ? data->Count() : 0;
  for (int32_t index = 0; index < count; ++index)
    if (StoreCardMatches(ReadStoreSearchCard((*data)[index], true), {}).value_or(false))
      return true;
  return false;
}

il2cpp::GcHandle BuildEventStoreOfferCards(ShopListScrollerViewController* store, const EventStoreOfferMatches& matches,
                                           std::unordered_set<int64_t> existing_ids)
{
  if (!matches.source)
    return {};
  auto* tournament = store->TournamentShop();
  auto* root       = tournament ? tournament->RootOffers() : nullptr;
  if (!root)
    return {};
  // The native detail view selects a card by exact pointer in this catalog.
  std::unordered_set<Bundle*> present;
  for (auto* offer : il2cpp::Items(root))
    present.insert(offer);

  auto  input  = il2cpp::GcHandle::Strong(matches.source->GetRange(0, 0));
  auto* offers = input.Get<il2cpp::List<Bundle*>>();
  if (!offers)
    return {};
  for (auto* offer : matches.offers) {
    const int64_t id = offer->BundleId();
    if (id != 0 && present.contains(offer) && existing_ids.insert(id).second
        && !offers->TryCall<"Add", void(Bundle*)>(offer))
      return {};
  }
  if (offers->Count() == 0)
    return {};
  // The native factory applies store eligibility rules and creates normal offer contexts.
  auto  result = il2cpp::GcHandle::Strong(BuildShopOfferCards(offers));
  auto* cards  = result.Get<il2cpp::List<il2cpp::Object*>>();
  if (!cards || (cards->Count() > 0 && !store->PrepareSearchOfferCards(cards)))
    return {};
  return result;
}

std::optional<bool> OrderEventStoreResults(il2cpp::List<il2cpp::Object*>* cards, int32_t count,
                                           il2cpp::List<il2cpp::Object*>* source)
{
  struct Result {
    il2cpp::Object* item;
    int32_t         original_index;
    bool            is_offer;
  };
  std::vector<Result>  results;
  std::vector<int32_t> slots;
  for (int32_t index = 0; index < count; ++index) {
    auto*      item = (*cards)[index];
    const auto card = ReadStoreSearchCard(item, true);
    if (card.offer || card.group) {
      results.push_back({item, index, card.offer != nullptr});
      slots.push_back(index);
    }
  }
  const auto offer_first = [](const Result& result) { return result.is_offer; };
  if (std::ranges::is_partitioned(results, offer_first))
    return false;
  // Only offer and bucket cards exchange slots. Other cards keep their positions.
  std::stable_partition(results.begin(), results.end(), offer_first);
  // Root the native cards while overwriting slots. The caller roots the newly built offer cards.
  auto source_root = il2cpp::GcHandle::Strong(source);
  if (!source_root)
    return {};
  for (size_t index = 0; index < results.size(); ++index) {
    const auto& result = results[index];
    if (result.original_index != slots[index]
        && !cards->TryCall<"set_Item", void(int32_t, il2cpp::Object*)>(slots[index], result.item))
      return {};
  }
  return true;
}

// Build the visible search results from a copy of the native list.
bool FilterStore(ShopListScrollerViewController* store, std::string_view query, bool event_store)
{
  auto* list  = store->bundleScroller();
  auto* shown = list ? list->data() : nullptr;
  if (!shown)
    return false;
  const int32_t count = shown->Count();
  if (count == 0)
    return true;
  auto  copy = il2cpp::GcHandle::Strong(shown->GetRange(0, count));
  auto* kept = copy.Get<il2cpp::List<il2cpp::Object*>>();
  if (!kept || kept->Count() != count)
    return false;
  std::string event_terms;
  if (event_store) {
    event_terms = query;
    std::ranges::replace(event_terms, '/', ' ');
  }
  const auto                  match_query   = event_store ? std::string_view(event_terms) : query;
  const bool                  order_results = event_store && !StripAsciiWhitespace(SearchText(match_query)).empty();
  EventStoreOfferMatches      expanded;
  std::unordered_set<int64_t> visible_offer_ids;
  std::vector<int32_t>        remove;
  for (int32_t index = 0; index < count; ++index) {
    const auto card = ReadStoreSearchCard((*kept)[index], event_store);
    const auto matches = StoreCardMatches(card, match_query, order_results ? &expanded : nullptr);
    if (!matches.value_or(true))
      remove.push_back(index);
    else if (order_results && card.offer)
      visible_offer_ids.insert(card.offer->BundleId());
  }
  for (int32_t index : remove | std::views::reverse)
    kept->RemoveAt(index);
  if (kept->Count() != count - static_cast<int32_t>(remove.size()))
    return false;

  // Retain matching groups, even if the native factory declines to display one of their offers directly.
  auto       promoted = BuildEventStoreOfferCards(store, expanded, std::move(visible_offer_ids));
  const auto added    = il2cpp::Items(promoted.Get<il2cpp::List<il2cpp::Object*>>());
  for (auto* item : added)
    if (!kept->TryCall<"Add", void(il2cpp::Object*)>(item))
      return false;
  const int32_t remaining = kept->Count();
  const auto    reordered = order_results ? OrderEventStoreResults(kept, remaining, shown) : std::optional{false};
  if (!reordered)
    return false;
  if (ModSessionSuspended() || !IsCurrentStoreList(store) || !Config::Get().ui.store_search || query != store_query
      || store->bundleScroller() != list || !unity::Alive(list) || list->data() != shown)
    return false;
  return (remove.empty() && added.empty() && !*reordered) || list->ClearAndGenerateContents(store, kept);
}

// Use local coordinates in the field's parent so the placement anchor can be another part of the same view.
void PlaceStoreField(unity::RectTransform* box, const unity::Rect& parent, unity::Vector2 pivot, unity::Vector2 size,
                     unity::Vector2 position)
{
  box->Place({0.5f, 0.5f}, {0.5f, 0.5f}, pivot, size,
             {position.x - (parent.x + parent.width / 2.0f), position.y - (parent.y + parent.height / 2.0f)});
}

// The label can stretch across the toolbar. Measure the text itself in the field parent's coordinates.
std::optional<float> RefineStatusRight(unity::RectTransform* space, TextLocalizer* status)
{
  auto* target = unity::Alive(status) ? status->Target() : nullptr;
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  auto* rect   = unity::ActiveAndEnabled(text) ? SearchRectOf(text) : nullptr;
  if (!rect)
    return std::nullopt;
  const auto bounds = text->TryCall<"get_textBounds", unity::Bounds()>();
  if (!bounds || bounds.value.extents.x <= 0)
    return std::nullopt;
  const auto x = [&](float edge) {
    return space->InverseTransformPoint(rect->TransformPoint({edge, bounds.value.center.y, 0.0f})).x;
  };
  return std::max(x(bounds.value.center.x - bounds.value.extents.x), x(bounds.value.center.x + bounds.value.extents.x));
}

bool IsRefinerySearchSection(SectionID section)
{ return section == SectionID::Shop_Refining_List || section == SectionID::Shop_Refining_Bucket_List; }

bool PlaceRefinerySearchInHeader(RefineSelectionHeader* header, unity::RectTransform* parent, const unity::Rect& area,
                                 unity::RectTransform* box)
{
  const float center_x = area.x + area.width / 2.0f;
  const auto  status   = RefineStatusRight(parent, header->StatusText());
  const float left     = status && std::isfinite(*status)
                             ? *status + kArtifactSearchGap + (CurrentBulkSelectionHeader() == header ? 134.f : 0.f)
                             : center_x;
  float       right    = area.x + area.width - kArtifactSearchGap;
  float       y        = area.y + area.height / 2.0f;
  for (auto* control : header->ActionControls()) {
    auto* object = unity::Alive(control) ? control->gameObject() : nullptr;
    if (!object || !object->activeInHierarchy())
      continue;
    const auto bounds = unity::RectTransformUtility::OwnBounds(parent, SearchRectOf(control));
    if (!bounds || bounds.value.extents.x <= 0)
      continue;
    const float action_left = bounds.value.center.x - bounds.value.extents.x;
    if (action_left < center_x)
      continue;
    const float edge = action_left - kRefineryActionGap;
    if (edge < right) {
      right = edge;
      y     = bounds.value.center.y;
    }
  }
  const float width  = std::min(kRefinerySearchWidth, right - std::max(area.x + kArtifactSearchGap, left));
  const float height = std::min(kRefinerySearchHeight, area.height - kArtifactSearchGap);
  if (width < kStoreSearchMinWidth || height <= 0)
    return false;
  y = std::clamp(y, area.y + height / 2.0f, area.y + area.height - height / 2.0f);
  PlaceStoreField(box, area, {1.0f, 0.5f}, {width, height}, {right, y});
  return true;
}

bool PlaceStoreSearchBox(ShopListScrollerViewController* store, RefineSelectionHeader* header,
                         unity::RectTransform* parent, unity::TMP_InputField* box)
{
  auto* box_rect = SearchRectOf(box);
  if (!box_rect)
    return false;
  const auto area = parent->rect();
  if (area.width <= 0 || area.height <= 0)
    return false;
  if (header)
    return PlaceRefinerySearchInHeader(header, parent, area, box_rect);

  auto* grid      = store->bundleScroller();
  auto* grid_rect = grid && unity::Alive(grid->As<unity::Behaviour>()) ? SearchRectOf(grid) : nullptr;
  if (!grid_rect)
    return false;
  const auto grid_area = grid_rect->rect();
  const auto corner    = parent->InverseTransformPoint(
      grid_rect->TransformPoint({grid_area.x + grid_area.width, grid_area.y + grid_area.height, 0.0f}));
  if (IsRefinerySearchSection(store_section)) {
    // Some Refinery lists have no Bulk Refine header.
    const float width = std::min(kStoreSearchWidth, area.width - 2.0f * kArtifactSearchGap);
    if (width < kStoreSearchMinWidth || area.height < kStoreSearchHeight)
      return false;
    const float y = std::clamp(corner.y - kArtifactSearchGap, area.y + kStoreSearchHeight, area.y + area.height);
    PlaceStoreField(box_rect, area, {0.0f, 1.0f}, {width, kStoreSearchHeight}, {area.x + kArtifactSearchGap, y});
  } else {
    PlaceStoreField(box_rect, area, {1.0f, 0.0f}, {kStoreSearchWidth, kStoreSearchHeight},
                    {corner.x - kArtifactSearchGap, corner.y + kArtifactSearchGap / 2.0f});
  }
  return true;
}

bool store_search_installed = false;

ShopListScrollerViewController* StoreSearchOwner()
{
  auto* store = StoreScreen();
  return Config::Get().ui.store_search && store && IsCurrentStoreList(store) ? store : nullptr;
}

bool InstallStoreSearch()
{
  store_search_installed = EnsureShopCatalogRegeneration();
  if (store_search_installed)
    search_focus::Fields().RegisterCustom<StoreSearchOwner, StoreSearchBox>(
        {SectionID::Shop_Refining_List, SectionID::Shop_Refining_Bucket_List});
  return store_search_installed;
}

void SelectStoreSearchScreen()
{
  if (IsCurrentStoreList(StoreScreen()))
    return;
  const auto section = Hub::CurrentSection();
  const bool from_event_store =
      IsTournamentHub(store_section) && store_screen && Config::Get().ui.store_search && !store_search_text.empty();
  auto*      sections      = (from_event_store || store_offer_return) ? Hub::Sections() : nullptr;
  const bool changing      = sections && sections->IsSectionChangeInProgress();
  bool       opening_offer = section == SectionID::Shop_Showcase;
  // A transition can hide the store before CurrentSection is updated.
  if (!opening_offer && IsTournamentHub(section) && changing) {
    auto*      activation = sections->Activation();
    const auto next       = activation ? activation->TryNextSection() : il2cpp::CallResult<SectionID>{};
    opening_offer         = next && next.value == SectionID::Shop_Showcase;
  }
  using event_store_search::Destination;
  auto destination = opening_offer ? Destination::Offer : Destination::Unresolved;
  if (!opening_offer && !changing && store_offer_return.PendingIn(section)) {
    // The foreground tournament retains its tab context even when its shop list is hidden.
    auto* foreground = search_focus::Foreground();
    auto* context    = foreground ? foreground->Context() : nullptr;
    auto* tournament = context ? context->As<TournamentShopContext>() : nullptr;
    if (tournament && tournament->ShopContext() && !tournament->IsStoreSection())
      destination = Destination::OtherTab;
  }
  const auto source        = from_event_store ? std::optional{store_section} : std::nullopt;
  const bool viewing_offer = store_offer_return.Visit(section, destination, source, store_search_text);

  // Regeneration can precede opening its canvas. Probe again after layout without polling hidden stores every frame.
  if (store_probe_retry_frames && section == store_section) {
    --store_probe_retry_frames;
    return;
  }
  std::erase_if(store_lists, [](const StoreSearchList& entry) { return !unity::Alive(entry.controller.Get()); });
  auto*                           previous_canvas = store_canvas.Get<CanvasController>();
  ShopListScrollerViewController* store           = nullptr;
  CanvasController*               canvas          = nullptr;
  for (auto it = store_lists.rbegin(); !viewing_offer && it != store_lists.rend(); ++it) {
    auto* candidate        = it->controller.Get<ShopListScrollerViewController>();
    auto* candidate_canvas = VisibleStoreCanvas(candidate);
    if (!candidate_canvas || (IsTournamentHub(section) && !IsEventStoreTab(candidate)))
      continue;
    const bool same_visit = section == store_section && candidate_canvas == previous_canvas;
    if (!store || same_visit) {
      store  = candidate;
      canvas = candidate_canvas;
    }
    if (same_visit)
      break;
  }

  if (canvas != previous_canvas || section != store_section) {
    store_search_text.clear();
    store_query.clear();
  }
  store_canvas             = il2cpp::GcHandle::Weak(canvas);
  store_screen             = il2cpp::GcHandle::Weak(store);
  store_section            = section;
  store_probe_retry_frames = canvas ? 0 : 15;
  ForgetStoreSearchBox();
  store_search_parent.Reset();
  if (store) {
    if (IsTournamentHub(section))
      if (auto entry = FindStoreSearchList(store);
          entry != store_lists.end() && !(store_offer_return && entry->event_store_titles.value_or(false)))
        entry->event_store_titles.reset();
    spdlog::debug("[StoreSearch] selected a store in section {}", static_cast<int32_t>(section));
  }
}

void RefreshStoreCatalogs()
{
  // Regeneration can synchronously notify the hook again. Take a snapshot of the owners that need it.
  std::vector<il2cpp::GcHandle> pending;
  for (auto& entry : store_lists) {
    auto* store = entry.controller.Get<ShopListScrollerViewController>();
    if (!IsCurrentStoreList(store))
      continue;
    if (entry.last_query != store_query) {
      entry.last_query = store_query;
      entry.attempts   = 0;
    } else if (!entry.retry_frames || --entry.retry_frames > 0) {
      continue;
    }
    // Arm the next attempt before calling native code, which might leave without notifying the shared hook.
    entry.retry_frames = ++entry.attempts < kStoreFilterAttempts ? kStoreFilterRetryFrames : 0;
    pending.push_back(il2cpp::GcHandle::Strong(store));
  }
  for (const auto& owner : pending) {
    auto* store = owner.Get<ShopListScrollerViewController>();
    if (!ModSessionSuspended() && IsCurrentStoreList(store))
      store->RegenerateSortedBundles(true);
  }
}

// Adds the field to the visible store and refreshes its lists when their effective query changes.
void StoreSearchFrame()
{
  if (ModSessionSuspended())
    return;
  if (!Config::Get().ui.store_search)
    store_offer_return.Clear();
  SelectStoreSearchScreen();
  auto* store = StoreScreen();
  if (!store || ModSessionSuspended())
    return;
  bool enabled = Config::Get().ui.store_search;
  if (IsTournamentHub(store_section)) {
    const auto entry = FindStoreSearchList(store);
    if (entry == store_lists.end()) {
      enabled = false;
    } else if (!enabled) {
      entry->event_store_titles.reset();
    } else if (entry->event_store_titles) {
      enabled = *entry->event_store_titles;
    } else {
      enabled = HasEventStoreTitles(store);
      if (auto owner = FindStoreSearchList(store); owner != store_lists.end())
        owner->event_store_titles = enabled;
    }
  }
  auto*      header  = IsRefinerySearchSection(store_section) ? store->refineSelectionHeader() : nullptr;
  if (!unity::Alive(header))
    header = nullptr;
  // The card scroller may be clipped behind the native header. Put the field inside the header's draw hierarchy.
  auto* parent = header ? (unity::ActiveAndEnabled(header) ? SearchRectOf(header) : nullptr) : SearchRectOf(store);
  if (parent != store_search_parent.Get()) {
    ForgetStoreSearchBox();
    store_search_parent = il2cpp::GcHandle::Weak(parent);
    if (!enabled)
      SetStoreSearchVisible(FindSearchControl<unity::TMP_InputField>(parent, kSearchBoxName), false);
  }
  if (!enabled) {
    ForgetStoreSearchBox();
    store_search_text.clear();
  }

  auto* box     = StoreSearchBox();
  bool  adopted = false;
  if (store_box_retry_frames > 0)
    --store_box_retry_frames;
  if (enabled && parent && !box && store_box_retry_frames == 0) {
    const char* failure = nullptr;
    const bool  event_store =
        IsTournamentHub(store_section) || store_section == SectionID::Tournament_Store_Bucket_Content;
    box = CreateSearchBox(parent, failure, event_store ? SearchBoxStyle::EventStore : SearchBoxStyle::Default);
    if (ModSessionSuspended())
      return;
    if (box) {
      store_search_box = il2cpp::GcHandle::Weak(box);
      box->SetText(store_search_text);
      adopted = true;
      if (header)
        if (auto* rect = SearchRectOf(box))
          rect->TryCall<"SetAsLastSibling", void()>();
    } else {
      store_box_retry_frames = 30;
      static bool warned     = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[StoreSearch] no search box: {}", failure);
    }
  }
  const bool placed = box && parent && PlaceStoreSearchBox(store, header, parent, box);
  if (store_offer_return.PendingIn(store_section) && IsCurrentStoreList(store)) {
    // Seed the field only when the list and its search control are ready to take over the draft.
    auto*      tournament = store->TournamentShop();
    const auto bucket     = tournament ? tournament->SelectedBundleBucket() : il2cpp::CallResult<BundleBucket*>{};
    const auto selected   = bucket ? std::optional{bucket.value != nullptr} : std::nullopt;
    if (auto draft = store_offer_return.Take(store_section, selected, placed); !draft.empty()) {
      box->SetText(draft);
      if (auto entry = FindStoreSearchList(store); entry != store_lists.end())
        entry->last_query.clear();
    }
  }
  if (box) {
    if (!ModSessionSuspended() && placed && header && (adopted || !unity::ActiveAndEnabled(box)))
      spdlog::debug("[StoreSearch] showing the field on the Refinery toolbar");
    SetStoreSearchVisible(box, placed);
  }
  if (!ModSessionSuspended()) {
    if (box)
      store_search_text = box->text();
    // A hidden field cannot let the player clear a filter. Retain its draft and show all offers until it returns.
    store_query = placed && unity::ActiveAndEnabled(box) ? StripAsciiWhitespace(store_search_text) : std::string_view{};
    RefreshStoreCatalogs();
  }
}

void ResetStoreSearch()
{
  store_lists.clear();
  store_canvas.Reset();
  store_screen.Reset();
  store_search_parent.Reset();
  store_search_box.Reset();
  store_search_text.clear();
  store_query.clear();
  store_offer_return.Clear();
  store_section            = SectionID::AppInit;
  store_probe_retry_frames = 0;
  store_box_retry_frames   = 0;
  store_names.clear();
  store_bucket_names.clear();
}

// --- Ship construction: Can build ---

// The checkbox on the ship construction list, and whether it is on, kept for the session. Weak: the list owns it.
il2cpp::GcHandle can_build_toggle;
bool             can_build_on = false;
il2cpp::GcHandle can_build_parent;
il2cpp::GcHandle can_build_context;
// The shared sort helper also runs for other contexts. Only the frame thread applies this filter.
thread_local bool can_build_applied = false;
// A failed construction can be retried when the search row is rebuilt.
bool                       can_build_failed = false;
constexpr std::string_view kCanBuildName    = "CommunityMod_CanBuild";

unity::Toggle* CanBuildToggle()
{
  auto* toggle = can_build_toggle.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// Whether a hull's blueprints are all there, so it can be built.
bool CanBuildHull(InventoryItem* item)
{
  const auto state = item->TryBlueprintStatus();
  return !state || state.value == InventoryItem::BlueprintState::UnlockedBlueprints
         || state.value == InventoryItem::BlueprintState::UnlockedSchematics;
}

// Both rosters call the same native helper. Match the actual source, destination and
// comparer before filtering, and pass a rooted copy so callbacks see the full inventory.
thread_local bool officer_hide_max_applied = false;
il2cpp::GcHandle  officer_hide_max_context;
bool              OfficerIsMaxed(InventoryItem* item);

bool MatchesInventorySort(InventorySectionContext* context, InventorySortList* output, InventorySortList* input,
                          InventorySortFilter* filter)
{
  return context && unity::Alive(context) && context->UnsortedInventoryItemList() == static_cast<il2cpp::Object*>(input)
         && context->SortedInventoryItemList() == static_cast<il2cpp::Object*>(output)
         && context->SortOptions() == filter;
}

bool IListSorterHelper_AddRangeWithFilter_Hook(auto original, InventorySortList* output, InventorySortList* input,
                                               InventorySortFilter* filter, const MethodInfo* method)
{
  if ((!can_build_applied && !officer_hide_max_applied) || ModSessionSuspended() || !input || !output
      || input == output)
    return original(output, input, filter, method);
  const auto matches = [&](const il2cpp::GcHandle& handle) {
    return MatchesInventorySort(handle.Get<InventorySectionContext>(), output, input, filter);
  };
  const bool roster =
      officer_hide_max_applied && Config::Get().ui.officer_hide_max && matches(officer_hide_max_context);
  if (!roster && !(can_build_applied && Config::Get().ui.ship_can_build && matches(can_build_context)))
    return original(output, input, filter, method);
  const auto&   current = roster ? officer_hide_max_context : can_build_context;
  const auto    owner   = il2cpp::GcHandle::Strong(current.Get());
  auto*         source  = reinterpret_cast<il2cpp::List<InventoryItem*>*>(input);
  const int32_t count   = source->Count();
  const auto    copy    = count > 0 ? il2cpp::GcHandle::Strong(source->GetRange(0, count)) : il2cpp::GcHandle{};
  auto*         items   = copy.Get<il2cpp::List<InventoryItem*>>();
  if (!owner || !items || items->Count() != count)
    return original(output, input, filter, method);
  for (int32_t index = count - 1; index >= 0; --index)
    if (auto* item = (*items)[index]; item && (roster ? OfficerIsMaxed(item) : !CanBuildHull(item)))
      items->RemoveAt(index);
  if (items->Count() == count || ModSessionSuspended() || current.Get() != owner.Get() || !matches(owner))
    return original(output, input, filter, method);
  return original(output, reinterpret_cast<InventorySortList*>(items), filter, method);
}

// The ship construction list on screen, or null.
IdleSearch                                   ship_list_probe;
ShipConstructionInventoryListViewController* ShipConstructionList()
{
  const auto now = IdleSearch::Clock::now();
  if (!ship_list_probe.Due(now))
    return nullptr;
  for (auto* list : unity::Instances<InventoryListViewController>())
    if (auto* ships = list->As<ShipConstructionInventoryListViewController>();
        ships && CanvasController::OnScreen(ships)) {
      ship_list_probe.Wake();
      return ships;
    }
  ship_list_probe.Miss(now);
  return nullptr;
}

// Puts the checkbox left of the list's search box, at its height, measured where the box is drawn.
void PlaceCanBuildToggle(InventoryListViewController* list, unity::Toggle* toggle)
{
  auto* search      = list->inputField();
  auto* search_rect = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent      = search_rect ? search_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* toggle_rect = SearchRectOf(toggle);
  if (!parent_rect || !toggle_rect)
    return;
  const auto search_area = search_rect->rect();
  const auto parent_area = parent_rect->rect();
  const auto search_left = parent_rect->InverseTransformPoint(
      search_rect->TransformPoint({search_area.x, search_area.y + search_area.height / 2.0f, 0.0f}));
  const float height = search_area.height;
  const float width  = kHideMaxBoxShare * height + kArtifactSearchGap + kHideMaxLabelWidth;
  // Anchored at the parent's centre.
  toggle_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                     {search_left.x - (parent_area.x + parent_area.width / 2.0f) - kArtifactSearchGap,
                      search_left.y - (parent_area.y + parent_area.height / 2.0f)});
}

// The checkbox and the native search field share the same parent.
unity::RectTransform* ListCheckboxParent(unity::RectTransform* search)
{
  auto* parent = search ? search->parent() : nullptr;
  return parent ? parent->As<unity::RectTransform>() : nullptr;
}

// Adds the checkbox beside the list's search box, in its font. Null when built, otherwise what is missing.
const char* CreateCanBuildToggle(unity::RectTransform* parent, unity::RectTransform* search_rect)
{
  auto* font_source = SearchFontSource(search_rect);
  if (!font_source)
    return "no text nearby to take a font from";
  const char* failure = nullptr;
  auto* toggle = CreateModCheckbox(parent, kCanBuildName, "Can build", font_source->font(), search_rect->rect().height,
                                   can_build_on, failure);
  if (!toggle)
    return failure;
  can_build_toggle = il2cpp::GcHandle::Weak(toggle);
  spdlog::info("[CanBuildFilter] added the Can build checkbox to ship construction");
  return nullptr;
}

bool InstallInventoryFilterHook()
{
  using Signature = bool(InventorySortList*, InventorySortList*, InventorySortFilter*);
  il2cpp::HookSet hooks("InventoryFilter");
  IL2CPP_STAGE_AT(
      hooks, SearchHookEntry<InventoryListSorter>(InventoryListSorter::StaticMethod<Signature>("AddRangeWithFilter")),
      IListSorterHelper_AddRangeWithFilter_Hook);
  return hooks.Commit();
}

// Either patch may be enabled independently. The shared native method gets one owner.
bool InstallInventoryFilter()
{
  static const bool installed = InstallInventoryFilterHook();
  return installed;
}

// Adds the checkbox to the ship construction list on screen and sorts the list again when it changes.
void CanBuildFilterFrame()
{
  if (ModSessionSuspended())
    return;

  auto* list        = ShipConstructionList();
  auto* search      = list ? list->inputField() : nullptr;
  auto* search_rect = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent      = ListCheckboxParent(search_rect);
  if (can_build_parent.Get<unity::RectTransform>() != parent) {
    if (auto* previous = CanBuildToggle())
      if (auto* object = previous->gameObject())
        object->SetActive(false);
    can_build_toggle.Reset();
    can_build_parent = il2cpp::GcHandle::Weak(parent);
    can_build_failed = false;
  }

  const bool enabled = Config::Get().ui.ship_can_build;
  auto*      toggle  = CanBuildToggle();
  if (parent && !toggle && !enabled)
    toggle = FindSearchControl<unity::Toggle>(parent, kCanBuildName);
  if (enabled && !toggle && parent && search_rect->rect().height > 0 && !std::exchange(can_build_failed, true)) {
    if (const char* failure = CreateCanBuildToggle(parent, search_rect)) {
      static bool warned = false;
      if (!std::exchange(warned, true))
        spdlog::warn("[CanBuildFilter] no Can build checkbox: {}", failure);
    }
    toggle = CanBuildToggle();
  }
  if (toggle)
    if (auto* object = toggle->gameObject(); object && object->Get<"activeSelf", bool>() != enabled)
      object->SetActive(enabled);
  if (enabled && toggle) {
    PlaceCanBuildToggle(list, toggle);
    can_build_on = toggle->isOn();
  }

  auto* context          = list ? list->CanvasContext() : nullptr;
  auto* previous_context = can_build_context.Get<InventorySectionContext>();
  if (context != previous_context) {
    const auto held_context = il2cpp::GcHandle::Strong(previous_context);
    can_build_context       = il2cpp::GcHandle::Weak(context);
    if (std::exchange(can_build_applied, false))
      if (auto* retired = held_context.Get<InventorySectionContext>(); unity::Alive(retired))
        retired->Sort();
  }
  const bool applied = context && enabled && toggle && can_build_on;
  if (std::exchange(can_build_applied, applied) != applied && context)
    context->Sort();
}

void ResetCanBuildFilter()
{
  ship_list_probe.Wake();
  can_build_toggle.Reset();
  can_build_parent.Reset();
  can_build_context.Reset();
  can_build_on      = false;
  can_build_failed  = false;
  can_build_applied = false;
}

// Puts a checkbox left of an inventory list's search box, at its height, measured where the box is drawn. Controls the
// game shows on the same row just left of the box, such as the Officers screen's total officer level, are skipped.
void PlaceListCheckbox(InventoryListViewController* list, unity::Toggle* toggle)
{
  auto* search      = list->inputField();
  auto* search_rect = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent      = search_rect ? search_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* toggle_rect = SearchRectOf(toggle);
  if (!parent_rect || !toggle_rect)
    return;
  const auto search_area = search_rect->rect();
  const auto parent_area = parent_rect->rect();
  auto       search_left = parent_rect->InverseTransformPoint(
      search_rect->TransformPoint({search_area.x, search_area.y + search_area.height / 2.0f, 0.0f}));
  const float height = search_area.height;
  const float width  = kHideMaxBoxShare * height + kArtifactSearchGap + kHideMaxLabelWidth;
  // Each pass moves past one control that ends at or just right of where the checkbox would end.
  unity::Behaviour* const obstacles[] = {list->totalOfficerLevelWidget(), list->storeButton()};
  for (std::size_t pass = 0; pass < std::size(obstacles); ++pass)
    for (auto* obstacle : obstacles) {
      auto* rect = unity::Alive(obstacle) && unity::ActiveAndEnabled(obstacle) ? SearchRectOf(obstacle) : nullptr;
      if (!rect || rect == toggle_rect)
        continue;
      const auto area = rect->rect();
      const auto left =
          parent_rect->InverseTransformPoint(rect->TransformPoint({area.x, area.y + area.height / 2.0f, 0.0f}));
      const auto right = parent_rect->InverseTransformPoint(
          rect->TransformPoint({area.x + area.width, area.y + area.height / 2.0f, 0.0f}));
      const bool same_row = std::abs(left.y - search_left.y) < height / 2.0f;
      if (same_row && left.x < search_left.x && right.x > search_left.x - width - kArtifactSearchGap)
        search_left.x = left.x;
    }
  // Anchored at the parent's centre.
  toggle_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                     {search_left.x - (parent_area.x + parent_area.width / 2.0f) - kArtifactSearchGap,
                      search_left.y - (parent_area.y + parent_area.height / 2.0f)});
}

// --- Officer presets ---
constexpr float kOfficerPresetsSearchHeights = 7.0f;
// Officer texts by kind and id: full and short names by spec id, synergy groups by OfficerSpec::SynergyLocaId. The
// language only changes with a restart.
enum class OfficerText : int32_t { kFullName, kShortName, kSynergy };
std::map<std::pair<OfficerText, int64_t>, std::string> officer_preset_texts;

// An officer text in the player's language, from the officer roster's texts; empty when there is none.
const std::string& OfficerPresetText(OfficerText kind, int64_t id)
{
  static const std::string none;
  if (id <= 0)
    return none;
  if (auto found = officer_preset_texts.find({kind, id}); found != officer_preset_texts.end())
    return found->second;
  auto* manager  = OfficerManager::Existing();
  auto* settings = manager && unity::Alive(manager) ? manager->LocaleSettings() : nullptr;
  auto* context  = !settings                         ? nullptr
                   : kind == OfficerText::kFullName  ? settings->OfficerFullName()
                   : kind == OfficerText::kShortName ? settings->OfficerShortName()
                                                     : settings->SynergyGroup();
  // Not cached while the texts are not there, so a later search can still find them.
  if (!context)
    return none;
  const auto  identifier = context->Identifier();
  const auto  category   = context->Category();
  std::string text;
  if (const auto slot = identifier.find("{0}"); slot != std::string::npos) {
    text = LocaleUtilities::Localize(identifier, category, il2cpp::Box(id));
    // An unknown identifier localizes to itself.
    auto key = identifier;
    key.replace(slot, 3, std::to_string(id));
    if (text == key)
      text.clear();
  }
  static bool reported = false;
  if (text.empty() && !std::exchange(reported, true))
    spdlog::info("[OfficerPresetSearch] no text from \"{}\" in \"{}\" for {}; presets are matched without it",
                 identifier, category, id);
  return officer_preset_texts.emplace(std::pair{kind, id}, std::move(text)).first->second;
}

// The names a preset stands for: its name, its captain's synergy group, and each officer's full and short names. Read
// from both the row and the preset the server sent, since the screen fills in a row only once it has drawn it.
std::string OfficerPresetNames(OfficerPresetItemContext* item, OfficerPresetSlotParams* saved)
{
  std::string names;
  const auto  add = [&](const std::string& name) {
    if (!name.empty() && names.find(name) == std::string::npos)
      names += (names.empty() ? "" : " ") + name;
  };
  const auto add_officer = [&](int64_t spec_id) {
    add(OfficerPresetText(OfficerText::kFullName, spec_id));
    add(OfficerPresetText(OfficerText::kShortName, spec_id));
  };
  add(il2cpp::ToUtf8(item->PresetName()));
  if (saved)
    add(il2cpp::ToUtf8(saved->Name()));
  auto* officers = item->Officers();
  // Read a rendered captain first, then use the saved first seat for an undrawn row.
  OfficerSpec* captain_spec = nullptr;
  if (auto* captain = il2cpp::At(officers, 0))
    captain_spec = captain->Spec();
  if (!captain_spec && saved) {
    auto*      ids = saved->OfficerIds();
    const auto id  = ids && ids->Count() > 0 ? (*ids)[0] : 0;
    if (auto* service = id > 0 ? spec_service::ExistingSpecService() : nullptr)
      captain_spec = service->Call<"GetOfficerSpec", OfficerSpec*(int64_t)>(id);
  }
  if (captain_spec)
    add(OfficerPresetText(OfficerText::kSynergy, captain_spec->SynergyLocaId()));
  for (auto* officer : il2cpp::Items(officers))
    if (auto* spec = officer ? officer->Spec() : nullptr)
      add_officer(spec->Id());
  // A player's officer has its spec's id.
  if (saved)
    for (const int64_t id : il2cpp::Items(saved->OfficerIds()))
      add_officer(id);
  return names;
}

void PlaceOfficerPresetsSearchBox(OfficerPresetsViewController* view, unity::TMP_InputField* box)
{
  auto* box_rect    = SearchRectOf(box);
  auto* parent      = box_rect ? box_rect->parent() : nullptr;
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  auto* button      = view->fleetPresetButton();
  auto* button_rect = button ? SearchRectOf(button) : nullptr;
  if (!parent_rect || !button_rect)
    return;
  const auto at = [&](unity::RectTransform* rect, float x, float y) {
    const auto area = rect->rect();
    return parent_rect->InverseTransformPoint(
        rect->TransformPoint({area.x + x * area.width, area.y + y * area.height, 0.0f}));
  };
  auto*      visibility = view->fleetPresetButtonVisibility();
  const bool shown      = unity::ActiveAndEnabled(button) && (!visibility || visibility->IsShown());
  auto*      count      = view->slotsCountLocalizer();
  auto*      edge       = shown ? button_rect : (count ? SearchRectOf(count) : nullptr);
  if (!edge)
    edge = button_rect;
  const auto  bottom = at(button_rect, 0.0f, 0.0f);
  const auto  top    = at(button_rect, 0.0f, 1.0f);
  const float height = top.y - bottom.y;
  const float right  = at(edge, 0.0f, 0.5f).x - kArtifactSearchGap;
  const float width  = kOfficerPresetsSearchHeights * height;
  const auto  area   = parent_rect->rect();
  // Anchored at the parent's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, height},
                  {right - (area.x + area.width / 2.0f), (top.y + bottom.y) / 2.0f - (area.y + area.height / 2.0f)});
}

} // namespace

std::string preset_search::Query(OfficerPresetsViewController* view, bool fresh)
{
  auto* button = view->fleetPresetButton();
  auto* rect   = unity::Alive(button) ? SearchRectOf(button) : nullptr;
  auto* header = rect ? rect->parent() : nullptr;
  auto* parent = header ? header->As<unity::RectTransform>() : nullptr;
  if (!parent)
    return {};
  if (!Config::Get().ui.officer_preset_search) {
    if (auto* box = FindSearchControl<unity::TMP_InputField>(parent, kSearchBoxName))
      if (auto* object = box->gameObject())
        object->SetActive(false);
    return {};
  }
  const char* failure = nullptr;
  auto*       box     = CreateSearchBox(parent, failure);
  if (!box)
    return {};
  if (fresh)
    box->SetText("");
  if (auto* object = box->gameObject(); object && !object->activeSelf())
    object->SetActive(true);
  PlaceOfficerPresetsSearchBox(view, box);
  const auto text = box->text();
  return std::string(StripAsciiWhitespace(text));
}

void preset_search::Filter(std::vector<std::size_t>& mapping, il2cpp::Array<OfficerPresetItemContext*>* items,
                           const preset_game::Fields& fields, std::string_view query)
{
  std::unordered_map<int64_t, OfficerPresetSlotParams*> saved;
  if (auto* manager = OfficerManager::Existing(); manager && unity::Alive(manager))
    for (auto* slot : il2cpp::Items(manager->PresetSlots()))
      if (auto* params = slot ? slot->OfficerPresetSlotParams() : nullptr)
        saved.emplace(slot->Id(), params);
  std::erase_if(mapping, [&](std::size_t index) {
    auto* item = (*items)[index];
    if (!item || fields.slot.Read(item) < 0)
      return true;
    const auto found = saved.find(fields.slot.Read(item));
    const auto names = OfficerPresetNames(item, found == saved.end() ? nullptr : found->second);
    return names.empty() || !SearchMatches(names, query);
  });
}

namespace
{
// --- Officers: Hide max ---

// The checkbox on the Officers screen, and whether it is on, kept for the session. Weak: the list owns it.
il2cpp::GcHandle officer_hide_max_toggle;

il2cpp::GcHandle officer_hide_max_parent;
bool             officer_hide_max_on    = false;
int              officer_hide_max_retry = 0;

unity::Toggle* OfficerHideMaxToggle()
{
  auto* toggle = officer_hide_max_toggle.Get<unity::Toggle>();
  return unity::Alive(toggle) ? toggle : nullptr;
}

// Whether an item is an officer at its highest rank and level.
bool OfficerIsMaxed(InventoryItem* item)
{
  auto* officer = item->Officer();
  return officer && officer->IsMaxed();
}

// The Officers screen's list on screen, or null.
IdleSearch                   roster_probe;
OfficerRosterViewController* OfficerRoster()
{
  const auto now = IdleSearch::Clock::now();
  if (!roster_probe.Due(now))
    return nullptr;
  for (auto* list : unity::Instances<InventoryListViewController>())
    if (auto* roster = list->As<OfficerRosterViewController>(); roster && CanvasController::OnScreen(roster)) {
      roster_probe.Wake();
      return roster;
    }
  roster_probe.Miss(now);
  return nullptr;
}

bool InstallOfficerHideMax()
{ return InventoryListTrackingAvailable() && InstallInventoryFilter(); }

// Adds the checkbox to the Officers screen and sorts the list again when it changes.
void OfficerHideMaxFrame()
{
  if (ModSessionSuspended())
    return;
  const bool enabled = Config::Get().ui.officer_hide_max;
  if (!enabled && !officer_hide_max_context.Get() && !officer_hide_max_toggle.Get())
    return;
  auto* roster = OfficerRoster();
  auto* search = roster ? roster->inputField() : nullptr;
  auto* rect   = unity::Alive(search) ? SearchRectOf(search) : nullptr;
  auto* parent = ListCheckboxParent(rect);
  if (officer_hide_max_parent.Get<unity::RectTransform>() != parent) {
    if (auto* previous = OfficerHideMaxToggle())
      if (auto* object = previous->gameObject())
        object->SetActive(false);
    officer_hide_max_toggle.Reset();
    officer_hide_max_parent = il2cpp::GcHandle::Weak(parent);
    officer_hide_max_retry  = 0;
  }

  // The roster can bind before the search row has a size or a font. Remember the
  // preference across rebuilds, but filter only while a visible checkbox owns it.
  const bool ready  = enabled && parent && rect->rect().height > 0;
  auto*      toggle = OfficerHideMaxToggle();
  if (ready && !toggle) {
    if (officer_hide_max_retry > 0) {
      --officer_hide_max_retry;
    } else if (auto* source = SearchFontSource(rect); source && source->font()) {
      const char* failure = nullptr;
      toggle              = CreateModCheckbox(parent, "CommunityMod_HideMaxOfficers", "Hide max", source->font(),
                                              rect->rect().height, officer_hide_max_on, failure);
      if (toggle)
        officer_hide_max_toggle = il2cpp::GcHandle::Weak(toggle);
      else {
        officer_hide_max_retry = 60;
        static bool warned     = false;
        if (failure && !std::exchange(warned, true))
          spdlog::warn("[OfficerHideMax] no Hide max checkbox: {}", failure);
      }
    }
  }
  if (toggle)
    if (auto* object = toggle->gameObject(); object && object->activeSelf() != ready)
      object->SetActive(ready);
  const bool visible = ready && toggle && unity::ActiveAndEnabled(toggle);
  if (visible) {
    PlaceListCheckbox(roster, toggle);
    officer_hide_max_on = toggle->isOn();
  }
  const bool hide = visible && officer_hide_max_on;
  if (!hide && !officer_hide_max_context)
    return;
  auto* section = roster ? roster->CanvasContext() : nullptr;
  auto* context = section ? section->As<OfficerInventorySectionContext>() : nullptr;
  officer_hide_max::UpdateRoster(officer_hide_max_context, officer_hide_max_applied, context, hide);
}

void ResetOfficerHideMax()
{
  roster_probe.Wake();
  officer_hide_max_toggle.Reset();
  officer_hide_max_parent.Reset();
  officer_hide_max_context.Reset();
  officer_hide_max_on      = false;
  officer_hide_max_applied = false;
  officer_hide_max_retry   = 0;
}

// --- Forbidden and Chaos Tech ---

// The last binding candidate and the active screen, exact canvas context, and box it owns.
il2cpp::GcHandle tech_observed_screen;
il2cpp::GcHandle tech_screen;
il2cpp::GcHandle tech_context;
il2cpp::GcHandle tech_search_parent;
il2cpp::GcHandle tech_search_box;
// The active query, and whether the visible grid still needs its rebuild.
std::string tech_query;
bool        tech_refresh_pending = false;
bool        tech_search_failed   = false;
bool        tech_search_enabled  = true;
// Tech names by item, built as the grid is filtered. The language only changes with a restart.
std::unordered_map<int64_t, std::string> tech_names;
// The context whose sorted list the search last trimmed. Weak: the screen owns it.
il2cpp::GcHandle tech_trimmed_context;

ForbiddenTechManagementViewController* TechScreen()
{
  auto* screen = tech_screen.Get<ForbiddenTechManagementViewController>();
  return unity::Alive(screen) ? screen : nullptr;
}

unity::TMP_InputField* TechSearchBox()
{
  auto* box = tech_search_box.Get<unity::TMP_InputField>();
  return unity::Alive(box) ? box : nullptr;
}

bool TechSearchOwns(ForbiddenTechManagementViewController* screen, ForbiddenTechManagementContext* context)
{
  return !ModSessionSuspended() && screen && tech_screen.Get() == screen && tech_context.Get() == context
         && CanvasController::OnScreen(screen) && screen->CanvasContext() == context;
}

// The tech's name as its tile shows it: the screen's name text with the tech's loca id, or else the inventory's.
const std::string& TechName(ForbiddenTechManagementViewController* screen, InventoryItem* item)
{
  const int64_t id = item->GetLocaId();
  if (auto found = tech_names.find(id); found != tech_names.end())
    return found->second;
  std::string name;
  auto*       locale  = screen ? screen->localeSettings() : nullptr;
  auto*       context = locale ? locale->forbiddenTechNameContext() : nullptr;
  if (const auto identifier = context ? context->Identifier() : std::string(); id > 0 && identifier.contains("{0}")) {
    name = LocaleUtilities::Localize(identifier, context->Category(), il2cpp::Box(id));
    // An unknown identifier localizes to itself.
    auto key = identifier;
    key.replace(key.find("{0}"), 3, std::to_string(id));
    if (name == key)
      name.clear();
  }
  if (name.empty()) {
    auto* settings = InventoryItemLocaleSettings::SharedSettings();
    if (auto* fallback = settings ? settings->GetNameContext(item, false) : nullptr)
      name = il2cpp::ToUtf8(Localizer::Localise(fallback));
  }
  return tech_names.emplace(id, std::move(name)).first->second;
}

// Trims the techs the dropdown kept to those that match, in sorted order. The grid, the selection and the details
// panel all index this list, so they stay in step.
void FilterTech(ForbiddenTechManagementViewController* screen, ForbiddenTechManagementContext* context,
                const ForbiddenTechListData& data, std::string_view query, bool restore_selection)
{
  auto list = il2cpp::GcHandle::Strong(data.sortedList);
  auto raw  = il2cpp::GcHandle::Strong(data.rawList);
  if (!list || !raw)
    return;
  auto*                       sorted = list.Get<il2cpp::List<InventoryItem*>>();
  std::vector<InventoryItem*> matches;
  std::vector<std::string>    sample;
  const int32_t               count = sorted->Count();
  auto*   selected       = data.currentIndex >= 0 && data.currentIndex < count ? (*sorted)[data.currentIndex] : nullptr;
  int32_t selected_index = 0;
  for (auto* tech : *sorted) {
    const std::string* name = tech ? &TechName(screen, tech) : nullptr;
    if (name && sample.size() < 3)
      sample.push_back(*name);
    // A tech without a name is kept, rather than hidden by a lookup that failed.
    if (tech && (name->empty() || SearchMatches(*name, query))) {
      if (tech == selected)
        selected_index = static_cast<int32_t>(matches.size());
      matches.push_back(tech);
    }
  }
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[TechSearch] kept {} of {} techs; names read include {}", matches.size(), count,
                 SearchSample(sample));
  if (!TechSearchOwns(screen, context) || !Config::Get().ui.tech_search || tech_query != query
      || context->forbiddenTechList().sortedList != sorted)
    return;
  if (std::cmp_equal(matches.size(), count)) {
    if (restore_selection && data.currentIndex < 0 && count > 0)
      context->SetCurrentIndex(0);
    return;
  }
  auto trimmed = il2cpp::GcHandle::Weak(context);
  if (!trimmed)
    return;
  // Every tech stays in the raw list, which keeps them alive while the sorted copy is rebuilt.
  tech_trimmed_context = std::move(trimmed);
  sorted->Clear();
  for (auto* tech : matches)
    sorted->Add(tech);
  // The stock context uses -1 for no selection and updates the details and HUD through this method.
  context->SetCurrentIndex(matches.empty() ? -1 : selected_index);
}

void ForbiddenTechManagementContext_Sort_Hook(auto original, ForbiddenTechManagementContext* _this)
{
  // Stock Sort rebuilds the sorted view from its raw input and preserves the selected item when possible.
  const bool was_trimmed = !ModSessionSuspended() && tech_trimmed_context.Get() == _this;
  if (was_trimmed)
    tech_trimmed_context.Reset();
  original(_this);

  if (ModSessionSuspended())
    return;
  auto*      screen = TechScreen();
  const bool active = Config::Get().ui.tech_search && !tech_query.empty();
  const auto query  = active && TechSearchOwns(screen, _this) ? tech_query : std::string{};
  if (query.empty()) {
    if (active && tech_context.Get() == _this)
      tech_refresh_pending = true;
    if (was_trimmed) {
      const auto data = _this->forbiddenTechList();
      if (data.currentIndex < 0 && data.sortedList && data.sortedList->Count() > 0)
        _this->SetCurrentIndex(0);
    }
    return;
  }
  const auto data = _this->forbiddenTechList();
  if (!data.rawList || !data.sortedList || data.rawList == data.sortedList) {
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[TechSearch] the screen shows its tech list directly; not filtering it");
    return;
  }
  FilterTech(screen, _this, data, query, was_trimmed);
}

// Puts the box left of the sort dropdown's button, at its height. The sort widget itself is far wider than the button.
void PlaceTechSearchBox(ForbiddenTechManagementViewController* screen, unity::TMP_InputField* box)
{
  auto* sort      = screen->sortWidget();
  auto* sort_rect = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  auto* box_rect  = SearchRectOf(box);
  if (!sort_rect || !box_rect)
    return;
  auto*      dropdown      = sort->dropdown();
  auto*      dropdown_rect = unity::Alive(dropdown) ? SearchRectOf(dropdown) : nullptr;
  auto*      button_rect   = dropdown_rect ? dropdown_rect : sort_rect;
  const auto button_area   = button_rect->rect();
  const auto sort_area     = sort_rect->rect();
  const auto button_left   = sort_rect->InverseTransformPoint(
      button_rect->TransformPoint({button_area.x, button_area.y + button_area.height / 2.0f, 0.0f}));
  const float height = button_area.height;
  // Anchored at the sort widget's centre.
  box_rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {kSearchBoxHeights * height, height},
                  {button_left.x - (sort_area.x + sort_area.width / 2.0f) - kArtifactSearchGap,
                   button_left.y - (sort_area.y + sort_area.height / 2.0f)});
}

void ShowTechSearchBox(unity::TMP_InputField* box, bool show)
{
  if (auto* object = box ? box->gameObject() : nullptr;
      unity::Alive(object) && object->Get<"activeSelf", bool>() != show)
    object->SetActive(show);
}

void RetireTechSearch()
{
  auto box     = il2cpp::GcHandle::Strong(TechSearchBox());
  auto trimmed = il2cpp::GcHandle::Strong(tech_trimmed_context.Get());
  tech_screen.Reset();
  tech_context.Reset();
  tech_search_parent.Reset();
  tech_search_box.Reset();
  tech_query.clear();
  tech_names.clear();
  tech_search_failed   = false;
  tech_refresh_pending = false;
  ShowTechSearchBox(box.Get<unity::TMP_InputField>(), false);
  // Clear the old context's filter before another context can publish results.
  if (!ModSessionSuspended() && trimmed && trimmed.Get() == tech_trimmed_context.Get())
    trimmed.Get<ForbiddenTechManagementContext>()->Sort();
}

void ForbiddenTechManagementViewController_OnDidBindCanvasContext_Hook(auto                                   original,
                                                                       ForbiddenTechManagementViewController* _this)
{
  if (!ModSessionSuspended() && tech_screen.Get() == _this)
    RetireTechSearch();
  original(_this);
  if (!ModSessionSuspended())
    tech_observed_screen = il2cpp::GcHandle::Weak(_this);
}

void ForbiddenTechManagementViewController_OnAboutToReleaseCanvasContext_Hook(
    auto original, ForbiddenTechManagementViewController* _this)
{
  if (!ModSessionSuspended()) {
    if (tech_screen.Get() == _this)
      RetireTechSearch();
    if (tech_observed_screen.Get() == _this)
      tech_observed_screen.Reset();
  }
  original(_this);
}

ForbiddenTechManagementViewController* TechSearchOwner()
{
  auto* screen  = TechScreen();
  auto* context = tech_context.Get<ForbiddenTechManagementContext>();
  return Config::Get().ui.tech_search && context && TechSearchOwns(screen, context) ? screen : nullptr;
}

bool InstallTechSearch()
{
  using Context = ForbiddenTechManagementContext::Class;
  using Screen  = ForbiddenTechManagementViewController::Class;
  il2cpp::HookSet hooks("TechSearch");
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Context>(Context::Method<void()>("Sort")),
                  ForbiddenTechManagementContext_Sort_Hook);
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Screen>(Screen::Method<void()>("OnDidBindCanvasContext")),
                  ForbiddenTechManagementViewController_OnDidBindCanvasContext_Hook);
  IL2CPP_STAGE_AT(hooks, SearchHookEntry<Screen>(Screen::Method<void()>("OnAboutToReleaseCanvasContext")),
                  ForbiddenTechManagementViewController_OnAboutToReleaseCanvasContext_Hook);
  if (!hooks.Commit())
    return false;
  search_focus::Fields().RegisterCustom<TechSearchOwner, TechSearchBox>({SectionID::ForbiddenTech_Management});
  return true;
}

// Follows the box's text, and the setting, while the screen is on screen.
void TechSearchFrame()
{
  if (ModSessionSuspended())
    return;
  auto* screen = TechScreen();
  if (!screen || !CanvasController::OnScreen(screen))
    screen = tech_observed_screen.Get<ForbiddenTechManagementViewController>();
  if (!unity::Alive(screen) || !CanvasController::OnScreen(screen))
    return;
  auto  root    = il2cpp::GcHandle::Strong(screen);
  auto* context = root ? screen->CanvasContext() : nullptr;
  if (!context)
    return;
  if (screen != tech_screen.Get() || context != tech_context.Get()) {
    RetireTechSearch();
    if (ModSessionSuspended() || !unity::Alive(screen) || screen->CanvasContext() != context)
      return;
    tech_screen  = il2cpp::GcHandle::Weak(screen);
    tech_context = il2cpp::GcHandle::Weak(context);
  }

  const bool enabled = Config::Get().ui.tech_search;
  auto*      sort    = screen->sortWidget();
  auto*      parent  = unity::Alive(sort) ? SearchRectOf(sort) : nullptr;
  if (enabled != std::exchange(tech_search_enabled, enabled))
    tech_search_failed = false;
  if (parent != tech_search_parent.Get()) {
    ShowTechSearchBox(TechSearchBox(), false);
    tech_search_box.Reset();
    tech_search_parent = il2cpp::GcHandle::Weak(parent);
    tech_search_failed = false;
  }
  auto* box = TechSearchBox();
  if (!box && parent) {
    box = FindSearchControl<unity::TMP_InputField>(parent, kSearchBoxName);
    if (enabled && !box && !std::exchange(tech_search_failed, true)) {
      const char* failure = nullptr;
      box                 = CreateSearchBox(parent, failure);
      if (!box) {
        static bool warned = false;
        if (!std::exchange(warned, true))
          spdlog::warn("[TechSearch] no search box: {}", failure);
      }
    }
    if (box) {
      tech_search_box = il2cpp::GcHandle::Weak(box);
      box->SetText("");
    }
  }
  ShowTechSearchBox(box, enabled);
  if (enabled && box)
    PlaceTechSearchBox(screen, box);
  if (!TechSearchOwns(screen, context))
    return;
  const auto text  = enabled && box ? box->text() : std::string{};
  const auto query = StripAsciiWhitespace(text);
  if (tech_query != query) {
    tech_query.assign(query);
    tech_refresh_pending = true;
  }
  if (std::exchange(tech_refresh_pending, false) && !screen->TrySortAndRegenerateList()
      && TechSearchOwns(screen, context))
    tech_refresh_pending = true;
}

void ResetTechSearch()
{
  tech_observed_screen.Reset();
  tech_screen.Reset();
  tech_context.Reset();
  tech_search_parent.Reset();
  tech_search_box.Reset();
  tech_trimmed_context.Reset();
  tech_query.clear();
  tech_refresh_pending = false;
  tech_search_failed   = false;
  tech_search_enabled  = true;
  tech_names.clear();
}
} // namespace

void StoreSearchRegenerated(ShopListScrollerViewController* store)
{
  if (!store_search_installed || ModSessionSuspended())
    return;
  store_probe_retry_frames = 0;
  const bool enabled       = Config::Get().ui.store_search;
  const bool event_store   = enabled && IsTournamentHub(Hub::CurrentSection()) && IsEventStoreTab(store);
  // Measure the native list before filtering, including when the query will leave no cards visible.
  const auto titles     = event_store ? std::optional{HasEventStoreTitles(store)} : std::nullopt;
  const bool searchable = titles.value_or(true);
  const auto query      = enabled && searchable && IsCurrentStoreList(store) ? store_query : std::string{};
  const bool applied = query.empty() || FilterStore(store, query, event_store);
  if (ModSessionSuspended())
    return;
  const auto owner = FindStoreSearchList(store);
  if (owner == store_lists.end()) {
    store_lists.push_back({.controller         = il2cpp::GcHandle::Weak(store),
                           .last_query         = query,
                           .retry_frames       = applied ? 0 : kStoreFilterRetryFrames,
                           .event_store_titles = titles});
  } else {
    if (applied || owner->last_query != query)
      owner->attempts = 0;
    owner->last_query   = query;
    owner->retry_frames = !applied && owner->attempts < kStoreFilterAttempts ? kStoreFilterRetryFrames : 0;
    owner->event_store_titles = titles;
  }
}

const Feature kBattleLogSearch{"BattleLogSearch",    &Config::Patches::battlelogsearchhooks, InstallBattleLogSearch,
                               BattleLogSearchFrame, InstallRequirement::kOptional,          ResetBattleLogSearch};
const Feature kArtifactSearch{"ArtifactSearch",    &Config::Patches::artifactsearchhooks, InstallArtifactSearch,
                              ArtifactSearchFrame, InstallRequirement::kOptional,         ResetArtifactSearch};
const Feature kExocompSearch{"ExocompSearch",    &Config::Patches::exocompsearchhooks, InstallExocompSearch,
                             ExocompSearchFrame, InstallRequirement::kOptional,        ResetExocompSearch};
const Feature kCanBuildFilter{"CanBuildFilter",    &Config::Patches::canbuildfilterhooks, InstallInventoryFilter,
                              CanBuildFilterFrame, InstallRequirement::kOptional,         ResetCanBuildFilter};
const Feature kTechSearch{"TechSearch",    &Config::Patches::techsearchhooks, InstallTechSearch,
                          TechSearchFrame, InstallRequirement::kOptional,     ResetTechSearch};
const Feature kStoreSearch{"StoreSearch",    &Config::Patches::storesearchhooks, InstallStoreSearch,
                           StoreSearchFrame, InstallRequirement::kOptional,      ResetStoreSearch};
const Feature kOfficerHideMax{"OfficerHideMax",    &Config::Patches::officerhidemaxhooks, InstallOfficerHideMax,
                              OfficerHideMaxFrame, InstallRequirement::kOptional,         ResetOfficerHideMax};
