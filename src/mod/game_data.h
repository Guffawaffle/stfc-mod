#pragma once

#include <algorithm>
#include <optional>
#include <vector>

namespace game_data
{
// One instance per native observation. A failed read (e.g. null or an empty optional) is
// also a result. Never retry a missing field for each feature interested in the same update.
template <class T> class Field
{
public:
  const T& Read(auto&& read)
  {
    if (!value_)
      value_.emplace(read());
    return *value_;
  }

private:
  std::optional<T> value_;
};

// Register process-lifetime listeners during installation. Deliver synchronously on the
// game thread. The producer owns its hook and supplies values, never borrowed game objects.
template <class T> class Source
{
public:
  struct Listener {
    void (*receive)(const T&);
    bool (*active)() = nullptr;
  };

  bool Subscribe(Listener listener)
  {
    if (publishing_ || !listener.receive
        || std::ranges::any_of(listeners_, [&](auto entry) { return entry.receive == listener.receive; }))
      return false;
    listeners_.push_back(listener);
    return true;
  }

  bool Active()
  {
    Delivery guard(*this);
    return std::ranges::any_of(listeners_, [](auto entry) { return !entry.active || entry.active(); });
  }

  // The producer returns an optional snapshot. No active listeners means no read.
  void Publish(auto&& read)
  {
    Delivery                guard(*this);
    Field<std::optional<T>> sample;
    for (const auto& listener : listeners_) {
      if (listener.active && !listener.active())
        continue;
      const auto& value = sample.Read(read);
      if (!value)
        return;
      listener.receive(*value);
    }
  }

private:
  // A listener may trigger a nested native callback. Give it a fresh sample while
  // keeping registration closed until the outermost delivery returns.
  struct Delivery {
    Source& source;
    bool    previous;
    explicit Delivery(Source& owner)
        : source(owner)
        , previous(owner.publishing_)
    { source.publishing_ = true; }
    ~Delivery()
    { source.publishing_ = previous; }
  };

  std::vector<Listener> listeners_;
  bool                  publishing_ = false;
};
} // namespace game_data
