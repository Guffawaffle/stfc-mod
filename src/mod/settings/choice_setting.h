#pragma once
#include "value_view.h"
#include <functional>
#include <optional>
#include <vector>

namespace mod_settings
{
enum class ChoiceMode { Single, Multiple };

class ChoiceSetting
{
public:
  ChoiceSetting(ValueDefinition<int> definition, std::vector<std::string> labels, ChoiceMode mode = ChoiceMode::Single,
                std::function<void()> on_selection = {})
      : labels_(std::move(labels))
      , mode_(mode)
      , state_(Checked(std::move(definition), labels_.size(), mode))
      , on_selection_(std::move(on_selection))
  {
    for (const auto& label : labels_)
      if (label.empty())
        throw std::invalid_argument("choice label");
  }
  ValueSetting<int>& state()
  { return state_; }
  const std::vector<std::string>& labels() const
  { return labels_; }
  bool multiple() const
  { return mode_ == ChoiceMode::Multiple; }
  // Single choices place one receipt on their selected row. Multi-selects save
  // one bitmask, so their shared heading owns the receipt, including an all-off value.
  std::string StatusText(std::optional<int> row, SaveStatusTextStyle style = SaveStatusTextStyle::Full)
  {
    if (multiple())
      return row ? std::string{} : state_.status_text(style);
    if (!row)
      return {};
    const auto current = state_.Observe();
    return current.state.known() && Contains(*current.state.value, *row) ? state_.status_text(style) : std::string{};
  }
  // An optional presentation effect after a verified native selection. Model
  // reset/retry, observation and rendering do not constitute a selection.
  void NotifySelection() const noexcept
  {
    try {
      if (on_selection_)
        on_selection_();
    } catch (...) {
      // A failed presentation effect cannot undo the already committed value.
    }
  }
  bool Contains(int selected, int index) const
  {
    return index >= 0 && index < static_cast<int>(labels_.size())
           && (multiple() ? (selected & (1 << index)) != 0 : selected == index);
  }
  std::string SelectionLabel(int selected) const
  {
    if (!multiple())
      return labels_.at(selected);
    std::string text;
    for (int i = 0; i < static_cast<int>(labels_.size()); ++i)
      if (Contains(selected, i)) {
        if (!text.empty())
          text += ", ";
        text += labels_[i];
      }
    return text.empty() ? "None" : text;
  }
  std::string title_id() const
  { return state_.id() + ".title"; }
  std::string item_id(int index) const
  { return state_.id() + "." + std::to_string(index); }

private:
  static ValueDefinition<int> Checked(ValueDefinition<int> definition, std::size_t count, ChoiceMode mode)
  {
    if (count < 2 || count > 16 || definition.id.empty() || definition.label.empty() || !definition.read
        || !definition.write)
      throw std::invalid_argument("choice setting definition");
    const auto limit      = mode == ChoiceMode::Multiple ? (1 << count) : static_cast<int>(count);
    auto read       = std::move(definition.read);
    auto write      = std::move(definition.write);
    definition.read       = [read = std::move(read), limit] {
      auto result = read();
      if (result.known() && (*result.value < 0 || *result.value >= limit))
        return ValueReadResult<int>{};
      return result;
    };
    definition.write = [write = std::move(write), limit](int value, std::uint64_t generation) {
      if (value < 0 || value >= limit)
        return ApplyResult::Rejected;
      return write(value, generation);
    };
    return definition;
  }
  std::vector<std::string> labels_;
  ChoiceMode               mode_;
  ValueSetting<int>        state_;
  std::function<void()>    on_selection_;
};
} // namespace mod_settings
