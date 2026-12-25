#include "features/checkbox.h"
#include "features/settings_dialog.h"
#include "features/settings_preview.h"
#include "game/settings_values.h"
#include "game/ui.h"
#include "settings/sync_editor.h"

#include <stdexcept>

#if (defined(_WIN32) && defined(_M_X64)) || defined(__APPLE__)
namespace
{
using Editor = sync_settings::Editor;
class SyncDialog final : public SettingsPreview
{
  struct Tab {
    il2cpp::GcHandle label, underline;
  };
  static constexpr float kTabWidth  = kModDialogWidth / Editor::tabs;
  static constexpr float kTabHeight = 50.f;

  std::array<Tab, Editor::tabs> tabs_;
  il2cpp::GcHandle              heading_, section_, count_;

  std::shared_ptr<sync_settings::Draft>          draft_;
  Editor                                         editor_;
  std::array<il2cpp::GcHandle, Editor::controls> controls_;
  std::array<il2cpp::GcHandle, Editor::power - Editor::choices + 1> labels_;
  il2cpp::GcHandle                               position_, scope_, summary_, details_, notice_, status_, explain_;
  static std::string                             Name(size_t i)
  { return "SyncChoice" + std::to_string(i); }
  static GenericButtonWidget* Make(unity::Transform* body, size_t i)
  {
    auto button = [&](float x, float y, float width = 310.f) {
      return AddDialogButton(body, {Name(i), " "}, {width, 38}, {x, -y});
    };
    if (i < Editor::visible)
      return button(-213, 62 + 47.f * float(i));
    if (i <= Editor::next)
      return button(i == Editor::prev ? -292.5f : -133.5f, 346, 151);
    if (i == Editor::add)
      return button(-213, 402);
    if (i == Editor::remove)
      return button(163, 451, 218);
    return button(-213, 154 + 56.f * float(i - Editor::token));
  }

  bool MakeTab(unity::Transform* body, il2cpp::Object* font, size_t i)
  {
    const auto  slot = i - Editor::connection;
    const float x    = (float(slot) + .5f) * kTabWidth - kModDialogWidth * .5f;
    auto*       button =
        AddDialogFlatButton(body, Name(i), {kTabWidth, kTabHeight}, {x, -kTabHeight * .5f}, {.055f, .13f, .17f, 1});
    auto* parent = button ? button->transform() : nullptr;
    if (!parent)
      return false;
    auto& tab    = tabs_[slot];
    controls_[i] = il2cpp::GcHandle::Strong(button);
    tab.label    = il2cpp::GcHandle::Strong(AddDialogText(parent, "SectionName", font, 20, {kTabWidth - 4, 40}, {0, 1},
                                                          unity::TMP_Text::Alignment::Center));
    auto* line   = AddDialogImage(AddDialogPart(parent, "Underline", {kTabWidth - 20, 4}, {0, 2 - kTabHeight * .5f}),
                                  {.43f, .85f, 1, 1});
    if (!line)
      return false;
    line->SetRaycastTarget(false);
    tab.underline = il2cpp::GcHandle::Strong(line->gameObject());
    return controls_[i] && tab.label && tab.underline;
  }

  bool PaintTab(size_t i, const sync_settings::ControlState& choice)
  {
    const auto& tab   = tabs_[i - Editor::connection];
    auto*       label = tab.label.Get<unity::TMP_Text>();
    auto*       line  = tab.underline.Get<unity::GameObject>();
    if (!unity::Alive(label) || !unity::Alive(line))
      return false;
    label->SetText(choice.label);
    label->SetColor(choice.selected ? unity::Color{1, 1, 1, 1} : unity::Color{.68f, .79f, .84f, 1});
    line->SetActive(choice.selected);
    return true;
  }

