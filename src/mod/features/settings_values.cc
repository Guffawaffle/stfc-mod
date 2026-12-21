// Native choice/slider rows reuse the existing models and the page owner's off-screen publication transaction.
// No settings writes occur during native binding, refresh or disposal.
#include "game/settings_values.h"
#include "community_badge.h"
#include "features/features.h"
#include "game/settings_text_entry.h"
#include "runtime_config.h"
#include "settings/native_boolean_callback.h"
#include "settings/native_controls.h"
#include "settings/native_view_state.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <il2cpp/hook.h>
#include <map>
#include <memory>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
using namespace mod_settings;
using namespace mod_settings::native;
struct SettingsValueRow {
  il2cpp::GcHandle context, get, set, query;
  ChoiceSetting*   choice = nullptr;
  SliderSetting*   slider = nullptr;
  int              index  = 0;
};
struct SettingsSliderLayout {
  il2cpp::GcHandle     value, native_text, track;
  std::optional<float> native_alpha, native_y;
  float                applied_y   = 0.0f;
  bool                 hid_raycast = false;
};
struct SettingsSliderEdit {
  il2cpp::GcHandle object, rect, token;
};
struct SettingsSliderBadge {
  il2cpp::GcHandle image, original, applied;
};
struct ChoiceImageTint {
  il2cpp::GcHandle image;
  unity::Color     original{}, applied{};

  bool Capture(unity::Transform* row, std::string_view name, unity::Color tint)
  {
    auto* child  = row->Find(name);
    auto* object = child ? child->gameObject() : nullptr;
    image        = il2cpp::GcHandle::Strong(object ? object->GetComponent<unity::Image>() : nullptr);
    auto* target = image.Get<unity::Image>();
    if (!unity::Alive(target))
      return false;
    const auto color = target->TryCall<"get_color", unity::Color>();
    if (!color)
      return false;
    original = color.value;
    applied  = {tint.r, tint.g, tint.b, original.a};
    return true;
  }

  bool Apply()
  {
    auto* target = image.Get<unity::Image>();
    return unity::Alive(target) && target->TryCall<"set_color", void(unity::Color)>(applied);
  }

  bool Restore()
  {
    if (!image)
      return true;
    auto*      target = image.Get<unity::Image>();
    const auto alive  = unity::TryAlive(target);
    if (!alive)
      return false;
    if (alive.value) {
      const auto color = target->TryCall<"get_color", unity::Color>();
      if (!color)
        return false;
      // A recycled widget may already have another owner's styling.
      const auto& c = color.value;
      if (c.r == applied.r && c.g == applied.g && c.b == applied.b && c.a == applied.a
          && !target->TryCall<"set_color", void(unity::Color)>(original))
        return false;
    }
    image.Reset();
    return true;
  }
};
struct SettingsChoiceTint {
  ChoiceImageTint background, check;
  bool            active = false;

  bool Restore()
  {
    active              = false;
    const bool restored = background.Restore();
    return check.Restore() && restored;
  }
};
struct SettingsValueView {
  il2cpp::GcHandle               widget, context, label, value_label;
  il2cpp::GcHandle               control, selection_group;
  std::optional<bool>            interactable_before;
  bool                           group_detached = false, interactable_applied = false, last_interactable = false;
  std::optional<NativeViewState> state;
  SettingsSliderLayout           slider_layout;
  SettingsSliderEdit             slider_edit;
  SettingsSliderBadge            slider_badge;
  SettingsChoiceTint             choice_tint;
  ChoiceSetting*                 choice = nullptr;
  SliderSetting*                 slider = nullptr;
  PageVisitToken                 visit  = 0;
  std::array<uint64_t, 3>        version{};
  std::string                    label_text, value_text;
  bool                           observed = false, label_applied = false, value_applied = false;
  bool                           rendering = false, requesting = false, clearing = false, revoked = false;
};
struct SettingsValuesState {
  std::map<SettingsOptionContext*, SettingsValueRow>            rows;
  std::map<il2cpp::Object*, std::shared_ptr<SettingsValueView>> views;
  NativeCallback<int>                                           choice_get, query;
  NativeCallback<void, int>                                     choice_set;
  NativeCallback<float>                                         slider_get;
  NativeCallback<void, float>                                   slider_set;
  NativeCallback<void>                                          slider_click;
  std::thread::id                                               thread;
  bool                                                          active = false;
};
SettingsValuesState& ValuesState()
{
  static auto* state = new SettingsValuesState;
  return *state;
}
thread_local SettingsValueView* settings_value_rendering = nullptr;
template <class Native> void    ValueOriginal(Native&& native, SettingsValueView* view = nullptr)
{
  auto* previous = std::exchange(settings_value_rendering, view);
  struct Restore {
    SettingsValueView* previous;
    ~Restore()
    { settings_value_rendering = previous; }
  } restore{previous};
  std::forward<Native>(native)();
}
bool ValuesThread()
{ return ValuesState().active && ValuesState().thread == std::this_thread::get_id(); }
int ValueChoiceGet(Il2CppObject*, const MethodInfo*)
{
  return settings_value_rendering && settings_value_rendering->state ? settings_value_rendering->state->selected() : -1;
}
void  ValueChoiceSet(Il2CppObject*, int, const MethodInfo*) {}
float ValueSliderGet(Il2CppObject*, const MethodInfo*)
{
  return settings_value_rendering && settings_value_rendering->state ? settings_value_rendering->state->number() : 0.0f;
}
void ValueSliderSet(Il2CppObject*, float, const MethodInfo*) {}
int  ValueQuery(Il2CppObject*, const MethodInfo*)
{ return 0; }

