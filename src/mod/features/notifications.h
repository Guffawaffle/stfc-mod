#pragma once

#include <string_view>

// Desktop delivery is independent of native banner visibility and custom audio.
void EmitDesktopNotification(std::string_view title, std::string_view body);
void InitializeDesktopNotifications();

// Suppresses only generic desktop forwarding while the native depletion handler emits its banner.
class ScopedToastNotificationSuppression
{
public:
  ScopedToastNotificationSuppression();
  ~ScopedToastNotificationSuppression();
  ScopedToastNotificationSuppression(const ScopedToastNotificationSuppression&)            = delete;
  ScopedToastNotificationSuppression& operator=(const ScopedToastNotificationSuppression&) = delete;
};

#if __APPLE__
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string_view>

// The game thread retires the previous selection before replacing it. A pending macOS callback
// must finish submitting first or observe a stale generation under the same lock.
namespace mac_banners
{
inline std::mutex            submission;
inline std::atomic<uint64_t> generation{0};

inline void Invalidate()
{
  std::lock_guard lock(submission);
  generation.fetch_add(1, std::memory_order_relaxed);
}
} // namespace mac_banners

void NotificationDesktopMacInit();
void NotificationDesktopMacEmit(std::string_view title, std::string_view body);
#endif
