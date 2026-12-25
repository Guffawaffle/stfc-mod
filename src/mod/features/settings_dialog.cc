// Net's MessageBox renderer. Settings text entry owns the popup, page visit,
// input capture and dismissal. This file borrows a specific view until release.
#include "features/settings_dialog.h"

#include "frame.h"
#include "game/settings_actions.h"
#include "settings/native_boolean_callback.h"

#include <il2cpp/hook.h>
#include <unity/application.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <thread>
#include <utility>

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
namespace
{
using settings_native_dialog::View;

struct ModDialogPart {
  il2cpp::GcHandle rect;
  unity::Vector2   size, position;
};

struct ModDialogLabel {
  il2cpp::GcHandle label, previous;
};

struct DialogClick {
  std::string      id;
  il2cpp::GcHandle token, control;
};

struct ShownModDialog {
  ModDialog                                             content;
  il2cpp::GcHandle                                      context, view;
  bool                                                  filled = false, pointer_paused = false;
  ModDialogPart                                         panel, viewport, title;
  float                                                 extra = 0.f, scale = 1.f;
  std::vector<ModDialogLabel>                           texts;
  il2cpp::GcHandle                                      body, grid, backdrop;
  unity::Vector2                                        cell{};
  int32_t                                               columns = 0;
  std::vector<il2cpp::GcHandle>                         hidden;
  std::vector<std::pair<std::string, il2cpp::GcHandle>> buttons;
  std::vector<DialogClick>                              click_targets;
};

// A managed call can synchronously release the canvas. Keep the old layout
// alive on the stack while invalidating its listeners before touching the scene.
std::shared_ptr<ShownModDialog>    shown_mod_dialog;
mod_settings::NativeCallback<void> mod_dialog_click;
std::thread::id                    dialog_thread;

View* OwnedModDialogView(const ShownModDialog& dialog)
{
  auto* view = dialog.view.Get<View>();
  if (!unity::Alive(view))
    return nullptr;
  const auto context = view->TryContext();
  return context && context.value && context.value == dialog.context.Get() ? view : nullptr;
}

bool Mounted(const ShownModDialog& dialog)
{ return shown_mod_dialog.get() == &dialog && OwnedModDialogView(dialog) && shown_mod_dialog.get() == &dialog; }

bool RegisterDialogClick(const std::shared_ptr<ShownModDialog>& rendered, unity::Button* button, std::string_view id)
{
  auto token   = il2cpp::GcHandle::Strong(il2cpp::Allocate<SettingsActionToken>());
  auto control = il2cpp::GcHandle::Strong(button);
  if (!control || !token)
    return false;
  const auto action = il2cpp::GcHandle::Strong(
      unity::UnityAction::New(token.Get<il2cpp::Object>(), il2cpp::Method(mod_dialog_click.method())));
  if (!action || !Mounted(*rendered))
    return false;
  auto* event = button->onClick();
  if (!event || !event->AddListener(action.Get<unity::UnityAction>()) || !Mounted(*rendered))
    return false;
  rendered->click_targets.push_back({std::string(id), std::move(token), std::move(control)});
  return true;
}

bool ShowModDialogText(ShownModDialog& dialog, TextLocalizer* label, std::string_view value)
{
  if (!unity::Alive(label))
    return false;
  const auto overridden = label->TryTextOverride();
  if (!overridden)
    return false;
  ModDialogLabel snapshot{il2cpp::GcHandle::Strong(label), {}};
  if (overridden.value) {
    snapshot.previous = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(label->CurrentText()));
    if (!snapshot.previous)
      return false;
  }
  if (!snapshot.label || !Mounted(dialog))
    return false;
  dialog.texts.push_back(std::move(snapshot));
  return label->TryCall<"OverrideLocalizedText", void(Il2CppString*)>(il2cpp::NewString(value)) && Mounted(dialog);
}

bool HideStockPart(ShownModDialog& dialog, unity::GameObject* part)
{
  if (!unity::Alive(part))
    return false;
  const auto active = part->TryCall<"get_activeSelf", bool>();
  if (!active || !Mounted(dialog))
    return false;
  if (!active.value)
    return true;
  dialog.hidden.push_back(il2cpp::GcHandle::Strong(part));
  return dialog.hidden.back() && part->TryCall<"SetActive", void(bool)>(false) && Mounted(dialog);
}

