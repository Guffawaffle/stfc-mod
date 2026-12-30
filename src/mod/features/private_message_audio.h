#pragma once

// Realtime chat queues owned IDs and an optional weak reference. No message text is stored in the inbox.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace private_message_audio
{
struct Message {
  std::string id, sender, receiving_account;
  bool        muted = false;
};

struct Preview {
  bool sender = false;
  bool text   = false;
};

inline Preview VisibleFields(bool desktop, bool streaming, bool hide_sender, bool hide_message)
{ return desktop && !streaming ? Preview{!hide_sender, !hide_message} : Preview{}; }

inline std::string PlainText(std::string_view value)
{
  // Chat can contain literal comparisons and names in angle brackets. Strip only recognized markup.
  constexpr std::string_view tags[]{"b", "i", "u", "s", "color", "size", "link", "sprite", "font", "mark", "style"};
  std::string                result;
  while (!value.empty()) {
    unsigned char c = value.front();
    value.remove_prefix(1);
    if (c == '<') {
      const auto end = value.find_first_of("<>");
      if (end != value.npos && value[end] == '>') {
        auto tag = value.substr(0, end);
        if (tag.starts_with('/'))
          tag.remove_prefix(1);
        const auto name  = tag.substr(0, tag.find_first_of(" =/"));
        const bool color = name.starts_with('#') && name.size() > 1
                           && name.find_first_not_of("0123456789abcdefABCDEF", 1) == name.npos;
        if (name == "br" || color || std::ranges::contains(tags, name)) {
          value.remove_prefix(end + 1);
          if (name != "br")
            continue;
          c = ' ';
        }
      }
    }
    if (c <= 32 || c == 127) {
      if (!result.empty() && result.back() != ' ')
        result += ' ';
    } else {
      result += static_cast<char>(c);
    }
  }
  if (result.ends_with(' '))
    result.pop_back();
  return result;
}

// Resolve only the fields permitted both when the message arrived and when it is delivered.
template <class ReadName, class ReadText, class Emit>
void Notify(const Message& message, Preview received, Preview current, ReadName name, ReadText text, Emit emit)
{
  std::string title = "Private message";
  if (received.sender && current.sender) {
    const auto sender = PlainText(name());
    if (!sender.empty() && sender != message.sender && sender != message.receiving_account)
      title += " from " + sender;
  }
  auto body = received.text && current.text ? PlainText(text()) : std::string{};
  emit(title, body.empty() ? "You received a new private message." : body);
}

template <class Entry = Message> class Inbox
{
public:
  struct Ticket {
    uint64_t epoch;
    Preview  preview;
  };
  Ticket Capture()
  {
    std::lock_guard lock(mutex_);
    return {epoch_, preview_};
  }
  void Push(uint64_t epoch, Entry message)
  {
    std::lock_guard lock(mutex_);
    if (epoch != epoch_)
      return;
    // Bound the mod's handoff if frame delivery stalls. This does not alter the game's receive path.
    if (pending_.size() == 256)
      pending_.pop_front();
    pending_.push_back(std::move(message));
  }
  std::deque<Entry> Take(Preview preview = {})
  {
    std::lock_guard lock(mutex_);
    preview_ = preview;
    std::deque<Entry> messages;
    messages.swap(pending_);
    return messages;
  }
  void Reset(Preview preview = {})
  {
    std::lock_guard lock(mutex_);
    ++epoch_;
    preview_ = preview;
    pending_.clear();
  }

private:
  std::mutex        mutex_;
  uint64_t          epoch_ = 0;
  Preview           preview_;
  std::deque<Entry> pending_;
};

// Game-thread-only. Keep recent IDs across in-process reloads so reconnect repeats stay silent; a different
// account replaces the cache. Remember muted/disabled deliveries too, independently of audio coalescing.
class Gate
{
public:
  using Clock = std::chrono::steady_clock;

  void ResetSession()
  {
    startup_end_.reset();
    last_pending_.reset();
  }
  bool WaitingForChat() const
  { return !startup_end_; }
  void ChatReady(Clock::time_point now)
  {
    if (WaitingForChat())
      startup_end_ = now + std::chrono::seconds(10);
  }

  bool Observe(const Message& message, std::string_view local_user, bool enabled, Clock::time_point now = Clock::now())
  {
    if (local_user.empty() || message.receiving_account != local_user || message.id.empty() || message.sender.empty())
      return false;
    if (local_user != local_user_) {
      local_user_ = local_user;
      recent_.clear();
      last_pending_.reset();
    }
    if (std::ranges::find(recent_, message.id) != recent_.end())
      return false;
    if (recent_.size() == 256)
      recent_.pop_front();
    recent_.push_back(message.id);
    if (!enabled || message.muted || message.sender == local_user)
      return false;

    // Realtime delivery has no replay flag. Group only the initial burst, even when it spans frames.
    // An eligible DM can arrive before the chat manager finishes initializing.
    ChatReady(now);
    if (now >= *startup_end_)
      return true;
    if (last_pending_ && now - *last_pending_ >= std::chrono::seconds(2)) {
      startup_end_ = now;
      return true;
    }
    return !std::exchange(last_pending_, now);
  }

private:
  std::string                      local_user_;
  std::deque<std::string>          recent_;
  std::optional<Clock::time_point> startup_end_, last_pending_;
};
} // namespace private_message_audio
