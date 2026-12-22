#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>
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

// Subscribers live for the process. A batch owns its snapshots until the outermost
// game-thread pass finishes traversing the models. Nested callbacks append to that
// same queue, so all consumers see each sample before any see its successor.
template <class T> class Source
{
public:
  struct Listener {
    void (*receive)(const T&);
    bool (*active)() = nullptr;
  };

  bool Subscribe(Listener listener)
  {
    if (busy_ || !listener.receive
        || std::ranges::any_of(listeners_, [&](auto entry) { return entry.receive == listener.receive; }))
      return false;
    listeners_.push_back(listener);
    return true;
  }

  class Batch
  {
  public:
    explicit Batch(Source& owner)
        : owner_(owner)
        , generation_(owner.generation_)
        , outer_(!std::exchange(owner.busy_, true))
    {
      // Nested game callbacks share the outer traversal's demand. Predicates may
      // themselves re-enter, so leave demand off until the first check completes.
      if (outer_)
        owner_.active_ = std::ranges::any_of(owner_.listeners_, Enabled);
    }
    Batch(const Batch&)            = delete;
    Batch& operator=(const Batch&) = delete;

    ~Batch()
    {
      if (outer_) {
        owner_.Drain();
        owner_.active_ = false;
        owner_.busy_   = false;
      }
    }

    bool Active() const
    { return owner_.active_ && generation_ == owner_.generation_; }

    void Publish(auto&& read)
    {
      if (!Active())
        return;
      if (auto value = read(); value && Active())
        owner_.pending_.push_back(std::move(*value));
    }

  private:
    Source&        owner_;
    const uint64_t generation_;
    const bool     outer_;
  };

  bool Active()
  { return Batch{*this}.Active(); }

  void Publish(auto&& read)
  { Batch{*this}.Publish(read); }

  // Keep registrations across a session reset, never pending observations.
  void Reset()
  {
    ++generation_;
    pending_.clear();
    next_ = 0;
  }

private:
  static bool Enabled(Listener listener) noexcept
  {
    try {
      return !listener.active || listener.active();
    } catch (...) {
      return false;
    }
  }

  void Drain() noexcept
  {
    static_assert(std::is_nothrow_move_constructible_v<T>);
    while (next_ < pending_.size()) {
      const auto generation = generation_;
      // Never hold a reference into the vector across user code, including active().
      const T sample = std::move(pending_[next_++]);
      for (const auto& listener : listeners_) {
        if (generation != generation_)
          break;
        if (!Enabled(listener) || generation != generation_)
          continue;
        try {
          listener.receive(sample);
        } catch (...) {
          // A failed feature must not suppress the next one or escape a native hook.
        }
      }
    }
    pending_.clear();
    next_ = 0;
  }

  std::vector<Listener> listeners_;
  std::vector<T>        pending_;
  size_t                next_       = 0;
  uint64_t              generation_ = 0;
  bool                  busy_       = false;
  bool                  active_     = false;
};
} // namespace game_data
