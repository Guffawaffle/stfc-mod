#pragma once

#include <future>
#include <string>

// Absolute UTF-8 directory, empty on cancel. Only the explicit default action clears the setting.
std::future<std::string> OpenExportFolderPicker();
