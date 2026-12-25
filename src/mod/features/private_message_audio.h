#pragma once

// Realtime chat hands off owned metadata only. No message body or managed object survives the receive callback.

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

class Inbox
{
public:
  uint64_t Epoch()
  {
    std::lock_guard lock(mutex_);
    return epoch_;
  }
  void Push(uint64_t epoch, Message message)
  {
    std::lock_guard lock(mutex_);
    if (epoch != epoch_)
      return;
    // Bound the mod's handoff if frame delivery stalls. This does not alter the game's receive path.
    if (pending_.size() == 256)
      pending_.pop_front();
    pending_.push_back(std::move(message));
  }
  std::deque<Message> Take()
  {
    std::lock_guard     lock(mutex_);
    std::deque<Message> messages;
    messages.swap(pending_);
    return messages;
  }
  void Reset()
  {
    std::lock_guard lock(mutex_);
    ++epoch_;
    pending_.clear();
  }

private:
  std::mutex          mutex_;
  uint64_t            epoch_ = 0;
  std::deque<Message> pending_;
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
