#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

enum class SectionID : int32_t;

namespace event_store_search
{
enum class Destination { Offer, OtherTab, Unresolved };

// A draft belongs to the Event Store section that opened the offer. A hidden or unbound view can make the current
// tab or bucket unavailable during Back, so wait for the game to identify the destination before giving it the draft.
class OfferReturn
{
public:
  explicit operator bool() const
  { return !text_.empty(); }

  bool PendingIn(SectionID section) const
  { return !text_.empty() && section_ == section; }

  void Clear()
  { text_.clear(); }

  bool Visit(SectionID section, Destination destination, std::optional<SectionID> source, std::string& field_text)
  {
    if (destination == Destination::Offer) {
      if (source && text_.empty() && !field_text.empty()) {
        section_ = *source;
        text_    = std::exchange(field_text, {});
      }
      return !text_.empty();
    }
    if (section_ != section || destination == Destination::OtherTab)
      Clear();
    return false;
  }

  std::string Take(SectionID section, std::optional<bool> bucket_selected, bool field_ready)
  {
    if (!PendingIn(section) || !bucket_selected)
      return {};
    if (*bucket_selected) {
      Clear();
      return {};
    }
    return field_ready ? std::exchange(text_, {}) : std::string{};
  }

private:
  SectionID   section_{};
  std::string text_;
};
} // namespace event_store_search
