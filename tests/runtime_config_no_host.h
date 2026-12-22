#pragma once

// Fixture-only Config boundary. It neither instantiates a worker nor touches any native/profile state.
#include "runtime_reload.h"

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace runtime_config_fixture
{
void               SetReloadSnapshot(runtime_config::ReloadSnapshot snapshot);
void               SetCaptureFailure(bool fail);
void               SetPrepareDeferred(bool defer);
void               SetPrepareFailure(bool fail);
void               SetCommitObserver(std::function<void(const toml::table&)> observer);
void               Reset();
const std::vector<std::pair<std::string, std::string>>& SavedSettings();
std::size_t        CaptureCount() noexcept;
std::size_t        PrepareCount() noexcept;
std::size_t        CommitCount() noexcept;
std::size_t        QueueResetCount() noexcept;
const toml::table& AcceptedRaw() noexcept;
} // namespace runtime_config_fixture