  // Reuse the same ten category slots across tabs. The toggle and its label
  // share a hit area, with a gap between adjacent rows and columns.
  bool MakeCheck(unity::Transform* body, il2cpp::Object* font, size_t i)
  {
    auto*       parent    = body->As<unity::RectTransform>();
    const char* failure   = nullptr;
    auto*       toggle    = parent ? CreateModCheckbox(parent, Name(i), " ", font, 38, false, failure, 0, 6) : nullptr;
    auto*       transform = toggle ? toggle->transform() : nullptr;
    auto*       rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
    auto*       object    = toggle ? toggle->gameObject() : nullptr;
    auto        texts     = il2cpp::Items(object ? object->GetComponentsInChildren<unity::TMP_Text>(true) : nullptr);
    if (!rect || texts.size() != 1 || !unity::Alive(texts.front()))
      return false;

    const auto slot = i - Editor::choices;
    // Retain the label before creating the hit area. The lookup array is temporary.
    labels_[slot] = il2cpp::GcHandle::Strong(texts.front());
    controls_[i]  = il2cpp::GcHandle::Strong(toggle);
    if (!controls_[i] || !labels_[slot])
      return false;
    const bool           power = i == Editor::power;
    const unity::Vector2 size{power ? 310.f : 151.f, 40};
    const unity::Vector2 at = power ? unity::Vector2{-213, -210}
                                    : unity::Vector2{slot % 2 ? -133.5f : -292.5f, -176 - 49.f * float(slot / 2)};
    rect->Place({.5f, .5f}, {.5f, .5f}, {.5f, .5f}, size, at);
    auto* hit = AddDialogImage(AddDialogPart(rect, "ChoiceHit", size, {}), {0, 0, 0, 0});
    if (!hit)
      return false;
    hit->SetRaycastTarget(true);
    return true;
  }