ModDialogPart ModDialogPartOf(unity::RectTransform* rect)
{
  if (!unity::Alive(rect))
    return {};
  const auto size     = rect->TryCall<"get_sizeDelta", unity::Vector2>();
  const auto position = rect->TryCall<"get_anchoredPosition", unity::Vector2>();
  return size && position ? ModDialogPart{il2cpp::GcHandle::Strong(rect), size.value, position.value} : ModDialogPart{};
}

unity::RectTransform* RectOf(il2cpp::Object* component)
{
  auto* object    = component ? component->As<unity::Component>() : nullptr;
  auto* transform = object ? object->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

// The content's own buttons, in place of the two the game made. They share the width of the box.
bool AddModDialogButtons(ShownModDialog& dialog, View* view)
{
  constexpr float kRoom = 770.0f, kGap = 13.0f, kWidest = 370.0f;
  auto*           grid = view->buttonContainer();
  if (!unity::Alive(grid))
    return false;
  for (auto* button : {view->leftButton(), view->rightButton()}) {
    // The game may omit the second placeholder when its label is empty.
    if (!unity::Alive(button))
      continue;
    auto* component = button->As<unity::Component>();
    if (!component || !HideStockPart(dialog, component->gameObject()))
      return false;
  }
  const auto& buttons = dialog.content.buttons;
  const auto  count   = static_cast<float>(buttons.size());
  dialog.cell         = grid->cellSize();
  dialog.columns      = grid->constraintCount();
  const unity::Vector2 cell{std::min(kWidest, (kRoom - kGap * (count - 1.0f)) / count), dialog.cell.y};
  if (!Mounted(dialog) || dialog.columns <= 0 || !(cell.x > 0.f && cell.y > 0.f))
    return false;
  dialog.grid = il2cpp::GcHandle::Strong(grid);
  if (!dialog.grid)
    return false;
  grid->SetConstraintCount(static_cast<int32_t>(buttons.size()));
  if (!Mounted(dialog))
    return false;
  grid->SetCellSize(cell);
  for (const auto& button : buttons) {
    if (!Mounted(dialog))
      return false;
    auto* widget = AddDialogButton(grid->transform(), button, {cell.x, 60.0f}, {0.f, 0.f});
    if (!widget)
      return false;
    auto root = il2cpp::GcHandle::Strong(widget);
    if (!root) {
      if (auto* component = widget->As<unity::Component>())
        unity::Destroy(component->gameObject());
      return false;
    }
    dialog.buttons.emplace_back(button.id, std::move(root));
  }
  return Mounted(dialog);
}

bool BuildModDialog(ShownModDialog& dialog, View* view)
{
  auto* viewport = view->Viewport();
  auto* label    = view->text();
  if (!unity::Alive(label) || !unity::Alive(viewport))
    return false;
  auto* target = label->Target();
  auto* text   = target ? target->As<unity::TMP_Text>() : nullptr;
  auto* font   = unity::Alive(text) ? text->font() : nullptr;
  auto* parent = viewport->parent();
  if (!font || !parent || !Mounted(dialog))
    return false;
  auto* body = AddDialogPart(parent, "CommunityMod_Dialog", {kModDialogWidth, 0.0f}, {});
  if (!body)
    return false;
  dialog.body = il2cpp::GcHandle::Strong(body);
  auto* rect  = body->GetComponent<unity::RectTransform>();
  if (!dialog.body || !Mounted(dialog)) {
    unity::Destroy(body);
    return false;
  }
  if (!rect)
    return false;
  // The content hangs from the top of the stock text area.
  rect->Place({0.5f, 1.0f}, {0.5f, 1.0f}, {0.5f, 0.5f}, {kModDialogWidth, 0.0f},
              {dialog.viewport.position.x, dialog.viewport.position.y - dialog.panel.size.y * 0.5f});
  return HideStockPart(dialog, viewport->gameObject()) && dialog.content.build(body->transform(), font)
         && Mounted(dialog);
}

// Cover even the stock X before the editor mounts. The first input-ready
// frame lowers the same shield behind the controls, above the stock backdrop.
bool BlockModDialogBackdrop(ShownModDialog& dialog, unity::Transform* root)
{
  if (!unity::Alive(root))
    return false;
  if (dialog.backdrop) {
    auto* object = dialog.backdrop.Get<unity::GameObject>();
    auto* shield = unity::Alive(object) ? object->transform() : nullptr;
    if (!unity::Alive(shield) || shield->parent() != root || !Mounted(dialog))
      return false;
    if (shield->GetSiblingIndex() != root->childCount() - 1)
      shield->SetSiblingIndex(root->childCount() - 1);
    return Mounted(dialog) && shield->GetSiblingIndex() == root->childCount() - 1;
  }
  auto* rect   = unity::CreateUiObject("CommunityMod_DialogBackdrop", root, dialog.backdrop);
  auto* object = dialog.backdrop.Get<unity::GameObject>();
  if (!rect || !object || !Mounted(dialog))
    return false;
  auto* image = AddDialogImage(object, {0.f, 0.f, 0.f, 0.f});
  if (!image || !Mounted(dialog))
    return false;
  image->SetRaycastTarget(true);
  rect->Place({0.f, 0.f}, {1.f, 1.f}, {.5f, .5f}, {}, {});
  if (!Mounted(dialog))
    return false;
  dialog.pointer_paused = true;
  object->SetActive(true);
  return Mounted(dialog) && rect->GetSiblingIndex() == root->childCount() - 1;
}

bool FillModDialog(ShownModDialog& dialog, View* view)
{
  auto* viewport = view->Viewport();
  auto* root     = view->transform();
  auto* panel    = static_cast<unity::Transform*>(viewport);
  while (panel && panel->parent() != root)
    panel = panel->parent();
  if (!panel || !root || !Mounted(dialog))
    return false;
  if (dialog.content.block_backdrop && !BlockModDialogBackdrop(dialog, root))
    return false;
  dialog.panel    = ModDialogPartOf(panel->As<unity::RectTransform>());
  dialog.viewport = ModDialogPartOf(viewport);
  dialog.title    = ModDialogPartOf(RectOf(view->title()));
  if (!dialog.panel.rect || !dialog.viewport.rect || !dialog.title.rect
      || !ShowModDialogText(dialog, view->title(), dialog.content.title) || !AddModDialogButtons(dialog, view))
    return false;
  return dialog.content.build ? BuildModDialog(dialog, view)
                              : ShowModDialogText(dialog, view->text(), dialog.content.text);
}

// --- Size ---

// Keeps `part` as far below the top of the box as it was, when the box is `extra` taller around its centre and the
// part itself is `taller`. The game anchors the title and the text to the middle of the box.
void PlaceModDialogPart(const ShownModDialog& dialog, const ModDialogPart& part, float extra, float taller)
{
  auto*       rect = part.rect.Get<unity::RectTransform>();
  const float y    = part.position.y + extra * (1.0f - rect->anchorMax().y) - taller * (1.0f - rect->pivot().y);
  if (!Mounted(dialog))
    return;
  rect->SetSizeDelta({part.size.x, part.size.y + taller});
  if (Mounted(dialog))
    rect->SetAnchoredPosition({part.position.x, y});
}

// Makes the box as tall as its content or text needs, up to the height of the screen; a longer text still scrolls.
void SizeModDialog(ShownModDialog& rendered, View* view)
{
  // Above and below the text in the area it scrolls in, and above and below the box.
  constexpr float kTextMargin = 60.0f, kScreenMargin = 70.0f;
  auto*           panel = rendered.panel.rect.Get<unity::RectTransform>();
  if (!unity::Alive(panel) || !unity::Alive(rendered.viewport.rect.Get()) || !unity::Alive(rendered.title.rect.Get())
      || !unity::Alive(view->text()))
    return;
  auto* window = RectOf(view);
  auto* text   = RectOf(view->text());
  if (!window || !text)
    return;
  const float room   = window->rect().height - rendered.panel.size.y - kScreenMargin;
  const bool  own    = static_cast<bool>(rendered.content.build);
  const float height = own ? rendered.content.height : text->rect().height + kTextMargin;
  const float needed = height - rendered.viewport.size.y;
  const float extra  = std::min(own ? needed : std::max(needed, 0.0f), std::max(room, 0.0f));
  if (!std::isfinite(extra) || !Mounted(rendered))
    return;
  // The native text viewport scrolls. A custom body hangs from its top edge,
  // so reduce it uniformly when a long list cannot fit above the footer.
  if (own && height > 0.f) {
    const float scale = std::min(1.f, (rendered.viewport.size.y + extra) / height);
    if (scale > 0.f && std::abs(scale - rendered.scale) > .001f) {
      auto* body      = rendered.body.Get<unity::GameObject>();
      auto* transform = unity::Alive(body) ? body->transform() : nullptr;
      if (!transform || !Mounted(rendered))
        return;
      transform->SetLocalScale({scale, scale, 1.f});
      rendered.scale = scale;
    }
  }
  if (std::abs(extra - rendered.extra) < 0.5f || !Mounted(rendered))
    return;
  rendered.extra = extra;
  panel->SetSizeDelta({rendered.panel.size.x, rendered.panel.size.y + extra});
  if (Mounted(rendered))
    PlaceModDialogPart(rendered, rendered.viewport, extra, extra);
  if (Mounted(rendered))
    PlaceModDialogPart(rendered, rendered.title, extra, 0.0f);
}

void DestroyDialogObject(unity::GameObject* object)
{
  if (unity::Alive(object)) {
    object->SetActive(false);
    unity::Destroy(object);
  }
}

void RestoreModDialog(const ShownModDialog& dialog)
{
  // Even if the view was rebound, remove the objects created by this opening.
  if (dialog.backdrop)
    DestroyDialogObject(dialog.backdrop.Get<unity::GameObject>());
  DestroyDialogObject(dialog.body.Get<unity::GameObject>());
  for (const auto& [id, button] : dialog.buttons)
    if (auto* widget = button.Get<unity::Component>(); unity::Alive(widget))
      DestroyDialogObject(widget->gameObject());

  // Never restore the stock view over an unrelated message.
  if (auto* grid = dialog.grid.Get<unity::GridLayoutGroup>(); OwnedModDialogView(dialog) && unity::Alive(grid)) {
    grid->SetCellSize(dialog.cell);
    if (OwnedModDialogView(dialog))
      grid->SetConstraintCount(dialog.columns);
  }
  for (const auto* part : {&dialog.panel, &dialog.viewport, &dialog.title})
    if (auto* rect = part->rect.Get<unity::RectTransform>(); OwnedModDialogView(dialog) && unity::Alive(rect)) {
      rect->SetSizeDelta(part->size);
      if (OwnedModDialogView(dialog))
        rect->SetAnchoredPosition(part->position);
    }
  for (const auto& text : dialog.texts) {
    auto* label = text.label.Get<TextLocalizer>();
    if (OwnedModDialogView(dialog) && unity::Alive(label)) {
      if (text.previous)
        label->OverrideLocalizedText(reinterpret_cast<Il2CppString*>(text.previous.Get()));
      else
        label->ClearTextOverride();
    }
  }
  for (const auto& hidden : dialog.hidden)
    if (auto* object = hidden.Get<unity::GameObject>(); OwnedModDialogView(dialog) && unity::Alive(object))
      object->SetActive(true);
}

void MessageBoxViewController_OnAboutToReleaseCanvasContext_Hook(auto original, View* view)
{
  if (std::this_thread::get_id() == dialog_thread && !ModSessionSuspended()) {
    const auto rendered = shown_mod_dialog;
    if (rendered && rendered->view.Get() == view)
      UnmountModDialog();
  }
  original(view);
}

void ModDialogClick(Il2CppObject* token, const MethodInfo*)
{
  if (!token || std::this_thread::get_id() != dialog_thread || ModSessionSuspended()
      || !unity::Application::isFocused())
    return;
  const auto rendered = shown_mod_dialog;
  if (!rendered || !rendered->filled || !rendered->content.click)
    return;
  const auto& targets = rendered->click_targets;
  const auto  found = std::ranges::find_if(targets, [token](const auto& click) { return click.token.Get() == token; });
  if (found == targets.end())
    return;
  auto* button = found->control.Get<unity::Button>();
  if (!unity::Alive(button) || !unity::ActiveAndEnabled(button) || !button->IsInteractable()
      || !settings_native_dialog::Foreground(rendered->view.Get<View>(), rendered->context.Get<MessageBoxContext>())
      || shown_mod_dialog != rendered)
    return;
  try {
    rendered->content.click(found->id);
  } catch (...) {
    // Never unwind a native callback into Unity.
  }
}
} // namespace