std::optional<bool> ValueOwnership(SettingsOptionContext* context)
{
  auto&      rows  = ValuesState().rows;
  const auto found = rows.find(context);
  if (found == rows.end() || found->second.context.Get() != context)
    return false;
  auto&      row       = found->second;
  const auto query     = settings_pages_binding::Query(context);
  const auto callbacks = settings_values_binding::Callbacks(context, row.get.Get(), row.set.Get());
  if (!query || !callbacks)
    return {};
  return query.value && query.value == row.query.Get() && *callbacks;
}
SettingsValueRow* ValueRow(SettingsOptionContext* context)
{
  const auto owned = ValueOwnership(context);
  if (!owned || !*owned)
    return nullptr;
  const auto found = ValuesState().rows.find(context);
  return found != ValuesState().rows.end() && found->second.context.Get() == context ? &found->second : nullptr;
}
std::optional<PageItemIdentity> ValueIdentity(SettingsOptionContext* context)
{
  if (auto* row = ValueRow(context))
    return PageItemIdentity{row->choice ? row->choice->state().id() : row->slider->state().id(),
                            static_cast<size_t>(row->index)};
  return {};
}
std::shared_ptr<SettingsValueView> ValueView(il2cpp::Object* widget)
{
  const auto found = ValuesState().views.find(widget);
  return found == ValuesState().views.end() ? nullptr : found->second;
}
bool SameValue(il2cpp::Object* widget, const std::shared_ptr<SettingsValueView>& view)
{
  if (!view || view->revoked || !IsPageVisitCurrent(view->visit))
    return false;
  const auto current = widget->TryCall<"get_Context", SettingsOptionContext*>();
  if (!current || current.value != view->context.Get() || view->widget.Get() != widget || ValueView(widget) != view
      || !ValueRow(current.value))
    return false;
  // Context and callback ownership reads can reenter native code. Qualify the
  // same row/page again after those reads, before accepting an input or render.
  const auto checked = widget->TryCall<"get_Context", SettingsOptionContext*>();
  return checked && checked.value == current.value && !view->revoked && IsPageVisitCurrent(view->visit)
         && view->context.Get() == current.value && view->widget.Get() == widget && ValueView(widget) == view;
}
// The selection animator switches BG's sprite, the label's font color and Arrow's visibility.
// Tint the images and use rich text for the label so the native animation still owns all three.
bool ShowChoiceTint(SettingsSelectionWidget* widget, const std::shared_ptr<SettingsValueView>& view)
{
  auto& tint = view->choice_tint;
  if (!view->state->value().value_or(false)) {
    tint.Restore();
    return false;
  }
  if (tint.active && unity::Alive(tint.background.image.Get()) && unity::Alive(tint.check.image.Get()))
    return true;
  if (!tint.Restore())
    return false;
  const auto         transform = widget->TryCall<"get_transform", unity::Transform*>();
  auto               root      = il2cpp::GcHandle::Strong(transform ? transform.value : nullptr);
  auto*              row       = root.Get<unity::Transform>();
  SettingsChoiceTint next;
  if (!unity::Alive(row) || !next.background.Capture(row, "BG", {.21f, .45f, .54f, 1})
      || !next.check.Capture(row, "Arrow", {.88f, .98f, 1, 1}) || !SameValue(widget, view))
    return false;
  tint = std::move(next);
  if (tint.background.Apply() && SameValue(widget, view) && tint.check.Apply() && SameValue(widget, view)) {
    tint.active = true;
    return true;
  }
  tint.Restore();
  return false;
}
TextLocalizer* CurrentValueLabel(il2cpp::Object* widget, bool slider, bool number)
{
  if (slider) {
    auto* typed = widget->As<SettingsSliderWidget>();
    return typed ? (number ? typed->ValueLabel() : typed->Label()) : nullptr;
  }
  auto* typed = widget->As<SettingsSelectionWidget>();
  return typed && !number ? typed->Label() : nullptr;
}
SettingsValueControl* CurrentValueControl(il2cpp::Object* widget, bool slider)
{
  if (slider) {
    auto* typed = widget->As<SettingsSliderWidget>();
    return typed ? reinterpret_cast<SettingsValueControl*>(typed->Slider()) : nullptr;
  }
  auto* typed = widget->As<SettingsSelectionWidget>();
  return typed ? reinterpret_cast<SettingsValueControl*>(typed->Toggle()) : nullptr;
}
unity::TMP_Text* SliderText(TextLocalizer* label)
{
  auto* target = label ? label->Target() : nullptr;
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  return unity::Alive(text) ? text : nullptr;
}

