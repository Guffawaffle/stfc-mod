// The Mod Settings shortcut editor. The popup edits a draft of the shortcut's
// keys. Only the text-entry owner's Save makes them live.
#include "features/settings_shortcut_editor.h"

#include "features/settings_dialog.h"
#include "settings/shortcut_dialog.h"

#include <unity/ui.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <string>
#include <string_view>

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
namespace
{
// A separate click target per command keeps a mouse-up from changing meaning
// when a recorded chord switches the editor back to the list.
constexpr std::string_view kEditorAdd = "Add", kEditorDefault = "Default", kEditorUndo = "Undo",
                           kEditorStopRecording = "StopRecording", kEditorType = "Type", kEditorSubmit = "Submit",
                           kEditorStopTyping = "StopTyping", kEditorRemove = "Remove", kEditorPrevious = "Previous",
                           kEditorNext = "Next", kEditorSave = "Save";

void ShowEditorButton(const il2cpp::GcHandle& handle, bool visible, bool enabled)
{
  auto* button    = handle.Get<GenericButtonWidget>();
  auto* component = unity::Alive(button) ? button->As<unity::Component>() : nullptr;
  auto* object    = component ? component->gameObject() : nullptr;
  if (!object)
    return;
  object->SetActive(visible);
  if (visible)
    button->OverrideInteractable(enabled);
}

void PlaceEditorRow(const il2cpp::GcHandle& handle, bool visible, float y)
{
  auto* row = handle.Get<unity::GameObject>();
  if (!unity::Alive(row))
    return;
  row->SetActive(visible);
  if (visible) {
    if (auto* rect = row->GetComponent<unity::RectTransform>())
      rect->SetAnchoredPosition({0.0f, y});
  }
}
} // namespace

void SettingsShortcutEditor::Configure(ModDialog& dialog)
{
  dialog.height  = 200.0f;
  dialog.buttons = {{"Cancel", "CANCEL"}, {std::string(kEditorSave), "SAVE", true}};
}

// A chord's box, with its keys and its Remove button.
bool SettingsShortcutEditor::AddEditorChord(unity::Transform* body, il2cpp::Object* font, std::size_t index)
{
  constexpr unity::Vector2 kBox{364.0f, 52.0f};
  const float              x   = index % 2 == 0 ? -188.0f : 188.0f;
  const float              y   = -(kBox.y * 0.5f + 60.0f * static_cast<float>(index / 2));
  auto*                    box = AddDialogPart(body, "Keys", kBox, {x, y});
  if (!box || !AddDialogImage(box, {0.04f, 0.08f, 0.11f, 1.0f}))
    return false;
  auto* parent = box->transform();
  if (!parent)
    return false;
  const auto id = std::format("{}{}", kEditorRemove, index);
  auto*      text =
      AddDialogText(parent, "Text", font, 22.0f, {214.0f, 44.0f}, {-63.0f, 0.0f}, unity::TMP_Text::Alignment::Left);
  auto* remove = AddDialogButton(parent, {id, "REMOVE"}, {122.0f, 40.0f}, {116.0f, 0.0f});
  if (!text || !remove)
    return false;
  text->SetEnableWordWrapping(false);
  text->SetOverflowMode(unity::TMP_Text::Overflow::Ellipsis);
  auto& slot = chords[index];
  slot       = {il2cpp::GcHandle::Strong(box), il2cpp::GcHandle::Strong(text), il2cpp::GcHandle::Strong(remove)};
  return slot.box && slot.text && slot.remove;
}

bool SettingsShortcutEditor::Build(unity::Transform* body, il2cpp::Object* font)
{
  *this = {};
  for (std::size_t i = 0; i < chords.size(); ++i)
    if (!AddEditorChord(body, font, i))
      return false;
  const auto text = [&](std::string_view name) {
    return il2cpp::GcHandle::Strong(
        AddDialogText(body, name, font, 22.0f, {kModDialogWidth, 56.0f}, {}, unity::TMP_Text::Alignment::Top));
  };
  message   = text("Message");
  conflicts = text("Conflicts");
  input     = il2cpp::GcHandle::Strong(AddDialogInput(body, font));
  if (!message || !conflicts || !input)
    return false;
  conflicts.Get<unity::TMP_Text>()->SetColor(kDialogWarningColor);

  // The six visible slots are a page, not a limit on a player's stored keys.
  auto* pages   = AddDialogPart(body, "Pages", {kModDialogWidth, 52.0f}, {});
  auto* actions = AddDialogPart(body, "Actions", {kModDialogWidth, 64.0f}, {});
  auto* nav     = pages ? pages->transform() : nullptr;
  auto* bar     = actions ? actions->transform() : nullptr;
  if (!nav || !bar)
    return false;
  pager      = il2cpp::GcHandle::Strong(pages);
  toolbar    = il2cpp::GcHandle::Strong(actions);
  page_label = il2cpp::GcHandle::Strong(
      AddDialogText(nav, "Page", font, 22.0f, {300.0f, 44.0f}, {}, unity::TMP_Text::Alignment::Center));
  const auto button = [](unity::Transform* parent, std::string_view id, std::string_view label, float x) {
    return il2cpp::GcHandle::Strong(
        AddDialogButton(parent, {std::string(id), std::string(label)}, {236.0f, 52.0f}, {x, 0.0f}));
  };
  previous       = button(nav, kEditorPrevious, "PREVIOUS", -250.0f);
  next           = button(nav, kEditorNext, "NEXT", 250.0f);
  add            = button(bar, kEditorAdd, "ADD KEYS", -250.0f);
  use_default    = button(bar, kEditorDefault, "USE DEFAULT", 0.0f);
  undo           = button(bar, kEditorUndo, "UNDO", 250.0f);
  stop_recording = button(bar, kEditorStopRecording, "STOP", -250.0f);
  type           = button(bar, kEditorType, "TYPE KEYS", 0.0f);
  submit         = button(bar, kEditorSubmit, "ADD", -250.0f);
  stop_typing    = button(bar, kEditorStopTyping, "STOP", 0.0f);
  return pager && toolbar && page_label && previous && next && add && use_default && undo && stop_recording && type
         && submit && stop_typing;
}