bool PrepareModDialogs()
{
  const auto release = View::Class::Method<void()>("OnAboutToReleaseCanvasContext");
  if (!release || release.Info()->klass != View::Class::Raw()
      || !mod_dialog_click.Initialize(SettingsActionToken::Class::Method<void()>(".ctor").Info(), ModDialogClick))
    return false;
  il2cpp::HookSet hooks("ModSettingsDialogs");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(release), MessageBoxViewController_OnAboutToReleaseCanvasContext_Hook);
  if (!hooks.Commit())
    return false;
  dialog_thread = std::this_thread::get_id();
  return true;
}

static bool CanOwnDialog(View* view, MessageBoxContext* context)
{
  const auto pending = shown_mod_dialog;
  return !pending || (!pending->content.click && pending->view.Get() == view && pending->context.Get() == context);
}

static std::shared_ptr<ShownModDialog> AcquireDialog(View* view, MessageBoxContext* context)
{
  if (!CanOwnDialog(view, context))
    return {};
  if (shown_mod_dialog)
    return shown_mod_dialog;
  auto rendered     = std::make_shared<ShownModDialog>();
  rendered->view    = il2cpp::GcHandle::Strong(view);
  rendered->context = il2cpp::GcHandle::Strong(context);
  if (!rendered->view || !rendered->context)
    return {};
  shown_mod_dialog = rendered;
  return rendered;
}