unity::RectTransform* SliderTrack(SettingsSliderWidget* widget)
{
  auto* slider    = widget->Slider();
  auto* transform = unity::Alive(slider) ? slider->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

unity::Image* SliderHandleImage(SettingsSliderWidget* widget)
{
  auto*      slider = widget->Slider();
  const auto handle = unity::Alive(slider) ? slider->TryCall<"get_handleRect", unity::RectTransform*>()
                                           : il2cpp::CallResult<unity::RectTransform*>{};
  auto*      object = handle && unity::Alive(handle.value) ? handle.value->gameObject() : nullptr;
  if (!unity::Alive(object))
    return nullptr;
  if (auto* image = object->GetComponent<unity::Image>())
    return image;
  return object->GetComponentInChildren<unity::Image>();
}

bool RestoreSliderBadge(SettingsSliderBadge& badge)
{
  if (!badge.image)
    return true;
  auto*      image = badge.image.Get<unity::Image>();
  const auto alive = unity::TryAlive(image);
  if (!alive)
    return false;
  if (alive.value) {
    const auto current = image->TryCall<"get_sprite", unity::Sprite*>();
    if (!current)
      return false;
    if (current.value == badge.applied.Get()) {
      (void)image->TryCall<"set_sprite", void(unity::Sprite*)>(badge.original.Get<unity::Sprite>());
      const auto restored = image->TryCall<"get_sprite", unity::Sprite*>();
      if (!restored || restored.value == badge.applied.Get())
        return false;
    }
  }
  badge = {};
  return true;
}

void ShowSliderBadge(SettingsSliderWidget* widget, const std::shared_ptr<SettingsValueView>& view)
{
  auto& badge      = view->slider_badge;
  auto  image_root = il2cpp::GcHandle::Strong(SliderHandleImage(widget));
  auto* image      = image_root.Get<unity::Image>();
  if (image && badge.image.Get() == image) {
    const auto current = image->TryCall<"get_sprite", unity::Sprite*>();
    if (!current || current.value == badge.applied.Get())
      return;
  }
  if (!RestoreSliderBadge(badge) || !unity::Alive(image))
    return;
  const auto threshold = image->TryCall<"get_alphaHitTestMinimumThreshold", float>();
  const auto original  = image->TryCall<"get_sprite", unity::Sprite*>();
  // Swap only the artwork. A slider that uses its sprite's alpha for hit testing must keep that artwork.
  if (!threshold || threshold.value != 0.0f || !original || !unity::Alive(original.value))
    return;
  auto original_root = il2cpp::GcHandle::Strong(original.value);
  auto replacement   = il2cpp::GcHandle::Strong(CommunityBadgeSprite());
  if (!original_root || !replacement || replacement.Get() == original.value || !SameValue(widget, view)
      || SliderHandleImage(widget) != image)
    return;
  const auto current = image->TryCall<"get_sprite", unity::Sprite*>();
  if (!current || current.value != original.value)
    return;
  badge               = {std::move(image_root), std::move(original_root), std::move(replacement)};
  const auto changed  = image->TryCall<"set_sprite", void(unity::Sprite*)>(badge.applied.Get<unity::Sprite>());
  const auto observed = image->TryCall<"get_sprite", unity::Sprite*>();
  if (!changed || !observed || observed.value != badge.applied.Get() || !SameValue(widget, view))
    RestoreSliderBadge(badge);
}

void RestoreSliderLayout(SettingsSliderWidget* widget, SettingsSliderLayout& layout, bool keep_value = false)
{
  auto value_root = std::move(layout.value);
  if (auto* value = value_root.Get<unity::GameObject>(); unity::Alive(value)) {
    if (value->activeSelf())
      value->SetActive(false);
    if (!keep_value || value->activeSelf()) {
      unity::Destroy(value);
      value_root.Reset();
    }
  }
  // A reused row can already be rebound. Only undo writes on its same live
  // components when they still carry the presentation values we set.
  if (auto* native = layout.native_text.Get<unity::TMP_Text>(); native && native == SliderText(widget->ValueLabel())) {
    if (layout.native_alpha) {
      const auto color = native->TryCall<"get_color", unity::Color>();
      if (color && color.value.a == 0.0f)
        native->SetColor({color.value.r, color.value.g, color.value.b, *layout.native_alpha});
    }
    if (layout.hid_raycast) {
      const auto raycast = native->TryCall<"get_raycastTarget", bool>();
      if (raycast && !raycast.value)
        native->SetRaycastTarget(true);
    }
  }
  if (auto* track = layout.track.Get<unity::RectTransform>();
      layout.native_y && track && track == SliderTrack(widget)) {
    const auto position = track->anchoredPosition();
    if (std::abs(position.y - layout.applied_y) < 0.01f)
      track->SetAnchoredPosition({position.x, *layout.native_y});
  }
  layout = {};
  if (keep_value)
    layout.value = std::move(value_root);
}

void ReleaseSliderEdit(SettingsSliderEdit& edit)
{
  auto retired = std::exchange(edit, {});
  if (auto* object = retired.object.Get<unity::GameObject>(); unity::Alive(object)) {
    object->SetActive(false);
    unity::Destroy(object);
  }
}

bool SliderEditCurrent(const std::shared_ptr<SettingsValueView>& view, Il2CppObject* token)
{
  if (!ValuesThread() || !token || view->slider_edit.token.Get() != token || !view->slider || view->rendering
      || view->requesting || view->clearing)
    return false;
  auto*      widget = view->widget.Get<il2cpp::Object>();
  auto*      object = view->slider_edit.object.Get<unity::GameObject>();
  const auto visible =
      unity::Alive(object) ? object->TryCall<"get_activeInHierarchy", bool>() : il2cpp::CallResult<bool>{};
  return visible && visible.value && unity::Alive(widget) && SameValue(widget, view)
         && CanUseSettingsControlRow(view->context.Get<SettingsOptionContext>(), view->visit)
         && view->slider_edit.token.Get() == token;
}

void SliderEditClick(Il2CppObject* token, const MethodInfo*)
{
  if (!ValuesThread() || !token)
    return;
  const auto found = std::ranges::find_if(
      ValuesState().views, [token](const auto& entry) { return entry.second->slider_edit.token.Get() == token; });
  if (found == ValuesState().views.end())
    return;
  const auto view = found->second;
  if (!SliderEditCurrent(view, token))
    return;
  auto owned_token = std::make_shared<il2cpp::GcHandle>(il2cpp::GcHandle::Strong(token));
  if (!*owned_token)
    return;
  RunAfterSettingsSearchInput(view->context.Get<SettingsOptionContext>(), view->visit, [view, owned_token] {
    auto* expected = owned_token->Get();
    if (!SliderEditCurrent(view, expected))
      return;
    auto* editor = view->slider->exact_editor;
    if (!editor || !editor->make_text_entry)
      return;
    auto widget = il2cpp::GcHandle::Strong(view->widget.Get());
    auto label  = il2cpp::GcHandle::Strong(view->label.Get());
    if (!widget || !label)
      return;
    if (auto request = editor->make_text_entry();
        request && widget.Get<SettingsSliderWidget>()->Label() == label.Get() && SliderEditCurrent(view, expected))
      OpenTextEntryOnRow(std::move(*request), widget.Get<il2cpp::Object>(), label.Get<TextLocalizer>(), view->visit);
  });
}

void PlaceSliderEdit(SettingsSliderWidget* widget, const std::shared_ptr<SettingsValueView>& view, bool enabled)
{
  using namespace settings_text_entry_binding;
  auto&       edit          = view->slider_edit;
  auto*       side          = view->slider_layout.value.Get<unity::GameObject>();
  const bool  side_active   = unity::Alive(side) && side->activeSelf();
  auto*       text          = side_active ? side->GetComponent<unity::TextMeshProUGUI>() : nullptr;
  auto*       number        = text ? static_cast<unity::TMP_Text*>(text) : SliderText(widget->ValueLabel());
  auto*       transform     = number ? number->transform() : nullptr;
  auto*       target        = transform ? transform->As<unity::RectTransform>() : nullptr;
  auto*       component     = widget->As<unity::Component>();
  auto*       row_transform = component ? component->transform() : nullptr;
  auto*       row           = row_transform ? row_transform->As<unity::RectTransform>() : nullptr;
  const auto  glyph = target ? number->TryCall<"get_textBounds", unity::Bounds>() : il2cpp::CallResult<unity::Bounds>{};
  const auto  visible = target ? number->TryCall<"get_isActiveAndEnabled", bool>() : il2cpp::CallResult<bool>{};
  const auto  color   = target ? number->TryCall<"get_color", unity::Color>() : il2cpp::CallResult<unity::Color>{};
  const auto  box     = target ? target->rect() : unity::Rect{};
  const float left    = glyph ? std::max(box.x, glyph.value.center.x - glyph.value.extents.x) : box.x;
  const float right   = glyph ? std::min(box.x + box.width, glyph.value.center.x + glyph.value.extents.x) : left;
  const float height  = glyph ? std::min(box.height, glyph.value.extents.y * 2) : 0;
  if (!enabled || !row || !target || !visible || !visible.value || !color || color.value.a <= 0 || !glyph
      || !std::isfinite(right - left) || !std::isfinite(glyph.value.center.y) || right <= left || !std::isfinite(height)
      || height <= 0 || !ValuesState().slider_click.method()) {
    if (auto* object = edit.object.Get<unity::GameObject>(); unity::Alive(object) && object->activeSelf())
      object->SetActive(false);
    return;
  }
  try {
    if (!edit.object) {
      auto part    = Object("CommunityMod_SliderEdit", row);
      edit.object  = std::move(part.root);
      edit.rect    = il2cpp::GcHandle::Weak(part.rect);
      edit.token   = il2cpp::GcHandle::Strong(il2cpp::Allocate<SettingsEditorToken>());
      auto* image  = Image(part, {.18f, .34f, .43f, .015f});
      auto* button = Add<unity::Button>(part.object);
      Checked<"set_targetGraphic", void(unity::Image*)>(button, image);
      auto* ignore = Add<unity::LayoutElement>(part.object);
      Checked<"set_ignoreLayout", void(bool)>(ignore, true);
      BindClick(button, edit.token.Get<SettingsEditorToken>(), ValuesState().slider_click.method());
    }
    auto* rect = edit.rect.Get<unity::RectTransform>();
    if (!rect || !SameValue(widget, view)) {
      ReleaseSliderEdit(edit);
      return;
    }
    const float center_y = box.y + std::clamp(glyph.value.center.y - box.y, height * .5f, box.height - height * .5f);
    const auto  low      = row->InverseTransformPoint(target->TransformPoint({left, center_y - height * .5f, 0}));
    const auto  high     = row->InverseTransformPoint(target->TransformPoint({right, center_y + height * .5f, 0}));
    const auto  row_box  = row->rect();
    Layout(rect, {std::abs(high.x - low.x), std::abs(high.y - low.y)},
           {(low.x + high.x - row_box.width) * .5f - row_box.x, (low.y + high.y - row_box.height) * .5f - row_box.y});
    auto* object = edit.object.Get<unity::GameObject>();
    if (!object->activeSelf() && SameValue(widget, view))
      object->SetActive(true);
  } catch (...) {
    ReleaseSliderEdit(edit);
  }
}

void PlaceSliderValue(SettingsSliderWidget* widget, const std::shared_ptr<SettingsValueView>& view, bool editable)
{
  auto& layout    = view->slider_layout;
  auto* native    = SliderText(widget->ValueLabel());
  auto* track     = SliderTrack(widget);
  auto* component = widget->As<unity::Component>();
  auto* transform = component ? component->transform() : nullptr;
  auto* row       = transform ? transform->As<unity::RectTransform>() : nullptr;
  auto* name      = SliderText(widget->Label());
  auto* slider    = widget->Slider();
  auto* handle    = slider ? slider->Get<"handleRect", unity::RectTransform*>() : nullptr;
  auto* area      = handle && handle->parent() ? handle->parent()->As<unity::RectTransform>() : nullptr;
  auto* parent    = track ? track->parent() : nullptr;
  auto* label     = name && name->transform() ? name->transform()->As<unity::RectTransform>() : nullptr;
  if (!native || !track || !row || !name || !label || !area || !parent) {
    RestoreSliderLayout(widget, layout);
    return;
  }
  if ((layout.native_text && layout.native_text.Get() != native) || (layout.track && layout.track.Get() != track))
    RestoreSliderLayout(widget, layout);

  const auto  color      = native->TryCall<"get_color", unity::Color>();
  const auto  raycast    = native->TryCall<"get_raycastTarget", bool>();
  const auto  text       = name->TryCall<"get_textBounds", unity::Bounds>();
  const auto  row_box    = row->rect();
  const auto  knob       = handle->rect();
  const auto  slide      = area->rect();
  auto*       font_asset = native->font();
  const float font       = native->fontSize();
  if (!color || !raycast || !text || !font_asset || text.value.extents.x <= 0 || row_box.width <= 0
      || row_box.height <= 0 || knob.width <= 0 || !std::isfinite(font) || font <= 0) {
    RestoreSliderLayout(widget, layout);
    return;
  }

  const auto middle = unity::Vector3{row_box.x + row_box.width / 2, row_box.y + row_box.height / 2, 0};
  const auto in_row = [row](unity::RectTransform* part, float x, float y) {
    return row->InverseTransformPoint(part->TransformPoint({x, y, 0}));
  };
  const float knob_x = knob.x + knob.width / 2;
  const float knob_y = knob.y + knob.height / 2;
  const float half   = std::abs(in_row(handle, knob.x, knob_y).x - in_row(handle, knob_x, knob_y).x);
  const float gap    = 0.6f * font;
  const float right  = in_row(area, slide.x, slide.y).x - half - gap;
  const float help   = name->fontSize() * (kInlineHelpSize + kInlineHelpGap);
  const float left   = in_row(label, text.value.center.x + text.value.extents.x + help, text.value.center.y).x + gap;
  const float width  = right - std::max(row_box.x, left);
  const auto  from   = parent->InverseTransformPoint(handle->TransformPoint({knob_x, knob_y, 0}));
  const auto  to     = parent->InverseTransformPoint(row->TransformPoint(middle));
  const float rise   = to.y - from.y;
  if (!std::isfinite(width) || !std::isfinite(rise) || width < 2.0f * font) {
    RestoreSliderLayout(widget, layout, /*keep_value=*/true);
    return;
  }

  auto*            object = layout.value.Get<unity::GameObject>();
  auto*            number = unity::Alive(object) ? object->GetComponent<unity::TextMeshProUGUI>() : nullptr;
  il2cpp::GcHandle created;
  if (!number) {
    auto* rect = unity::CreateUiObject("CommunityMod_SliderValue", row, created);
    object     = created.Get<unity::GameObject>();
    number     = rect ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
    if (!number) {
      if (object)
        unity::Destroy(object);
      RestoreSliderLayout(widget, layout);
      return;
    }
    number->SetAlignment(static_cast<unity::TMP_Text::Alignment>(0x204)); // TextMeshPro MiddleRight
    number->SetEnableWordWrapping(false);
    number->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
    number->SetRichText(true);
    number->SetRaycastTarget(false);
    if (auto* element = object->AddComponent<unity::LayoutElement>())
      element->SetIgnoreLayout(true);
    layout.value = il2cpp::GcHandle::Weak(object);
  }
  auto* place = object->GetComponent<unity::RectTransform>();
  if (!place || !layout.value || !SameValue(widget, view) || SliderTrack(widget) != track
      || SliderText(widget->ValueLabel()) != native) {
    if (created && !layout.value)
      unity::Destroy(object);
    RestoreSliderLayout(widget, layout);
    return;
  }

  if (number->font() != font_asset)
    number->SetFont(font_asset);
  number->SetFontSize(font);
  number->SetText(editable ? "<u>" + view->value_text + "</u>" : view->value_text);
  const auto preferred = number->TryCall<"get_preferredWidth", float>();
  if (!preferred || !std::isfinite(preferred.value) || preferred.value <= 0 || !SameValue(widget, view)) {
    RestoreSliderLayout(widget, layout);
    return;
  }
  if (preferred.value > width) {
    // Reuse the inactive label on the next measurement as the text or row width changes.
    RestoreSliderLayout(widget, layout, /*keep_value=*/true);
    return;
  }
  layout.native_text = il2cpp::GcHandle::Weak(native);
  layout.track       = il2cpp::GcHandle::Weak(track);
  if (!layout.native_text || !layout.track) {
    RestoreSliderLayout(widget, layout);
    return;
  }
  const auto position = track->anchoredPosition();
  if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
    RestoreSliderLayout(widget, layout);
    return;
  }
  if (layout.native_y && std::abs(position.y - layout.applied_y) >= 0.01f)
    layout.native_y.reset(); // Native layout moved it since our last placement.
  if (std::abs(rise) > 0.5f) {
    if (!layout.native_y)
      layout.native_y = position.y;
    layout.applied_y = position.y + rise;
    track->SetAnchoredPosition({position.x, layout.applied_y});
  }
  if (!layout.native_alpha || color.value.a != 0.0f)
    layout.native_alpha = color.value.a;
  if (raycast.value) {
    layout.hid_raycast = true;
    native->SetRaycastTarget(false);
  }
  number->SetColor({color.value.r, color.value.g, color.value.b, *layout.native_alpha});
  place->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {1.0f, 0.5f}, {width, std::min(row_box.height, 1.6f * font)},
               {right - middle.x, 0});
  native->SetColor({color.value.r, color.value.g, color.value.b, 0.0f});
  object->SetActive(true);
}

