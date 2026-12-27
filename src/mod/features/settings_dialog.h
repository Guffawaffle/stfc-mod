#pragma once

// The game's MessageBox supplies the panel, title, X and button prefabs. The
// existing Settings text-entry owner manages opening, input and dismissal.
#include "game/settings_native_dialog.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

// One of the game's buttons. `id` is what the dialog's click is called with.
struct ModDialogButton {
  std::string id, label;
  bool        primary = false;
};

struct ModDialog {
  std::string title;

  // A text-only popup uses the game's scrollable body. The Settings owner
  // supplies its footer buttons and handles their clicks like the other dialogs.
  std::string text;

  // Or a popup with content of its own. `build` puts it on `body`, whose centre is the middle of the top edge of the
  // box's content, kModDialogWidth wide and `height` high; false when it cannot.
  std::function<bool(unity::Transform* body, il2cpp::Object* font)> build;
  float                                                             height = 0.0f;
  std::vector<ModDialogButton>                                      buttons;
  std::function<void(std::string_view id)>                          click;
  bool                                                              block_backdrop = false;
};

inline constexpr float kModDialogWidth = 740.0f;

bool PrepareModDialogs();
bool ShieldPendingModDialog(settings_native_dialog::View* view, MessageBoxContext* context);
bool ModDialogCanMount(settings_native_dialog::View* view, MessageBoxContext* context);
bool MountModDialog(settings_native_dialog::View* view, MessageBoxContext* context, ModDialog dialog);
bool ModDialogMounted();
bool PauseModDialogPointer(bool paused);
void UnmountModDialog();
void ModDialogFrame();
void SetModDialogHeight(float height);
void SetModDialogText(std::string_view text);

// --- Content ---

// Each is `size` large with its centre `position` from the centre of `parent`; null when it could not be made.
unity::GameObject*     AddDialogPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
                                     unity::Vector2 position);
unity::Image*          AddDialogImage(unity::GameObject* object, unity::Color color);
unity::TMP_InputField* AddDialogInput(unity::Transform* parent, il2cpp::Object* font);
unity::TMP_Text* AddDialogText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                               unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment);
// One of the game's buttons, only while a dialog is being built.
GenericButtonWidget* AddDialogButton(unity::Transform* parent, const ModDialogButton& button, unity::Vector2 size,
                                     unity::Vector2 position);
// A plain Unity button for custom content. Shares the dialog's click routing and lifetime.
unity::Button* AddDialogFlatButton(unity::Transform* parent, std::string_view id, unity::Vector2 size,
                                   unity::Vector2 position, unity::Color background);
// The dialog's own button `id`, below the content; null when there is none.
GenericButtonWidget* ModDialogButtonOf(std::string_view id);
void                 SetDialogButtonText(GenericButtonWidget* button, std::string_view text);
// Moves `text` so that it starts `top` below the top of the body, as high as it needs and at least `least`. Returns
// where it ends.
float FitDialogText(unity::TMP_Text* text, float top, float least);

// Text that needs the player's attention, and other text.
inline constexpr unity::Color kDialogWarningColor{1.0f, 0.66f, 0.5f, 1.0f};
inline constexpr unity::Color kDialogTextColor{0.78f, 0.86f, 0.9f, 1.0f};