bool ShieldPendingModDialog(View* view, MessageBoxContext* context)
{
  if (std::this_thread::get_id() != dialog_thread || ModSessionSuspended()
      || !settings_native_dialog::Foreground(view, context))
    return false;
  const auto pending = AcquireDialog(view, context);
  return pending && BlockModDialogBackdrop(*pending, view->transform());
}

bool ModDialogCanMount(View* view, MessageBoxContext* context)
{
  return std::this_thread::get_id() == dialog_thread && !ModSessionSuspended() && CanOwnDialog(view, context)
         && settings_native_dialog::Foreground(view, context) && unity::Alive(view->leftButton())
         && unity::Alive(view->buttonContainer()) && unity::Alive(view->title()) && unity::Alive(view->text())
         && unity::Alive(view->Viewport());
}

bool MountModDialog(View* view, MessageBoxContext* context, ModDialog dialog)
{
  if (dialog.buttons.empty() || !dialog.click || !ModDialogCanMount(view, context))
    return false;
  const auto rendered = AcquireDialog(view, context);
  if (!rendered)
    return false;
  rendered->content = std::move(dialog);
  try {
    if (FillModDialog(*rendered, view) && Mounted(*rendered)) {
      SizeModDialog(*rendered, view);
      if (Mounted(*rendered)) {
        rendered->filled = true;
        return true;
      }
    }
  } catch (...) {
    // The existing Settings owner decides whether to fall back or dismiss.
  }
  if (shown_mod_dialog == rendered)
    UnmountModDialog();
  return false;
}

