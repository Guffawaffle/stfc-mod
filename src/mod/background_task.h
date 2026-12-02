#pragma once
#include <future>
#include <thread>
#include <type_traits>
#include <utility>

namespace mod_tasks
{
// Unlike std::async, destroying this future never waits for its worker. Callers
// own admission/cancellation and must keep captured inputs alive independently
// of the future. Worker exceptions are delivered by future::get().
template <typename Function> auto RunBackground(Function&& function)
{
  using Result = std::invoke_result_t<Function>;
  std::packaged_task<Result()> task(std::forward<Function>(function));
  auto                         result = task.get_future();
  std::thread(std::move(task)).detach();
  return result;
}
} // namespace mod_tasks