bool ReleaseValue(il2cpp::Object* widget)
{
  const auto view = ValueView(widget);
  if (!view)
    return true;
  view->revoked = true;
  if (view->state)
    view->state->Invalidate();
  if (view->rendering || view->requesting || view->clearing)
    return false;
  view->clearing = true;
  struct Clearing {
    bool& flag;
    ~Clearing()
    { flag = false; }
  } clearing{view->clearing};
  ReleaseSliderEdit(view->slider_edit);
  bool complete = RestoreSliderBadge(view->slider_badge);
  complete      = view->choice_tint.Restore() && complete;
  if (auto* slider = widget->As<SettingsSliderWidget>(); view->slider && slider)
    RestoreSliderLayout(slider, view->slider_layout);
  const auto current = widget->TryCall<"get_Context", SettingsOptionContext*>();
  if (!current)
    return false;
  const bool same      = !current.value || current.value == view->context.Get();
  const auto ownership = current.value ? ValueOwnership(current.value) : std::optional<bool>(true);
  if (same && !ownership)
    return false;
  // Clear only our own override on the same live component. A pooled replacement's text is not ours to restore.
  if (same && ownership.value_or(false)) {
    // PLAY restores the detached ToggleGroup and the original interactability
    // before native pooling. Restore only the same component and our overrides.
    auto  control_root = il2cpp::GcHandle::Strong(view->control.Get());
    auto* control      = control_root.Get<SettingsValueControl>();
    if (control && CurrentValueControl(widget, view->slider != nullptr) == control) {
      if (view->group_detached) {
        auto*      toggle        = reinterpret_cast<unity::Toggle*>(control);
        const auto current_group = toggle->TryCall<"get_group", SettingsToggleGroup*>();
        if (!current_group) {
          complete = false;
        } else if (current_group.value) {
          view->group_detached = false; // A later owner has supplied a group.
        } else {
          auto       group = il2cpp::GcHandle::Strong(view->selection_group.Get());
          const auto restored =
              toggle->TryCall<"set_group", void(SettingsToggleGroup*)>(group.Get<SettingsToggleGroup>());
          const auto observed = toggle->TryCall<"get_group", SettingsToggleGroup*>();
          if (restored && observed && observed.value == group.Get())
            view->group_detached = false;
          else
            complete = false;
        }
      }
      if (view->interactable_applied) {
        const auto observed = control->TryCall<"get_interactable", bool>();
        if (!observed) {
          complete = false;
        } else if (observed.value != view->last_interactable) {
          view->interactable_applied = false;
        } else {
          const auto restored = control->TryCall<"set_interactable", void(bool)>(*view->interactable_before);
          const auto checked  = control->TryCall<"get_interactable", bool>();
          if (restored && checked && checked.value == *view->interactable_before)
            view->interactable_applied = false;
          else
            complete = false;
        }
      }
    }
    for (bool number : {false, true}) {
      auto& applied = number ? view->value_applied : view->label_applied;
      if (!applied)
        continue;
      auto* token      = (number ? view->value_label : view->label).Get();
      auto  label_root = il2cpp::GcHandle::Strong(token);
      auto* label      = label_root.Get<TextLocalizer>();
      if (token && !label_root) {
        complete = false;
        continue;
      }
      const auto alive = label ? unity::TryAlive(label) : il2cpp::CallResult<bool>{true, false};
      if (!alive) {
        complete = false;
        continue;
      }
      if (!alive.value || CurrentValueLabel(widget, view->slider != nullptr, number) != label) {
        applied = false;
        continue;
      }
      const auto text = label->TryCall<"CurrentText", Il2CppString*>();
      const auto now  = widget->TryCall<"get_Context", SettingsOptionContext*>();
      if (!text || !now) {
        complete = false;
        continue;
      }
      if ((now.value && now.value != view->context.Get()) || ValueView(widget) != view
          || CurrentValueLabel(widget, view->slider != nullptr, number) != label)
        continue;
      if (il2cpp::ToUtf8(text.value) != (number ? view->value_text : view->label_text)) {
        applied = false;
        continue;
      }
      const auto cleared = label->TryCall<"ClearTextOverride", void>();
      if (cleared && !label->textOverride())
        applied = false;
      else
        complete = false;
    }
  }
  if (complete && ValueView(widget) == view) {
    view->state->Unbind();
    ValuesState().views.erase(widget);
  }
  return complete;
}
template <class Widget> std::shared_ptr<SettingsValueView> BindValue(Widget* widget)
{
  auto  context_root = il2cpp::GcHandle::Strong(widget->Context());
  auto* context      = context_root.template Get<SettingsOptionContext>();
  auto* row          = context ? ValueRow(context) : nullptr;
  if (!row)
    return {};
  auto view = ValueView(widget);
  if (view && SameValue(widget, view))
    return view;
  if (!ReleaseValue(widget))
    return {};
  if (widget->Context() != context)
    return {};
  view                          = std::make_shared<SettingsValueView>();
  view->widget                  = il2cpp::GcHandle::Weak(widget);
  view->context                 = il2cpp::GcHandle::Weak(context);
  view->label                   = il2cpp::GcHandle::Weak(widget->Label());
  il2cpp::GcHandle control_root = il2cpp::GcHandle::Strong(CurrentValueControl(widget, row->slider != nullptr));
  const auto interactable = control_root ? control_root.Get<SettingsValueControl>()->TryCall<"get_interactable", bool>()
                                         : il2cpp::CallResult<bool>{};
  if (!interactable)
    return {};
  view->control             = il2cpp::GcHandle::Weak(control_root.Get());
  view->interactable_before = interactable.value;
  if constexpr (std::is_same_v<Widget, SettingsSliderWidget>)
    view->value_label = il2cpp::GcHandle::Weak(widget->ValueLabel());
  view->choice = row->choice;
  view->slider = row->slider;
  view->visit  = CurrentPageVisit();
  if (row->choice)
    view->state.emplace(*row->choice, row->index);
  else
    view->state.emplace(*row->slider);
  if (!view->widget || !view->context || !view->label || !view->control || (view->slider && !view->value_label)
      || !IsPageVisitCurrent(view->visit) || widget->Context() != context)
    return {};
  ValuesState().views.insert_or_assign(widget, view);
  return view;
}
template <class Widget, class Original> void RenderValue(Widget* widget, Original original)
{
  if (!ValuesThread()) {
    ValueOriginal([&] { original(widget); });
    return;
  }
  // Native OnDidBindContext calls virtual SetWidgetData. Preserve that nested
  // original once; only our optional render work is suppressed during reentry.
  auto previous = ValueView(widget);
  if (previous && (previous->rendering || previous->requesting || previous->clearing)) {
    const auto current = widget->template TryCall<"get_Context", SettingsOptionContext*>();
    ValueOriginal([&] { original(widget); },
                  current && current.value == previous->context.Get() && !previous->revoked ? previous.get() : nullptr);
    return;
  }
  auto view = BindValue(widget);
  if (!view) {
    if (previous) {
      RestoreSliderBadge(previous->slider_badge);
      previous->choice_tint.Restore();
    }
    ValueOriginal([&] { original(widget); });
    return;
  }
  auto widget_root  = il2cpp::GcHandle::Strong(widget);
  auto context_root = il2cpp::GcHandle::Strong(view->context.Get());
  struct Scope {
    SettingsValueView&           view;
    SettingsValueView*           previous;
    NativeViewState::RenderScope suppress;
    Scope(SettingsValueView& v)
        : view(v)
        , previous(settings_value_rendering)
        , suppress(*v.state)
    {
      view.rendering           = true;
      settings_value_rendering = &view;
    }
    ~Scope()
    {
      settings_value_rendering = previous;
      view.rendering           = false;
    }
  } scope{*view};
  if (!widget_root || !context_root || !SameValue(widget, view)) {
    original(widget);
    return;
  }
  const auto read_version = [](const auto& snapshot) {
    return std::array<uint64_t, 3>{snapshot.revision, snapshot.epoch, snapshot.owner};
  };
  const auto version =
      view->choice ? read_version(view->choice->state().Observe()) : read_version(view->slider->state().Observe());
  if (!view->observed || view->version != version) {
    // Publish the rendering sentinel before Observe/Bind can call native getters.
    // Rebinding only changed snapshots preserves a rejected request's Retry state.
    view->state->Bind();
    view->version  = version;
    view->observed = true;
  }
  if (!SameValue(widget, view))
    settings_value_rendering = nullptr; // A rebound row must not read the previous source's snapshot.
  if constexpr (std::is_same_v<Widget, SettingsSelectionWidget>) {
    if (SameValue(widget, view) && view->choice->multiple() && !view->group_detached) {
      il2cpp::GcHandle toggle = il2cpp::GcHandle::Strong(widget->Toggle());
      const auto       group  = toggle ? toggle.Get<unity::Toggle>()->TryCall<"get_group", SettingsToggleGroup*>()
                                       : il2cpp::CallResult<SettingsToggleGroup*>{};
      if (!group) {
        original(widget);
        return;
      }
      if (group.value) {
        view->selection_group = il2cpp::GcHandle::Weak(group.value);
        if (!view->selection_group) {
          original(widget);
          return;
        }
        view->group_detached = true; // A managed setter may mutate before an exception.
        const auto detached  = toggle.Get<unity::Toggle>()->TryCall<"set_group", void(SettingsToggleGroup*)>(nullptr);
        const auto observed  = toggle.Get<unity::Toggle>()->TryCall<"get_group", SettingsToggleGroup*>();
        if (!detached || !observed || observed.value || !SameValue(widget, view)) {
          original(widget);
          return;
        }
      }
    }
  }
  original(widget);
  if (!SameValue(widget, view))
    return;
  auto  label_root = il2cpp::GcHandle::Strong(view->label.Get());
  auto* label      = label_root.template Get<TextLocalizer>();
  auto  caption    = view->state->presentation_label();
  PrefixSettingsSearchLocation(caption, context_root.template Get<SettingsOptionContext>(), view->visit);
  constexpr char choice_color[] = "<color=#F1FBFF>";
  if constexpr (std::is_same_v<Widget, SettingsSelectionWidget>) {
    if (label && widget->Label() == label && ShowChoiceTint(widget, view))
      caption = choice_color + caption + "</color>";
  }
  auto label_text = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(caption)));
  if (label && SameValue(widget, view) && widget->Label() == label) {
    bool       remember = bool(label_text);
    const bool written  = remember
                          && label->template TryCall<"OverrideLocalizedText", void(Il2CppString*)>(
                              reinterpret_cast<Il2CppString*>(label_text.Get()));
    // A contained exception can precede or follow the write. Only on failure,
    // check which override survived before restoring a bright background.
    if constexpr (std::is_same_v<Widget, SettingsSelectionWidget>) {
      if (!written) {
        bool paired = false;
        if (SameValue(widget, view) && widget->Label() == label) {
          const auto text = label->template TryCall<"CurrentText", Il2CppString*>();
          if (text) {
            const auto visible = il2cpp::ToUtf8(text.value);
            remember           = label_text && visible == caption;
            paired = visible.starts_with(choice_color)
                     && (remember || (view->label_applied && visible == view->label_text)) && SameValue(widget, view)
                     && widget->Label() == label;
          }
        }
        if (!paired)
          view->choice_tint.Restore();
      }
    }
    if (remember) {
      view->label_applied = true;
      view->label_text    = std::move(caption);
    }
  } else {
    view->choice_tint.Restore();
  }
  if (!SameValue(widget, view))
    return;
  if constexpr (std::is_same_v<Widget, SettingsSelectionWidget>) {
    auto toggle_root = il2cpp::GcHandle::Strong(widget->Toggle());
    if (auto* toggle = toggle_root.template Get<unity::Toggle>()) {
      view->last_interactable    = view->state->enabled();
      view->interactable_applied = true;
      (void)toggle->template TryCall<"set_interactable", void(bool)>(view->state->enabled());
      if (SameValue(widget, view) && widget->Toggle() == toggle)
        (void)toggle->template TryCall<"SetIsOnWithoutNotify", void(bool)>(view->state->value().value_or(false));
    }
  } else {
    auto slider_root = il2cpp::GcHandle::Strong(widget->Slider());
    if (auto* slider = slider_root.template Get<SettingsValueSlider>()) {
      view->last_interactable    = view->state->enabled();
      view->interactable_applied = true;
      (void)slider->template TryCall<"set_interactable", void(bool)>(view->state->enabled());
      if (SameValue(widget, view) && widget->Slider() == slider)
        (void)slider->template TryCall<"SetValueWithoutNotify", void(float)>(view->state->number());
    }
    const auto* exact       = view->slider->exact_editor;
    const auto  exact_value = exact ? exact->Read(0) : ActionSetting::Presentation{"", "", "", false};
    const bool  editable =
        exact && exact->make_text_entry && exact_value.actionable() && ValuesState().slider_click.method();
    auto value_root = il2cpp::GcHandle::Strong(view->value_label.Get());
    if (auto* value = value_root.template Get<TextLocalizer>()) {
      const auto& zero_label = view->slider->state().metadata().zero_label;
      if (!view->state->known())
        view->value_text = exact ? exact_value.value : "Unavailable";
      else if (view->state->number() == 0.0f && !zero_label.empty())
        view->value_text = zero_label;
      else if (view->slider->label() == SliderLabel::Percentage)
        view->value_text = std::format("{}%", view->state->displayNumber() * 100.0f);
      else if (view->slider->state().metadata().unit == "%")
        view->value_text = std::format("{}%", view->state->displayNumber());
      else if (view->slider->state().metadata().unit == "ms")
        view->value_text = std::format("{} ms", view->state->displayNumber());
      else
        view->value_text = std::format("{}", view->state->displayNumber());
      auto text = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(il2cpp::NewString(view->value_text)));
      if (text && SameValue(widget, view) && widget->ValueLabel() == value) {
        view->value_applied = true;
        (void)value->template TryCall<"OverrideLocalizedText", void(Il2CppString*)>(
            reinterpret_cast<Il2CppString*>(text.Get()));
      }
    }
    if (SameValue(widget, view))
      ShowSliderBadge(widget, view);
    if (SameValue(widget, view)) {
      PlaceSliderValue(widget, view, editable);
      PlaceSliderEdit(widget, view, editable);
    }
  }
  if (SameValue(widget, view))
    ShowInlineSettingHelp(widget, context_root.template Get<SettingsOptionContext>(), widget->Label());
}
void SelectionValueRefresh(auto original, SettingsSelectionWidget* widget)
{ RenderValue(widget, original); }
void SliderValueRefresh(auto original, SettingsSliderWidget* widget)
{ RenderValue(widget, original); }
void SelectionValueChanged(auto original, SettingsSelectionWidget* widget, bool desired)
{
  if (!ValuesThread()) {
    original(widget, desired);
    return;
  }
  auto view = ValueView(widget);
  if (!view) {
    original(widget, desired);
    return;
  }
  if (view->rendering || view->requesting || view->clearing)
    return;
  if (view->choice && view->choice->multiple() && PageRefreshInProgress())
    return; // PLAY: a native panel bind cannot authorize a checkbox edit.
  const auto current = widget->TryCall<"get_Context", SettingsOptionContext*>();
  const auto owned   = current ? ValueOwnership(current.value) : std::nullopt;
  if (owned && !*owned) {
    ReleaseValue(widget);
    original(widget, desired);
    return;
  }
  if (!SameValue(widget, view) || !CanUseSettingsControlRow(current.value, view->visit))
    return;
  view->requesting = true;
  struct Requesting {
    bool& flag;
    ~Requesting()
    { flag = false; }
  } requesting{view->requesting};
  view->state->Request(desired);
  RequestPageRefresh();
}
void SliderValueChanged(auto original, SettingsSliderWidget* widget, float desired)
{
  if (!ValuesThread()) {
    original(widget, desired);
    return;
  }
  auto view = ValueView(widget);
  if (!view) {
    original(widget, desired);
    return;
  }
  if (view->rendering || view->requesting || view->clearing)
    return;
  const auto current = widget->TryCall<"get_Context", SettingsOptionContext*>();
  const auto owned   = current ? ValueOwnership(current.value) : std::nullopt;
  if (owned && !*owned) {
    ReleaseValue(widget);
    original(widget, desired);
    return;
  }
  if (!SameValue(widget, view) || !CanUseSettingsControlRow(current.value, view->visit))
    return;
  view->requesting = true;
  struct Requesting {
    bool& flag;
    ~Requesting()
    { flag = false; }
  } requesting{view->requesting};
  view->state->Request(desired);
  RequestPageRefresh();
}
void SliderValueLabel(auto original, SettingsSliderWidget* widget, float value)
{
  if (ValuesThread()) {
    auto view = ValueView(widget);
    if (view && view->slider && view->state && !view->clearing) {
      auto       root    = il2cpp::GcHandle::Strong(widget);
      auto       current = root ? widget->TryCall<"get_Context", SettingsOptionContext*>()
                                : il2cpp::CallResult<SettingsOptionContext*>{};
      auto       context = current ? il2cpp::GcHandle::Strong(current.value) : il2cpp::GcHandle{};
      const auto owned   = context ? ValueOwnership(context.Get<SettingsOptionContext>()) : std::nullopt;
      // Ownership observation can reenter native code. Qualify the same live
      // view again afterward; a pooled or departed row keeps native behavior.
      const auto checked = root ? widget->TryCall<"get_Context", SettingsOptionContext*>()
                                : il2cpp::CallResult<SettingsOptionContext*>{};
      if (owned && *owned && checked && checked.value == context.Get() && view->context.Get() == context.Get()
          && view->widget.Get() == widget && ValueView(widget) == view && !view->revoked && !view->clearing
          && IsPageVisitCurrent(view->visit) && view->state && view->state->known())
        // Unity invokes this listener separately after the change listener.
        // Substitute only its label argument, never the setting/slider/save.
        value = view->state->displayNumber();
    }
  }
  original(widget, value);
}
void SelectionValueRelease(auto original, SettingsSelectionWidget* widget)
{
  if (ValuesThread())
    ReleaseValue(widget);
  original(widget);
}
void SliderValueRelease(auto original, SettingsSliderWidget* widget)
{
  if (ValuesThread())
    ReleaseValue(widget);
  original(widget);
}