void UnmountModDialog()
{
  auto rendered = std::exchange(shown_mod_dialog, {});
  if (!rendered)
    return;
  RestoreModDialog(*rendered);
}

bool ModDialogMounted()
{
  const auto rendered = shown_mod_dialog;
  return rendered && rendered->filled && !ModSessionSuspended() && Mounted(*rendered);
}

// Unity handles the stock X and slider outside our button callbacks. Let the
// backdrop swallow the click that restores focus, including its release.
bool PauseModDialogPointer(bool paused)
{
  const auto dialog = shown_mod_dialog;
  if (!dialog || !dialog->filled || !dialog->backdrop)
    return false;
  if (dialog->pointer_paused == paused)
    return true;
  auto* object = dialog->backdrop.Get<unity::GameObject>();
  auto* panel  = dialog->panel.rect.Get<unity::RectTransform>();
  if (!Mounted(*dialog) || !unity::Alive(object) || !unity::Alive(panel))
    return false;
  auto* shield = object->transform();
  auto* root   = panel->parent();
  if (!unity::Alive(shield) || !unity::Alive(root) || shield->parent() != root)
    return false;
  // Moving the last child back to the panel's current index inserts it just before the panel.
  shield->SetSiblingIndex(paused ? root->childCount() - 1 : panel->GetSiblingIndex());
  if (!Mounted(*dialog) || (shield->GetSiblingIndex() > panel->GetSiblingIndex()) != paused)
    return false;
  dialog->pointer_paused = paused;
  return true;
}