  bool PaintCheck(size_t i, const sync_settings::ControlState& choice)
  {
    auto* toggle = controls_[i].Get<unity::Toggle>();
    auto* label  = labels_[i - Editor::choices].Get<unity::TMP_Text>();
    if (!unity::Alive(toggle) || !unity::Alive(label))
      return false;
    label->SetText(choice.label);
    label->SetColor(choice.active ? kDialogTextColor : unity::Color{.5f, .59f, .65f, 1});
    if (!toggle->TryCall<"set_interactable", void(bool)>(choice.active))
      return false;
    toggle->SetIsOn(choice.selected);
    const auto observed = toggle->TryCall<"get_isOn", bool()>();
    return observed && observed.value == choice.selected;
  }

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
    // Only the add/edit pages need a tab row. Shift the shared headings and
    // preview together so other pages keep their space for destination rows.
    auto* heading = AddDialogPart(body, "DestinationInfo", {kModDialogWidth, 0}, {});
    auto* info    = heading ? heading->GetComponent<unity::RectTransform>() : nullptr;
    heading_      = il2cpp::GcHandle::Strong(info);
    if (!heading_)
      return false;
    auto label = [&](unity::Transform* parent, const char* name, float size, float w, float h, float x, float y,
                     Align align = Align::Center) {
      return il2cpp::GcHandle::Strong(AddDialogText(parent, name, font, size, {w, h}, {x, -y}, align));
    };
    scope_    = label(info, "AccountScope", 18, 410, 34, 163, 18);
    position_ = label(info, "DestinationPosition", 20, 316, 34, -213, 18);
    summary_  = label(info, "DestinationSummary", 19, 394, 38, 163, 66);
    details_  = label(info, "DataPreview", 18, 378, 254, 163, 217, Align::Top);
    notice_   = label(info, "ScopeNotice", 16, 382, 59, 163, 386);
    section_  = label(body, "SectionHeading", 21, 148, 34, -294, 123, Align::Left);
    count_    = label(body, "SectionCount", 16, 160, 34, -138, 123, Align::Right);
    status_   = label(body, "SyncStatus", 16, 316, 58, -213, 457);
    explain_  = label(body, "ConfirmOperation", 20, 304, 240, -213, 205);
    if (!scope_ || !position_ || !summary_ || !details_ || !notice_ || !section_ || !count_ || !status_ || !explain_)
      return false;
    for (size_t i = 0; i < controls_.size(); ++i) {
      if (Editor::IsTab(i)) {
        if (!MakeTab(body, font, i))
          return false;
      } else if (Editor::IsCheckbox(i)) {
        if (!MakeCheck(body, font, i))
          return false;
      } else {
        controls_[i] = il2cpp::GcHandle::Strong(Make(body, i));
        if (!controls_[i])
          return false;
      }
    }
    return Update();
  }
  void Status(std::string_view error) override
  {
    if (!error.empty() && draft_->reviewed) {
      editor_.Browse();
      if (!Update())
        return;
    }
    auto* status = status_.Get<unity::TMP_Text>();
    if (!unity::Alive(status))
      return;
    if (auto* apply = ModDialogButtonOf("Save"); unity::Alive(apply)) {
      const auto action = editor_.Primary();
      SetDialogButtonText(apply, action.label);
      apply->OverrideInteractable(action.active);
    }
    if (auto* back = ModDialogButtonOf("Cancel"); unity::Alive(back))
      SetDialogButtonText(back, editor_.Left());
    status->SetText(error.empty() ? editor_.Guidance() : std::string(error));
    status->SetColor(error.empty() && editor_.Warning().empty() ? kDialogTextColor : kDialogWarningColor);
  }
  bool ReadControls() override
  {
    if (!sync_settings::IsCurrent(*draft_))
      return false;
    bool changed = false;
    auto read    = [&](size_t i) -> std::optional<bool> {
      auto* toggle = controls_[i].Get<unity::Toggle>();
      if (!unity::Alive(toggle))
        return {};
      const auto value = toggle->TryCall<"get_isOn", bool()>();
      if (!value)
        return {};
      return value.value;
    };
    return editor_.ReadChecks(read, changed) && (!changed || PaintPreview());
  }
  bool Click(std::string_view id) override
  {
    for (size_t i = 0; i < controls_.size(); ++i)
      if (!Editor::IsCheckbox(i) && id == Name(i)) {
        editor_.Click(i, sync_settings::Paste);
        return Update();
      }
    return false;
  }
  bool Navigate(bool primary) override
  {
    // Dispatch reads the visible toggles before a primary click. Cancel and
    // Escape must discard the draft without sampling a pending press.
    if (!sync_settings::IsCurrent(*draft_) || editor_.Footer(primary) != Editor::Result::Stay)
      return false;
    if (!Update())
      throw std::runtime_error("Sync dialog unavailable");
    return true;
  }
  bool DismissPicker() override
  { return Navigate(false); }
  bool PaintPreview()
  {
    auto text = [](const il2cpp::GcHandle& owner, std::string_view value) {
      auto* label = owner.Get<unity::TMP_Text>();
      if (!unity::Alive(label))
        return false;
      label->SetText(value);
      return true;
    };
    if (!text(position_, editor_.Position()) || !text(scope_, editor_.Scope()) || !text(summary_, editor_.Summary())
        || !text(details_, editor_.Preview()) || !text(notice_, editor_.Notice()) || !text(explain_, editor_.Explain())
        || !text(section_, editor_.Section()) || !text(count_, editor_.SectionCount()))
      return false;
    notice_.Get<unity::TMP_Text>()->SetColor(editor_.Confirming() ? kDialogWarningColor : kDialogTextColor);
    Status({});
    return true;
  }
  bool Update()
  {
    auto* info = heading_.Get<unity::RectTransform>();
    if (!unity::Alive(info))
      return false;
    info->SetAnchoredPosition({0, editor_.Editing() ? -kTabHeight - 6.f : 0.f});
    for (size_t i = 0; i < controls_.size(); ++i) {
      auto* widget = controls_[i].Get<unity::Component>();
      auto* object = unity::Alive(widget) ? widget->gameObject() : nullptr;
      if (!unity::Alive(object))
        return false;
      const auto choice = editor_.Control(i);
      object->SetActive(!choice.label.empty());
      if (choice.label.empty())
        continue;
      if (Editor::IsTab(i)) {
        if (!PaintTab(i, choice))
          return false;
        continue;
      }
      if (Editor::IsCheckbox(i)) {
        if (!PaintCheck(i, choice))
          return false;
        continue;
      }
      auto* button = controls_[i].Get<GenericButtonWidget>();
      button->OverrideAppearance(choice.selected ? GenericButtonContext::Appearance::Primary
                                                 : GenericButtonContext::Appearance::Secondary);
      SetDialogButtonText(button, choice.label);
      button->OverrideInteractable(choice.active);
    }
    return PaintPreview();
  }
};
} // namespace
std::shared_ptr<SettingsPreview> ConfigureSyncEditor(ModDialog& dialog, std::shared_ptr<sync_settings::Draft> draft)
{
  auto editor    = std::make_shared<SyncDialog>(std::move(draft));
  dialog.height  = 490;
  dialog.buttons = {{"Cancel", "CLOSE"}, {"Save", "EDIT", true}};
  dialog.build   = [editor](unity::Transform* body, il2cpp::Object* font) { return editor->Build(body, font); };
  return editor;
}
#endif
