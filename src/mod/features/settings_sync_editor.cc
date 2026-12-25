#include "features/settings_dialog.h"
#include "features/settings_preview.h"
#include "game/settings_values.h"
#include "game/ui.h"
#include "settings/sync_editor.h"

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
namespace
{
class SyncDialog final : public SettingsPreview
{
  std::shared_ptr<sync_settings::Draft>                           draft_;
  sync_settings::Editor                                           editor_;
  std::array<il2cpp::GcHandle, sync_settings::Editor::review + 1> controls_;
  il2cpp::GcHandle                                                position_, summary_, details_, status_;
  static std::string                                              Name(size_t i)
  { return "SyncChoice" + std::to_string(i); }

public:
  explicit SyncDialog(std::shared_ptr<sync_settings::Draft> draft)
      : draft_(std::move(draft))
      , editor_(*draft_)
  {
  }
  bool Build(unity::Transform* body, il2cpp::Object* font)
  {
    using Align = unity::TMP_Text::Alignment;
    auto* panel = AddDialogPart(body, "DestinationPreview", {410, 448}, {163, -262});
    if (!panel || !AddDialogImage(panel, {0.08f, 0.16f, 0.22f, 1}))
      return false;
    auto label = [&](const char* name, float size, float w, float h, float x, float y, Align align = Align::Center) {
      return il2cpp::GcHandle::Strong(AddDialogText(body, name, font, size, {w, h}, {x, -y}, align));
    };
    auto title  = label("AccountScope", 18, 410, 34, 163, 18);
    position_   = label("DestinationPosition", 20, 310, 34, -213, 18);
    summary_    = label("DestinationSummary", 19, 394, 38, 163, 66);
    details_    = label("DataPreview", 18, 378, 278, 163, 228, Align::Top);
    auto legacy = label("FileTargets", 16, 382, 54, 163, 394);
    status_     = label("SyncStatus", 16, 310, 54, -213, 462);
    if (!position_ || !summary_ || !details_ || !status_ || !title || !legacy)
      return false;
    title.Get<unity::TMP_Text>()->SetText(draft_->named_profile ? "This account · Launcher profile"
                                                                : "This account · Current settings");
    legacy.Get<unity::TMP_Text>()->SetText(draft_->legacy
                                               ? std::to_string(draft_->legacy)
                                                     + " separate TOML target(s) apply across accounts using this file."
                                               : "Local exports are configured separately.");
    for (size_t i = 0; i < controls_.size(); ++i) {
      const bool  review = i == editor_.review;
      const float x      = review ? 163.f : (i % 2 ? -133.5f : -292.5f);
      const float y      = review ? 452.f : 54.f + 40.f * float(i / 2);
      controls_[i] =
          il2cpp::GcHandle::Strong(AddDialogButton(body, {Name(i), " "}, {review ? 320.f : 151.f, 36}, {x, -y}));
      if (!controls_[i])
        return false;
    }
    return Update();
  }
  void Status(std::string_view text) override
  {
    auto* status = status_.Get<unity::TMP_Text>();
    if (!unity::Alive(status))
      return;
    if (auto* apply = ModDialogButtonOf("Save"); unity::Alive(apply))
      apply->OverrideInteractable(draft_->reviewed && text.empty());
    status->SetText(text);
    status->SetColor(text.empty() ? kDialogTextColor : kDialogWarningColor);
  }
  bool ReadControls() override
  { return sync_settings::IsCurrent(*draft_); }
  bool Click(std::string_view id) override
  {
    for (size_t i = 0; i < controls_.size(); ++i)
      if (id == Name(i)) {
        editor_.Click(i, sync_settings::Paste);
        return Update();
      }
    return false;
  }
  bool DismissPicker() override
  {
    if (editor_.page == sync_settings::Editor::Page::Remove)
      editor_.Click(0, sync_settings::Paste);
    else if (editor_.page == sync_settings::Editor::Page::Review)
      editor_.Click(editor_.review, sync_settings::Paste);
    else
      return false;
    return Update();
  }
  bool Update()
  {
    auto* position = position_.Get<unity::TMP_Text>();
    auto* summary  = summary_.Get<unity::TMP_Text>();
    auto* details  = details_.Get<unity::TMP_Text>();
    if (!unity::Alive(position) || !unity::Alive(summary) || !unity::Alive(details))
      return false;
    position->SetText(editor_.Position());
    summary->SetText(editor_.Summary());
    details->SetText(editor_.Preview());
    for (size_t i = 0; i < controls_.size(); ++i) {
      auto* button = controls_[i].Get<GenericButtonWidget>();
      auto* widget = controls_[i].Get<unity::Component>();
      auto* object = unity::Alive(widget) ? widget->gameObject() : nullptr;
      if (!unity::Alive(button) || !unity::Alive(object))
        return false;
      auto b = editor_.Control(i);
      object->SetActive(!b.label.empty());
      if (b.label.empty())
        continue;
      SetDialogButtonText(button, b.label);
      button->OverrideAppearance(b.selected ? GenericButtonContext::Appearance::Primary
                                            : GenericButtonContext::Appearance::Secondary);
      button->OverrideInteractable(b.active);
    }
    draft_->reviewed = editor_.CanApply();
    Status(editor_.page == sync_settings::Editor::Page::Review ? editor_.Problem() : editor_.hint);
    if (editor_.page == sync_settings::Editor::Page::Review && editor_.Problem().empty()) {
      if (auto* text = status_.Get<unity::TMP_Text>(); unity::Alive(text)) {
        text->SetText("Cached data may send immediately. Sent requests cannot be recalled.");
        text->SetColor(kDialogWarningColor);
      }
    }
    return true;
  }
};
} // namespace
std::shared_ptr<SettingsPreview> ConfigureSyncEditor(ModDialog& dialog, std::shared_ptr<sync_settings::Draft> draft)
{
  auto editor    = std::make_shared<SyncDialog>(std::move(draft));
  dialog.height  = 490;
  dialog.buttons = {{"Cancel", "CANCEL"}, {"Save", "APPLY", true}};
  dialog.build   = [editor](unity::Transform* body, il2cpp::Object* font) { return editor->Build(body, font); };
  return editor;
}
#endif