void ModDialogFrame()
{
  const auto rendered = shown_mod_dialog;
  if (rendered && rendered->filled && !ModSessionSuspended() && Mounted(*rendered))
    SizeModDialog(*rendered, rendered->view.Get<View>());
}

void SetModDialogHeight(float height)
{
  if (shown_mod_dialog)
    shown_mod_dialog->content.height = height;
}

void SetModDialogText(std::string_view text)
{
  const auto rendered = shown_mod_dialog;
  if (!rendered || rendered->content.build || !ModDialogMounted())
    return;
  auto* label = rendered->view.Get<View>()->text();
  if (unity::Alive(label) && Mounted(*rendered))
    label->OverrideLocalizedText(il2cpp::NewString(text));
}

unity::GameObject* AddDialogPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
                                 unity::Vector2 position)
{
  il2cpp::GcHandle part;
  auto*            rect = unity::CreateUiObject(name, parent, part);
  if (!rect || !part) {
    if (auto* orphan = part.Get<unity::GameObject>())
      unity::Destroy(orphan);
    return nullptr;
  }
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, size, position);
  auto* object = part.Get<unity::GameObject>();
  object->SetActive(true);
  return object;
}

unity::Image* AddDialogImage(unity::GameObject* object, unity::Color color)
{
  auto* image = object ? object->AddComponent<unity::Image>() : nullptr;
  if (image)
    image->SetColor(color);
  return image;
}

unity::TMP_Text* AddDialogText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                               unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment)
{
  auto* object = AddDialogPart(parent, name, size, position);
  auto* text   = object ? object->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!text)
    return nullptr;
  text->SetFont(font);
  text->SetFontSize(font_size);
  text->SetAlignment(alignment);
  text->SetColor({0.9f, 0.95f, 0.97f, 1.0f});
  text->SetRichText(false);
  text->SetRaycastTarget(false);
  return text;
}

unity::TMP_InputField* AddDialogInput(unity::Transform* parent, il2cpp::Object* font)
{
  constexpr unity::Vector2 kText{kModDialogWidth - 30.0f, 48.0f};
  auto*                    object = AddDialogPart(parent, "Input", {kModDialogWidth, 64.0f}, {0.0f, -42.0f});
  if (!object)
    return nullptr;
  // The box looks for its parts when it is enabled.
  object->SetActive(false);
  auto* image = AddDialogImage(object, {0.04f, 0.08f, 0.11f, 1.0f});
  auto* area  = image ? AddDialogPart(object->transform(), "Text Area", kText, {0.0f, 0.0f}) : nullptr;
  if (!area || !area->AddComponent<unity::RectMask2D>())
    return nullptr;
  auto* text =
      AddDialogText(area->transform(), "Text", font, 25.0f, kText, {0.0f, 0.0f}, unity::TMP_Text::Alignment::Left);
  auto* input = text ? object->AddComponent<unity::TMP_InputField>() : nullptr;
  if (!input)
    return nullptr;
  text->SetEnableWordWrapping(false);
  input->SetTargetGraphic(image);
  input->SetTextViewport(area->GetComponent<unity::RectTransform>());
  input->SetTextComponent(text);
  input->SetFontAsset(font);
  input->SetPointSize(25.0f);
  input->SetRichText(false);
  input->SetCaretColor({0.92f, 0.94f, 0.96f, 1.0f});
  object->SetActive(true);
  return input;
}