bool AppendValue(SettingsSectionDirector* director, SettingsContext* context, SettingsContainerContext* parent,
                 const PageCatalog::Item& item)
{
  if (!ValuesThread())
    return false;
  auto* choice_ptr = std::get_if<ChoiceSetting*>(&item);
  auto* slider_ptr = std::get_if<SliderSetting*>(&item);
  auto* choice     = choice_ptr ? *choice_ptr : nullptr;
  auto* slider     = slider_ptr ? *slider_ptr : nullptr;
  if (!choice && !slider)
    return false;
  auto before = settings_pages_binding::Children(parent);
  if (!before)
    return false;
  const auto  method = choice ? SettingsValueContext::AddChoiceMethod() : SettingsValueContext::AddSliderMethod();
  const auto& state  = ValuesState();
  auto        getter = il2cpp::GcHandle::Strong(settings_values_binding::DelegateFor(
      method, choice ? 3 : 2, director, choice ? state.choice_get.method() : state.slider_get.method()));
  auto        setter = il2cpp::GcHandle::Strong(settings_values_binding::DelegateFor(
      method, choice ? 4 : 3, director, choice ? state.choice_set.method() : state.slider_set.method()));
  const auto  query_setter =
      SettingsOptionContext::Class::Method<void(settings_binding::ReferenceDelegate*)>("set_QueryOptionState");
  auto query =
      il2cpp::GcHandle::Strong(settings_values_binding::DelegateFor(query_setter, 0, director, state.query.method()));
  if (!getter || !setter || !query)
    return false;
  auto label = il2cpp::GcHandle::Strong(
      reinterpret_cast<Il2CppObject*>(il2cpp::NewString(choice ? choice->state().id() : slider->state().id())));
  if (!label)
    return false;
  il2cpp::CallResult<void> added;
  if (choice) {
    auto names = il2cpp::GcHandle::Strong(
        il2cpp::Array<Il2CppString*>::New(il2cpp::detail::StringClass(), choice->labels().size()));
    auto* array = names.Get<il2cpp::Array<Il2CppString*>>();
    if (!array)
      return false;
    for (size_t index = 0; index < array->size(); ++index)
      array->Set(index, il2cpp::NewString(choice->item_id(static_cast<int>(index))));
    added =
        context->TryCall<"AddSelection", void(SettingsContainerContext*, Il2CppString*,
                                              settings_binding::ReferenceObject*, settings_binding::ReferenceDelegate*,
                                              settings_binding::ReferenceDelegate*, Il2CppString*)>(
            parent, reinterpret_cast<Il2CppString*>(label.Get()),
            reinterpret_cast<settings_binding::ReferenceObject*>(array),
            getter.Get<settings_binding::ReferenceDelegate>(), setter.Get<settings_binding::ReferenceDelegate>(),
            il2cpp::NewString(""));
  } else {
    added =
        context
            ->TryCall<"AddSlider", void(SettingsContainerContext*, Il2CppString*, settings_binding::ReferenceDelegate*,
                                        settings_binding::ReferenceDelegate*, settings_binding::ReferenceDelegate*,
                                        settings_binding::ReferenceObject*, bool, float, float)>(
                parent, reinterpret_cast<Il2CppString*>(label.Get()), getter.Get<settings_binding::ReferenceDelegate>(),
                setter.Get<settings_binding::ReferenceDelegate>(), query.Get<settings_binding::ReferenceDelegate>(),
                nullptr, false, slider->minimum(), slider->maximum());
  }
  auto       after = settings_pages_binding::Children(parent);
  const auto count = choice ? choice->labels().size() : size_t{1};
  if (!added || !after || after->size() != before->size() + count)
    return false; // This parent is still off-screen; caller discards the entire staged tree.
  for (size_t index = 0; index < before->size(); ++index)
    if ((*before)[index].Get() != (*after)[index].Get())
      return false;
  for (size_t index = 0; index < count; ++index) {
    auto* row = (*after)[before->size() + index].Get<SettingsOptionContext>();
    if (!row
        || (choice ? row->klass != SettingsSelectionContext::Class::Raw()
                   : row->klass != SettingsSliderContext::Class::Raw()))
      return false;
    const auto callbacks = settings_values_binding::Callbacks(row, getter.Get(), setter.Get());
    const auto id        = choice ? choice->item_id(static_cast<int>(index)) : slider->state().id();
    if (choice
        && !reinterpret_cast<SettingsSelectionContext*>(row)->ConfigureIdentity(static_cast<int32_t>(index), id,
                                                                                getter.Get(), setter.Get()))
      return false;
    if (!callbacks || !*callbacks || !row->HasLabel(id)
        || !row->TryCall<"set_QueryOptionState", void(settings_binding::ReferenceDelegate*)>(
            query.Get<settings_binding::ReferenceDelegate>()))
      return false;
    if (slider) {
      if (!reinterpret_cast<SettingsSliderContext*>(row)->ConfigureLabel(static_cast<int32_t>(slider->label())))
        return false;
    }
    const auto observed = settings_pages_binding::Query(row);
    if (!observed || observed.value != query.Get())
      return false;
    SettingsValueRow record;
    record.context = il2cpp::GcHandle::Weak(row);
    record.get     = il2cpp::GcHandle::Weak(getter.Get());
    record.set     = il2cpp::GcHandle::Weak(setter.Get());
    record.query   = il2cpp::GcHandle::Weak(query.Get());
    record.choice  = choice;
    record.slider  = slider;
    record.index   = static_cast<int>(index);
    if (!record.context || !record.get || !record.set || !record.query)
      return false;
    ValuesState().rows.insert_or_assign(row, std::move(record));
  }
  return true;
}
void SettingsValuesFrame()
{
  if (!ValuesThread())
    return;
  static Throttle lifecycle(std::chrono::milliseconds(250));
  if (!lifecycle.Due())
    return;
  auto& state = ValuesState();
  std::erase_if(state.rows, [](const auto& pair) { return !pair.second.context.Get(); });
  const std::vector<std::pair<il2cpp::Object*, std::shared_ptr<SettingsValueView>>> views(state.views.begin(),
                                                                                          state.views.end());
  for (const auto& [key, view] : views) {
    if (ValueView(key) != view || view->rendering || view->requesting || view->clearing)
      continue;
    auto       root  = il2cpp::GcHandle::Strong(view->widget.Get());
    const auto alive = root ? unity::TryAlive(root.Get()) : il2cpp::CallResult<bool>{true, false};
    if (!alive)
      continue;
    if (!alive.value) {
      ReleaseSliderEdit(view->slider_edit);
      if (!RestoreSliderBadge(view->slider_badge) || !view->choice_tint.Restore())
        continue;
      if (view->state)
        view->state->Unbind();
      if (ValueView(key) == view)
        state.views.erase(key);
      continue;
    }
    auto* widget = root.Get<il2cpp::Object>();
    if (view->revoked || !IsPageVisitCurrent(view->visit)) {
      ReleaseValue(widget);
      continue;
    }
    // The page owner can retain an unchanged native row list. Refresh the
    // snapshot/presentation here so other single-choice rows and external edits
    // update without firing a user setter or allocating another native row.
    if (auto* selection = widget->As<SettingsSelectionWidget>())
      RenderValue(selection, [](auto* value) { (void)value->template TryCall<"SetWidgetData", void>(); });
    else if (auto* slider = widget->As<SettingsSliderWidget>())
      RenderValue(slider, [](auto* value) { (void)value->template TryCall<"SetWidgetData", void>(); });
  }
}
void InvalidateValues()
{
  if (!ValuesThread())
    return;
  for (const auto& [key, view] : ValuesState().views) {
    view->revoked = true;
    if (view->state)
      view->state->Invalidate();
  }
}
bool InstallSettingsValues()
{
  auto& state = ValuesState();
  if (!SettingsSectionDirector::QualifiedQueryState()
      || !SettingsSelectionWidget::Class::HasField<"_label", TextLocalizer*>()
      || !SettingsSelectionWidget::Class::HasField<"_toggle", unity::Toggle*>()
      || !SettingsSliderWidget::Class::HasField<"_label", TextLocalizer*>()
      || !SettingsSliderWidget::Class::HasField<"_valueLabel", TextLocalizer*>()
      || !SettingsSliderWidget::Class::HasField<"_slider", SettingsValueSlider*>()
      || !SettingsValueSlider::Class::Method<void(bool)>("set_interactable")
      || !SettingsValueSlider::Class::Method<void(float)>("SetValueWithoutNotify")
      || !state.choice_get.Initialize(
          SettingsSectionDirector::Class::Method<int()>("GetQualityOptionSelectedIndex").Info(), ValueChoiceGet)
      || !state.choice_set.Initialize(
          SettingsSectionDirector::Class::Method<void(int)>("OnQualityOptionSelected").Info(), ValueChoiceSet)
      || !state.slider_get.Initialize(SettingsSectionDirector::Class::Method<float()>("GetCurrentShadowsIndex").Info(),
                                      ValueSliderGet)
      || !state.slider_set.Initialize(
          SettingsSectionDirector::Class::Method<void(float)>("OnShadowsSettingChanged").Info(), ValueSliderSet)
      || !state.query.Initialize(
          SettingsSectionDirector::Class::Method<int()>("QueryShouldShowGenericPcSetting").Info(), ValueQuery)
      || !SettingsValueContext::AddChoiceMethod() || !SettingsValueContext::AddSliderMethod())
    return false;
  il2cpp::HookSet hooks("NativeSettingsValues");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSelectionWidget::Class::Method<void()>("SetWidgetData")),
                  SelectionValueRefresh);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSelectionWidget::Class::Method<void()>("OnDidBindContext")),
                  SelectionValueRefresh);
  IL2CPP_STAGE_AT(hooks,
                  il2cpp::CheckedEntry(SettingsSelectionWidget::Class::Method<void(bool)>("OnToggleValueChanged")),
                  SelectionValueChanged);
  IL2CPP_STAGE_AT(hooks,
                  il2cpp::CheckedEntry(SettingsSelectionWidget::Class::Method<void()>("OnAboutToReleaseContext")),
                  SelectionValueRelease);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSliderWidget::Class::Method<void()>("SetWidgetData")),
                  SliderValueRefresh);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSliderWidget::Class::Method<void()>("OnDidBindContext")),
                  SliderValueRefresh);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSliderWidget::Class::Method<void(float)>("OnSliderValueChanged")),
                  SliderValueChanged);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSliderWidget::Class::Method<void(float)>("UpdateValueLabel")),
                  SliderValueLabel);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(SettingsSliderWidget::Class::Method<void()>("OnAboutToReleaseContext")),
                  SliderValueRelease);
  if (!hooks.Commit())
    return false;
  (void)state.slider_click.Initialize(SettingsEditorToken::Class::Method<void()>(".ctor").Info(), SliderEditClick);
  state.thread = std::this_thread::get_id();
  state.active = RegisterPageItemAdapter(PageItemKind::Choice, AppendValue, ValueIdentity, InvalidateValues)
                 && RegisterPageItemAdapter(PageItemKind::Slider, AppendValue, ValueIdentity, InvalidateValues);
  return state.active;
}
} // namespace

const Feature kNativeSettingsValues{"NativeSettingsValues", &Config::Patches::nativesettingshooks,
                                    InstallSettingsValues, SettingsValuesFrame};
