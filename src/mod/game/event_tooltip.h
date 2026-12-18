#pragma once

#include "event_list.h"
#include "event_tracker_cache.h"

#include <unity/input.h>

#include <cmath>
#include <string>
#include <string_view>

namespace event_tooltip
{
struct UIManager : MonoSingleton<UIManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.SharedFeatures", "UIManager">;
};

struct Loader : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Tooltip", "TooltipLoadAndShow">;
};

struct IContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Tooltip", "ITooltipContext">;
};

struct Context : IContext {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Tooltip", "TooltipContext">;
};

struct ScoringInfo : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimePlatform.Models", "EventScoringInfo">;
};

struct Result {
  std::string_view reason;
  int32_t          objectives = 0;
};

// Match TournamentSelectionCarouselWidget.SetObjectivesTooltipLocales. Both identifiers take
// ITournamentObjective.Id (Int64), then the string ConfigId. Preserve the game's rich text.
inline std::string Translate(LocaleTextContext* context)
{
  if (!context)
    return {};
  auto* value = LocaleUtilities::Localize(context);
  auto  text  = value ? il2cpp::ToUtf8(value) : std::string{};
  return text == context->Identifier() ? std::string{} : text;
}

inline Result Show(const std::string& config, int64_t start, int64_t end)
{
  const auto mouse = unity::Input::TryMousePosition();
  if (!mouse || !std::isfinite(mouse.value.x) || !std::isfinite(mouse.value.y))
    return {"pointer"};
  auto* ui     = UIManager::Existing();
  auto* loader = unity::Alive(ui) ? ui->Get<"TooltipLoader", Loader*>() : nullptr;
  if (!unity::Alive(loader))
    return {"loader"};
  const auto busy  = loader->TryCall<"get_InProgress", bool()>();
  const auto shown = loader->TryCall<"get_IsShownOrShowing", bool()>();
  if (!busy || !shown || busy.value || shown.value)
    return {"busy"};

  auto  cache = event_tracker_cache::Existing();
  auto* event = cache.Find(config);
  if (!event || event->ConfigId() != config || event->DailyGoal())
    return {"event"};
  auto* schedule = event->Schedule();
  if (!schedule)
    return {"schedule"};
  const auto from = schedule->TryStartTime();
  const auto to   = schedule->TryEndTime();
  if (!from || !to || from.value.Ticks() != start || to.value.Ticks() != end)
    return {"round"};

  // Resolve Count and Item on the live generic list, rather than on System.Object.
  il2cpp::Object* list = event->Get<"ScoringObjectives", ServerManagedReference*>();
  if (!list || !list->Is<event_list::ManagedList>())
    return {"list"};
  const auto count = list->TryCall<"get_Count", int32_t()>();
  if (!count || count.value <= 0)
    return {"no objectives"};
  auto* locale = cache.manager->Field<"_tournamentLocaleSettings", TournamentLocaleSettings*>();
  if (!unity::Alive(locale))
    return {"settings"};
  auto* header      = locale->Get<"EventObjectivesTooltipTitleContext", LocaleTextContext*>();
  auto* title       = locale->Get<"EventObjectiveTitleContext", LocaleTextContext*>();
  auto* description = locale->Get<"EventObjectiveDescriptionContext", LocaleTextContext*>();
  auto* config_id   = event->Get<"ConfigId", Il2CppString*>();
  auto* object      = il2cpp::ObjectClass();
  if (!header || header->Identifier().empty() || !title || !description || !config_id || !object)
    return {"templates"};

  std::string        body;
  LocaleTextContext* first = nullptr;
  for (int32_t i = 0; i < count.value; ++i) {
    auto* item = list->Call<"get_Item", ServerManagedReference*>(i);
    auto* info = item ? item->As<ScoringInfo>() : nullptr;
    if (!info)
      return {"objective type", count.value};
    const auto id   = info->TryCall<"get_Id", int32_t()>();
    auto*      key  = id ? il2cpp::Box<int64_t>(id.value) : nullptr;
    auto*      args = il2cpp::Array<Il2CppObject*>::New(object, 2);
    if (!key || !args)
      return {"identifiers", count.value};
    args->Set(0, key);
    args->Set(1, &config_id->object);
    auto* label  = EventLocaleCopy(title, args);
    auto* detail = EventLocaleCopy(description, args);
    auto  name   = Translate(label);
    auto  text   = Translate(detail);
    if (!label || !detail || (name.empty() && text.empty()))
      return {"translation", count.value};
    if (!i)
      first = detail;
    else
      body += "\n\n----------------\n\n";
    body += name;
    if (!name.empty() && !text.empty())
      body += "\n\n";
    body += text;
  }

  // The widget still requires a description context to enable the body when overriding its
  // text. Keep the entire override on a fresh context. The native loader owns dismissal.
  auto*                context  = il2cpp::Allocate<Context>();
  auto*                contents = il2cpp::NewString(body);
  const unity::Vector2 position{mouse.value.x, mouse.value.y};
  if (!context || !contents
      || !context->TryCall<".ctor", void(unity::Vector2, LocaleTextContext*, LocaleTextContext*)>(position, header,
                                                                                                  first))
    return {"context", count.value};
  context->SetField<"_descriptionOverrideText">(contents);
  context->SetField<"_shouldOverrideDescriptionLocale">(true);
  if (!context->Get<"ShouldOverrideDescriptionLocale", bool>()
      || context->Get<"DescriptionOverrideText", Il2CppString*>() != contents)
    return {"body", count.value};
  if (!loader->TryCall<"Show", void(IContext*)>(context))
    return {"show", count.value};
  return {"requested", count.value};
}
} // namespace event_tooltip
