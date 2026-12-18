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

inline std::string EventTrackerTitle(LocaleTextContext* original, EventModel* event)
{
  if (!original || !event)
    return {};
  auto* id       = event->Get<"ConfigId", Il2CppString*>();
  auto* language = LanguageManager::Existing();
  if (!id || id->length <= 0 || !unity::Alive(language))
    return {};

  // SetEventName uses ConfigId for an individual card. Its context copy shares the template's arrays.
  // Replace the identifier array on the copy; ApplyIdentifierParameters can overwrite shared entries.
  auto* copy = il2cpp::Allocate<LocaleTextContext>();
  if (!copy || !copy->TryCall<".ctor", void(LocaleTextContext*)>(original))
    return {};
  auto* object = il2cpp::ObjectClass();
  auto* args   = object ? il2cpp::Array<Il2CppObject*>::New(object, 1) : nullptr;
  if (!args)
    return {};
  args->Set(0, &id->object);
  if (!copy->TryCall<"set_IdentifierParameters", void(il2cpp::Array<Il2CppObject*>*)>(args))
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

inline std::string EventTrackerTitle(TournamentSelectionCarouselWidget* source, EventModel* event)
{
  auto* locale = unity::Alive(source) ? source->Field<"_tournamentLocale", TournamentLocaleSettings*>() : nullptr;
  return unity::Alive(locale) ? EventTrackerTitle(locale->EventNameLocale(), event) : std::string{};
}