GenericButtonWidget* AddDialogButton(unity::Transform* parent, const ModDialogButton& button, unity::Vector2 size,
                                     unity::Vector2 position)
{
  // The height the game's buttons are drawn for. Others are scaled, with their frame and text.
  constexpr float kHeight  = 60.0f;
  const auto      rendered = shown_mod_dialog;
  if (!rendered || rendered->filled || !parent || !(size.y > 0.f) || !Mounted(*rendered))
    return nullptr;
  auto* view   = rendered->view.Get<View>();
  auto* prefab = button.primary ? view->primaryButtonPrefab() : view->secondaryButtonPrefab();
  auto* object = unity::Alive(prefab) ? unity::Instantiate(prefab, parent) : nullptr;
  auto* widget = object ? object->GetComponent<GenericButtonWidget>() : nullptr;
  // The widget itself finds its button only once it is shown.
  auto* pressed = widget ? object->GetComponent<unity::Button>() : nullptr;
  auto* rect    = object ? object->GetComponent<unity::RectTransform>() : nullptr;
  auto  caption = settings_native_dialog::detail::MakeText(button.label);
  if (!pressed || !rect || !caption || !Mounted(*rendered)) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  const float scale = size.y / kHeight;
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {size.x / scale, kHeight}, position);
  rect->SetLocalScale({scale, scale, 1.0f});
  object->SetActive(true);
  widget->OverrideTextContext(caption.Get<LocaleTextContext>());
  widget->OverrideAppearance(button.primary ? GenericButtonContext::Appearance::Primary
                                            : GenericButtonContext::Appearance::Secondary);
  SetDialogButtonText(widget, button.label);
  if (!RegisterDialogClick(rendered, pressed, button.id)) {
    object->SetActive(false);
    unity::Destroy(object);
    return nullptr;
  }
  return widget;
}

unity::Button* AddDialogFlatButton(unity::Transform* parent, std::string_view id, unity::Vector2 size,
                                   unity::Vector2 position, unity::Color background)
{
  const auto rendered = shown_mod_dialog;
  if (!rendered || rendered->filled || !parent || !Mounted(*rendered))
    return nullptr;
  auto* object = AddDialogPart(parent, id, size, position);
  auto* image  = AddDialogImage(object, background);
  auto* button = image ? object->AddComponent<unity::Button>() : nullptr;
  if (!button || !button->TryCall<"set_targetGraphic">(image) || !RegisterDialogClick(rendered, button, id)) {
    if (object)
      unity::Destroy(object);
    return nullptr;
  }
  image->SetRaycastTarget(true);
  return button;
}

GenericButtonWidget* ModDialogButtonOf(std::string_view id)
{
  if (!shown_mod_dialog)
    return nullptr;
  for (const auto& [name, button] : shown_mod_dialog->buttons)
    if (name == id)
      return button.Get<GenericButtonWidget>();
  return nullptr;
}

void SetDialogButtonText(GenericButtonWidget* button, std::string_view text)
{
  // The game's locale has no entry for the mod's texts.
  if (auto* label = unity::Alive(button) ? button->mainText() : nullptr; unity::Alive(label))
    label->OverrideLocalizedText(il2cpp::NewString(text));
}

float FitDialogText(unity::TMP_Text* text, float top, float least)
{
  auto* rect = RectOf(text);
  if (!unity::Alive(rect))
    return top + least;
  const float width  = rect->sizeDelta().x;
  const float height = std::max(least, text->GetPreferredValues(width, 10000.0f).y);
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 1.0f}, {width, height}, {0.0f, -top});
  return top + height;
}
#endif
