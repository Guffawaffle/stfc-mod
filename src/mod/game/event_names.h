#pragma once

// Localize an individual tournament while only its group card is on screen.
#include "inventory.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <string>

struct TournamentLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "TournamentLocaleSettings">;

  LocaleTextContext* EventNameLocale()
  { return Get<"EventNameLocale", LocaleTextContext*>(); }
};

// The game's context copy shares its arrays. Replace the identifier array before localizing
// so a tracker lookup cannot overwrite the settings used by a card or another objective.
inline LocaleTextContext* EventLocaleCopy(LocaleTextContext* original, il2cpp::Array<Il2CppObject*>* args)
{
  if (!original || !args)
    return nullptr;
  auto* copy = il2cpp::Allocate<LocaleTextContext>();
  if (!copy || !copy->TryCall<".ctor", void(LocaleTextContext*)>(original)
      || !copy->TryCall<"set_IdentifierParameters", void(il2cpp::Array<Il2CppObject*>*)>(args))
    return nullptr;
  return copy;
}

// Both event names and Daily Goal text use one ConfigId identifier.
inline LocaleTextContext* EventLocaleForConfig(LocaleTextContext* original, Il2CppString* id)
{
  if (!original || !id || id->length <= 0)
    return nullptr;
  auto* object = il2cpp::ObjectClass();
  auto* args   = object ? il2cpp::Array<Il2CppObject*>::New(object, 1) : nullptr;
  if (!args)
    return nullptr;
  args->Set(0, &id->object);
  return EventLocaleCopy(original, args);
}

inline std::string EventTrackerText(LocaleTextContext* copy, Il2CppString* id)
{
  auto* language = LanguageManager::Existing();
  if (!copy || !id || !unity::Alive(language))
    return {};

  Il2CppString* translated = nullptr;
  if (!language->Localize(translated, copy) || !translated)
    return {};
  auto title = il2cpp::ToUtf8(translated);
  if (title.find_first_not_of(" \t\r\n") == std::string::npos || title.find_first_of("{}") != std::string::npos
      || title == copy->Identifier() || title == il2cpp::ToUtf8(id))
    return {};
  return title;
}

inline std::string EventTrackerTitle(LocaleTextContext* original, EventModel* event)
{
  auto* id = event ? event->Get<"ConfigId", Il2CppString*>() : nullptr;
  return EventTrackerText(EventLocaleForConfig(original, id), id);
}

inline std::string EventTrackerTitle(TournamentSelectionCarouselWidget* source, EventModel* event)
{
  auto* locale = unity::Alive(source) ? source->Field<"_tournamentLocale", TournamentLocaleSettings*>() : nullptr;
  return unity::Alive(locale) ? EventTrackerTitle(locale->EventNameLocale(), event) : std::string{};
}
