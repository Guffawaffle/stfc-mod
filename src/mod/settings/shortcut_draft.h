#pragma once
#include "value_settings.h"
#include <algorithm>
#include <vector>

namespace mod_settings
{
using ShortcutList = std::vector<std::string>;
enum class ShortcutStage { Staged, AlreadyBound, Invalid };
// All edits share the snapshot taken when the editor opened. Only Apply writes,
// so Undo never has to bypass the owner's validation to restore a long list.
class ShortcutDraft
{
public:
  using SameBinding = std::function<bool(const std::string&, const std::string&)>;
  explicit ShortcutDraft(ValueSetting<ShortcutList>& owner, SameBinding sameBinding = std::equal_to<std::string>{})
      : owner_(owner)
      , same_binding_(std::move(sameBinding))
  {
  }
  void Begin()
  {
    Cancel();
    observed_ = owner_.Observe();
  }
  bool Current() const
  { return observed_.state.known() && owner_.IsCurrent(observed_); }
  const ShortcutList& original() const
  {
    static const ShortcutList empty;
    return observed_.state.known() ? *observed_.state.value : empty;
  }
  const ShortcutList& bindings() const
  { return desired_ ? *desired_ : original(); }
  ShortcutStage Stage(std::size_t index, std::optional<std::string> replacement)
  {
    const auto& current = bindings();
    if (!observed_.state.known() || index > current.size()
        || (replacement ? replacement->empty() : index == current.size()))
      return ShortcutStage::Invalid;
    if (replacement && std::any_of(current.begin(), current.end(), [&](const auto& binding) {
          return same_binding_(binding, *replacement);
        }))
      return ShortcutStage::AlreadyBound;
    auto value = current;
    if (!replacement)
      value.erase(value.begin() + index);
    else if (index == value.size())
      value.push_back(*replacement);
    else
      value[index] = *replacement;
    return Replace(std::move(value));
  }
  bool Changed() const
  { return desired_.has_value(); }
  bool pending() const
  { return Changed(); }
  bool Matches(const ShortcutList& other) const
  { return Equivalent(other, bindings()); }
  ShortcutStage Restore(ShortcutList defaults)
  {
    if (!observed_.state.known())
      return ShortcutStage::Invalid;
    if (Matches(defaults))
      return ShortcutStage::AlreadyBound;
    return Replace(std::move(defaults));
  }
  bool CanUndo() const
  { return !history_.empty(); }
  void Undo()
  {
    if (!CanUndo())
      return;
    desired_ = std::move(history_.back());
    history_.pop_back();
  }
  const std::optional<ShortcutList>& desired() const
  { return desired_; }
  Outcome Apply()
  {
    if (!desired_)
      return Outcome::Suppressed;
    const auto result = owner_.SetFromUser(*desired_, observed_).outcome;
    if (result != Outcome::Rejected || !Current())
      Cancel();
    return result;
  }
  void Cancel()
  {
    history_.clear();
    desired_.reset();
    observed_ = {};
  }

private:
  bool Equivalent(const ShortcutList& first, const ShortcutList& second) const
  {
    return std::ranges::equal(first, second,
                              [this](const auto& a, const auto& b) { return a == b || same_binding_(a, b); });
  }
  ShortcutStage Replace(ShortcutList next)
  {
    // An empty optional represents the original list, including its exact spelling.
    // Returning to it is undoable but must not enable Save or trigger persistence.
    constexpr std::size_t historyLimit = 32;
    const bool            original     = Equivalent(next, *observed_.state.value);
    if (history_.size() == historyLimit)
      history_.erase(history_.begin());
    history_.push_back(std::move(desired_));
    if (original)
      desired_.reset();
    else
      desired_ = std::move(next);
    return ShortcutStage::Staged;
  }
  ValueSetting<ShortcutList>&              owner_;
  SameBinding                              same_binding_;
  ValueSnapshot<ShortcutList>              observed_;
  std::optional<ShortcutList>              desired_;
  std::vector<std::optional<ShortcutList>> history_;
};
} // namespace mod_settings