void SettingsShortcutEditor::Refresh(const mod_settings::ShortcutDialog& draft, std::string_view help)
{
  auto* field   = input.Get<unity::TMP_InputField>();
  auto* status  = message.Get<unity::TMP_Text>();
  auto* warning = conflicts.Get<unity::TMP_Text>();
  auto* save    = ModDialogButtonOf(kEditorSave);
  if (!unity::Alive(field) || !unity::Alive(status) || !unity::Alive(warning) || !unity::Alive(save))
    return;
  auto* entry = field->gameObject();
  if (!entry)
    return;
  const bool recording = draft.recording(), entering = draft.typing(), busy = recording || entering;
  const auto size  = draft.bindings().size();
  const auto last  = size ? (size - 1) / kSlots : 0;
  page             = count && size > count ? last : std::min(page, last);
  count            = size;
  const auto first = page * kSlots;
  const auto shown = std::clamp<std::size_t>(size - first, 1, kSlots);
  // A managed call can close the popup and discard the draft's backing list.
  // Copy only the current page before exposing any of its controls.
  std::array<std::string, kSlots> labels;
  if (size)
    std::copy_n(draft.bindings().begin() + first, shown, labels.begin());
  else
    labels.front() = "No keys";
  for (std::size_t i = 0; i < chords.size(); ++i) {
    auto* box  = chords[i].box.Get<unity::GameObject>();
    auto* text = chords[i].text.Get<unity::TMP_Text>();
    if (!unity::Alive(box) || !unity::Alive(text))
      return;
    const bool visible = !entering && i < shown;
    box->SetActive(visible);
    if (visible) {
      text->SetText(labels[i]);
      ShowEditorButton(chords[i].remove, size != 0, !busy);
    }
  }
  entry->SetActive(entering);
  if (entering && !typing) {
    field->SetText("");
    if (auto* events = unity::EventSystem::current())
      events->SetSelectedGameObject(entry);
    field->ActivateInputField();
  }
  typing = entering;

  // The chords, two to a line, then the texts, then the buttons that change them.
  constexpr float kLine = 60.0f, kButtons = 64.0f;
  float           end   = entering ? 94.0f : kLine * static_cast<float>((shown + 1) / 2) + 12.0f;
  const bool      paged = last && !entering;
  PlaceEditorRow(pager, paged, -(end + 26.0f));
  if (paged) {
    if (auto* label = page_label.Get<unity::TMP_Text>(); unity::Alive(label))
      label->SetText(std::format("{} / {}", page + 1, last + 1));
    ShowEditorButton(previous, true, !busy && page > 0);
    ShowEditorButton(next, true, !busy && page < last);
    end += kLine;
  }
  status->SetText(entering    ? "Enter one shortcut, like CTRL-F8 or MOUSE4."
                  : recording ? "Press the new keys now. Escape stops."
                              : help);
  status->SetColor(kDialogTextColor);
  end = FitDialogText(status, end, 56.0f) + 8.0f;
  warning->SetText(draft.warning());
  if (!draft.warning().empty())
    end = FitDialogText(warning, end, 28.0f) + 8.0f;

  PlaceEditorRow(toolbar, true, -(end + kButtons * 0.5f));
  ShowEditorButton(add, !busy, draft.can_add());
  ShowEditorButton(use_default, !busy, draft.can_restore());
  ShowEditorButton(undo, true, !busy && draft.can_undo());
  ShowEditorButton(stop_recording, recording, true);
  ShowEditorButton(type, recording, true);
  ShowEditorButton(submit, entering, true);
  ShowEditorButton(stop_typing, entering, true);
  const bool can_save = draft.can_save();
  if (ModDialogButtonOf(kEditorSave) == save && unity::Alive(save)) {
    SetModDialogHeight(end + kButtons);
    save->OverrideInteractable(can_save);
  }
}

void SettingsShortcutEditor::Click(mod_settings::ShortcutDialog& draft, std::string_view id)
{
  using enum mod_settings::ShortcutCommand;
  if (draft.recording()) {
    if (id == kEditorStopRecording || id == kEditorType) {
      draft.Click(Stop);
      if (id == kEditorType)
        draft.Click(Type);
    }
  } else if (draft.typing()) {
    if (id == kEditorStopTyping)
      draft.Click(Stop);
    else if (id == kEditorSubmit) {
      if (auto* field = input.Get<unity::TMP_InputField>(); unity::Alive(field))
        draft.Click(Submit, 0, field->text());
    }
  } else if (id == kEditorAdd && draft.can_add()) {
    draft.Click(Add);
  } else if (id == kEditorDefault && draft.can_restore()) {
    draft.Click(UseDefault);
  } else if (id == kEditorUndo && draft.can_undo()) {
    draft.Click(Undo);
  } else if (id == kEditorPrevious && page) {
    --page;
  } else if (id == kEditorNext && (page + 1) * kSlots < draft.bindings().size()) {
    ++page;
  } else if (id.starts_with(kEditorRemove)) {
    id.remove_prefix(kEditorRemove.size());
    std::size_t slot        = 0;
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), slot);
    if (error == std::errc{} && end == id.data() + id.size() && slot < kSlots
        && page * kSlots + slot < draft.bindings().size())
      draft.Click(Remove, page * kSlots + slot);
  }
}
#endif
