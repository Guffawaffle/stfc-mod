#pragma once

// Search owners register once during feature installation. Only the current keypress holds game objects.
#include "config.h"
#include "frame.h"
#include "shortcuts.h"

#include "game/search_focus.h"

#include <algorithm>
#include <initializer_list>
#include <map>
#include <vector>

namespace search_focus
{
inline bool Settled(SectionID section)
{
  if (section == SectionID::AppInit || ModSessionSuspended() || !Config::Get().ui.focus_search
      || Shortcut::CaptureBlocksShortcuts())
    return false;
  auto*      manager  = Hub::Sections();
  const auto changing = manager ? manager->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  return changing && !changing.value && manager->CurrentSection() == section;
}

class Request
{
public:
  explicit Request(SectionID section)
      : section_(section)
      , canvas_(il2cpp::GcHandle::Strong(Foreground()))
  {
  }

  template <typename Owner> void Native(Owner* owner)
  {
    if (!OnScreen(owner))
      return;
    auto* field = owner->inputField();
    if (OnScreen(field))
      Offer(owner, field, [](const Request& request) {
        auto* source = request.owner_.Get<Owner>();
        auto* input  = request.field_.Get<InputFieldWidget>();
        return request.Current() && source->inputField() == input && input->TryCall<"Focus", void()>();
      });
  }

  // Resolve weak handles again after EventSystem callbacks, including pooled fields replaced on the same screen.
  template <auto Owner, auto Field> static void Custom(Request& target)
  {
    auto* source = Owner();
    auto* input  = source ? Field() : nullptr;
    if (target.OnScreen(source) && target.OnScreen(input))
      target.Offer(source, input, [](const Request& request) {
        auto*      box     = request.field_.Get<unity::TMP_InputField>();
        const auto current = [&] { return request.Current() && Owner() == request.owner_.Get() && Field() == box; };
        return current() && Activate(box, box->gameObject(), current);
      });
  }

  bool Apply() const
  { return focus_ && !ambiguous_ && focus_(*this); }

private:
  using Focus = bool (*)(const Request&);
  SectionID        section_;
  il2cpp::GcHandle canvas_, owner_, field_;
  Focus            focus_     = nullptr;
  bool             ambiguous_ = false;

  bool OnScreen(il2cpp::Object* object) const
  {
    if (!canvas_ || !object || !unity::ActiveAndEnabled(object))
      return false;
    const auto canvas = CanvasController::TryOf(object);
    return canvas && canvas.value == canvas_.Get();
  }

  bool Current() const
  {
    return Settled(section_) && Foreground() == canvas_.Get() && OnScreen(owner_.Get<il2cpp::Object>())
           && OnScreen(field_.Get<il2cpp::Object>());
  }

  void Offer(il2cpp::Object* owner, il2cpp::Object* field, Focus focus)
  {
    if (focus_) {
      ambiguous_ |= field_.Get() != field || owner_.Get() != owner;
      return;
    }
    owner_ = il2cpp::GcHandle::Strong(owner);
    field_ = il2cpp::GcHandle::Strong(field);
    if (owner_ && field_)
      focus_ = focus;
    else
      ambiguous_ = true;
  }
};

class Registry
{
public:
  using Provider = void (*)(Request&);
  using Handler  = bool (*)(SectionID);

  // Reserve a section even when its editor is unavailable or a drawer owns input.
  void Register(SectionID section, Handler handler)
  {
    auto [it, added] = routes_.emplace(section, handler);
    if (!added && it->second != handler)
      it->second = nullptr;
  }

  // Known hosts go straight to their provider. Other hosts (including stores and shared dock widgets)
  // resolve by the active canvas, without retaining any of the game's pooled controls.
  template <Provider Provide> void Register(std::initializer_list<SectionID> sections = {})
  {
    for (auto section : sections)
      Register(section, [](SectionID active) {
        Request request(active);
        Provide(request);
        return request.Apply();
      });
    if (!std::ranges::contains(providers_, Provide))
      providers_.push_back(Provide);
  }

  template <auto Owner, auto Field> void RegisterCustom(std::initializer_list<SectionID> sections = {})
  { Register<Request::Custom<Owner, Field>>(sections); }

  // An open drawer owns search even when its field is being replaced. The
  // underlying store must never receive a query meant for the drawer.
  void RegisterDrawer(bool (*open)(), Provider provider)
  {
    drawer_open_ = open;
    drawer_      = provider;
  }

  bool Focus() const
  {
    if (ModSessionSuspended())
      return false;
    const auto section = Hub::CurrentSection();
    if (!Settled(section))
      return false;
    if (drawer_open_ && drawer_open_()) {
      Request request(section);
      drawer_(request);
      return request.Apply();
    }
    if (auto it = routes_.find(section); it != routes_.end())
      return it->second && it->second(section);
    Request request(section);
    for (auto provider : providers_)
      provider(request);
    return request.Apply();
  }

private:
  bool (*drawer_open_)()               = nullptr;
  Provider                     drawer_ = nullptr;
  std::map<SectionID, Handler> routes_;
  std::vector<Provider>        providers_;
};

inline Registry& Fields()
{
  static Registry fields;
  return fields;
}
} // namespace search_focus
