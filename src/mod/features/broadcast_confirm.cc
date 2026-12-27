#include "features/features.h"
#include "features/store_input.h"
#include "features/store_prompt.h"
#include "frame.h"
#include "game/chat.h"
#include <chrono>
#include <il2cpp/hook.h>
#include <memory>
#include <spdlog/spdlog.h>
#include <unity/tracker.h>

namespace broadcast_confirm
{
using Messages = ChatMessageListLocalViewController;

struct Draft {
  il2cpp::GcHandle      receiver, field, context;
  std::string           text, channel;
  store_input::Decision decision;
  bool                  Matches(Messages* list) const
  {
    if (!list || receiver.Get() != list || !unity::ActiveAndEnabled(list))
      return false;
    auto* view = unity::Newest<FullScreenChatViewController>();
    if (!unity::ActiveAndEnabled(view) || view->messageList() != list)
      return false;
    const auto active = view->TryChatContext();
    if (!active || active.value != context.Get() || !active.value)
      return false;
    auto* input = list->inputField();
    if (!unity::Alive(input) || field.Get() != input)
      return false;
    auto  current = input->TryCall<"get_text", Il2CppString*>();
    auto  allowed = list->TryCall<"get_IsBroadcastAvailable", bool>();
    auto* target  = active.value->Field<"BroadcastChannelID", Il2CppString*>();
    return allowed && allowed.value && current && current.value && target && !channel.empty() && !text.empty()
           && il2cpp::ToUtf8(target) == channel && il2cpp::ToUtf8(current.value) == text;
  }
};

std::weak_ptr<Draft> confirming;
using Clock              = std::chrono::steady_clock;
auto&             notice = *new il2cpp::GcHandle;
Clock::time_point expires;

void Frame()
{
  if (!notice || ModSessionSuspended() || Clock::now() < expires)
    return;
  if (auto* object = notice.Get<unity::GameObject>(); unity::Alive(object))
    unity::Destroy(object);
  notice = {};
}

void PromptFailed(unity::TMP_InputField* input)
{
  confirming.reset();
  spdlog::warn("[AllianceBroadcastConfirm] Could not open confirmation. Draft left unsent.");
  if (notice || ModSessionSuspended() || !unity::Alive(input))
    return;
  auto label = input->TryCall<"get_textComponent", unity::TMP_Text*>();
  if (!label || !unity::Alive(label.value) || !label.value->font())
    return;
  if (auto* line = AddDialogText(input->transform(), "Broadcast unavailable", label.value->font(), 19.f, {480.f, 32.f},
                                 {0.f, 58.f}, unity::TMP_Text::Alignment::Center)) {
    line->SetText("Broadcast not sent. Retry when the dialog is available.");
    notice  = il2cpp::GcHandle::Strong(line->gameObject());
    expires = Clock::now() + std::chrono::seconds(4);
    if (!notice)
      unity::Destroy(line->gameObject());
  }
}

void                 Send(auto original, Messages* self, bool broadcast)
{
  if (!broadcast) {
    // An Enter event delivered behind our question must not send the draft as ordinary chat.
    if (auto pending = confirming.lock(); pending && store_prompt::Active() && pending->receiver.Get() == self)
      return;
    original(self, false);
    return;
  }
  if (ModSessionSuspended() || store_prompt::Active() || !unity::ActiveAndEnabled(self))
    return;
  auto* view = unity::Newest<FullScreenChatViewController>();
  if (!unity::ActiveAndEnabled(view) || view->messageList() != self)
    return;
  auto  active = view->TryChatContext();
  auto* input  = self->inputField();
  if (!active || !active.value || !unity::Alive(input))
    return;
  auto text = input->TryCall<"get_text", Il2CppString*>();
  if (!text || !text.value || text.value->length <= 0)
    return;
  auto draft      = std::make_shared<Draft>();
  draft->receiver = il2cpp::GcHandle::Weak(self);
  draft->field    = il2cpp::GcHandle::Weak(input);
  draft->context  = il2cpp::GcHandle::Weak(active.value);
  draft->text     = il2cpp::ToUtf8(text.value);
  auto* target    = active.value->Field<"BroadcastChannelID", Il2CppString*>();
  if (!target)
    return;
  draft->channel = il2cpp::ToUtf8(target);
  if (!draft->Matches(self))
    return;
  confirming = draft;
  if (!store_prompt::Open(
          "Alliance Broadcast", "Send this broadcast to the entire alliance?",
          {{"cancel", "CANCEL"}, {"send", "SEND", true}}, [draft, original](std::string_view id) -> std::string {
            auto* list = draft->receiver.Get<Messages>();
            if (!draft->decision.Commit(id == "send", draft->Matches(list), [&] { original(list, true); }))
              return "The draft or channel changed. Review the message and try again.";
            return {};
          }))
    PromptFailed(input);
}

bool Install()
{
  if (!store_prompt::Installed() || !ChatSectionContext::Class::HasField<"BroadcastChannelID", Il2CppString*>()
      || !Messages::Class::Method<bool()>("get_IsBroadcastAvailable"))
    return false;
  il2cpp::HookSet hooks("AllianceBroadcastConfirm");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(Messages::Class::Method<void(bool)>("SendMessageFromInputField")), Send);
  return hooks.Commit();
}
} // namespace broadcast_confirm

const Feature kAllianceBroadcastConfirm{"AllianceBroadcastConfirm",
                                        &Config::Patches::chatpatches,
                                        broadcast_confirm::Install,
                                        broadcast_confirm::Frame,
                                        InstallRequirement::kOptional,
                                        [] {
                                          broadcast_confirm::notice = {};
                                          broadcast_confirm::confirming.reset();
                                        }};
