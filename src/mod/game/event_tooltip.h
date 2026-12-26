#pragma once

#include "event_list.h"
#include "event_tracker_cache.h"

#include <unity/input.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <vector>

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

inline Result Display(LocaleTextContext* header, LocaleTextContext* first, const std::string& body, int32_t objectives)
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

  // The widget still requires a description context to enable the body when overriding its
  // text. Keep the entire override on a fresh context. The native loader owns dismissal.
  auto*                context  = il2cpp::Allocate<Context>();
  auto*                contents = il2cpp::NewString(body);
  const unity::Vector2 position{mouse.value.x, mouse.value.y};
  if (!context || !contents
      || !context->TryCall<".ctor", void(unity::Vector2, LocaleTextContext*, LocaleTextContext*)>(position, header,
                                                                                                  first))
    return {"context", objectives};
  context->SetField<"_descriptionOverrideText">(contents);
  context->SetField<"_shouldOverrideDescriptionLocale">(true);
  if (!context->Get<"ShouldOverrideDescriptionLocale", bool>()
      || context->Get<"DescriptionOverrideText", Il2CppString*>() != contents)
    return {"body", objectives};
  if (!loader->TryCall<"Show", void(IContext*)>(context))
    return {"show", objectives};
  return {"requested", objectives};
}

// MissionInfoWidget and TaskDetailsWidget both format their text with a single ConfigId.
inline Result ShowTask(EventModel* event, int32_t current, int32_t maximum, LocaleTextContext* name,
                       LocaleTextContext* description, LocaleTextContext* fallback)
{
  auto* id = event ? event->Get<"ConfigId", Il2CppString*>() : nullptr;
  if (!id)
    return {"settings"};
  auto* title = EventLocaleForConfig(name, id);
  if (EventTrackerText(title, id).empty())
    return {"title"};
  auto* detail = EventLocaleForConfig(description, id);
  auto  body   = EventTrackerText(detail, id);
  if (body.empty()) {
    detail = EventLocaleForConfig(fallback, id);
    body   = EventTrackerText(detail, id);
  }
  if (body.empty())
    return {"description"};
  body += std::format("\n\n{}/{}", current, maximum);
  return Display(title, detail, body, 1);
}

inline Result ShowDaily(EventModel* event, int32_t current, int32_t maximum)
{
  auto* locale = event_tracker_cache::DailyLocale();
  if (!locale)
    return {"settings"};
  return ShowTask(event, current, maximum, locale->Field<"_dailyTitleIdFormat", LocaleTextContext*>(),
                  locale->Field<"_dailyLongDescriptionIdFormat", LocaleTextContext*>(),
                  locale->Field<"_dailyDescriptionIdFormat", LocaleTextContext*>());
}

inline Result ShowAllianceTask(EventModel* task, int32_t current, int32_t maximum)
{
  auto* locale = event_tracker_cache::Existing().TournamentLocale();
  if (!locale)
    return {"settings"};
  return ShowTask(task, current, maximum, locale->EventNameLocale(),
                  locale->Get<"LongDescriptionLocale", LocaleTextContext*>(),
                  locale->Get<"ShortDescriptionLocale", LocaleTextContext*>());
}

inline Result ShowObjectives(event_tracker_cache::Cache& cache, EventModel* event)
{
  // Resolve Count and Item on the live generic list, rather than on System.Object.
  il2cpp::Object* list = event->Get<"ScoringObjectives", ServerManagedReference*>();
  if (!list || !list->Is<event_list::ManagedList>())
    return {"list"};
  const auto count = list->TryCall<"get_Count", int32_t()>();
  if (!count || count.value <= 0)
    return {"no objectives"};
  auto* locale = cache.TournamentLocale();
  if (!locale)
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

  return Display(header, first, body, count.value);
}

inline Result Show(const std::string& config, int64_t start, int64_t end, int64_t details_id)
{
  auto  cache = event_tracker_cache::Existing();
  auto* event = cache.FindRound(config, start, end, details_id, event_tracker_cache::Lookup::Scoring);
  return event ? ShowObjectives(cache, event) : Result{"round"};
}

// META parents can have no scoring list. A GOAL is a group of objectives, each with
// its own ConfigId. Keep the descriptions scoped to that day and category.
inline Result ShowMeta(event_tracker_cache::Cache& cache, EventModel* parent, const std::vector<EventModel*>& goals,
                       const std::string& title, const std::string& progress)
{
  if (goals.empty()) {
    const auto result = ShowObjectives(cache, parent);
    if (result.reason == "requested" || result.reason == "busy")
      return result;
  }
  auto* locale = cache.TournamentLocale();
  auto* header = locale ? locale->Get<"EventObjectivesTooltipTitleContext", LocaleTextContext*>() : nullptr;
  if (!header || header->Identifier().empty())
    return {"settings"};
  auto*       meta = event_tracker_cache::MetaSettings();
  std::string body = title;
  if (!progress.empty())
    body += "\n" + progress;
  std::vector<std::string> seen;
  const auto               describe = [&](EventModel* model) {
    auto* id = model->Get<"ConfigId", Il2CppString*>();
    if (!id)
      return;
    const auto add = [&](LocaleTextContext* text) {
      auto line = EventTrackerText(EventLocaleForConfig(text, id), id);
      if (line.empty() || line == title || std::ranges::find(seen, line) != seen.end())
        return false;
      body += "\n\n" + line;
      seen.push_back(std::move(line));
      return true;
    };
    if (meta)
      add(meta->Get<"Title", LocaleTextContext*>());
    if (!meta || !add(meta->Get<"Description", LocaleTextContext*>())) {
      if (!add(locale->Get<"LongDescriptionLocale", LocaleTextContext*>()))
        add(locale->Get<"ShortDescriptionLocale", LocaleTextContext*>());
    }
  };
  if (goals.empty())
    describe(parent);
  for (auto* goal : goals)
    describe(goal);
  return Display(header, header, body, static_cast<int32_t>(goals.size()));
}
} // namespace event_tooltip
