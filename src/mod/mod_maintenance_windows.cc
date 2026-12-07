// The graphical recovery shortcut and the rundll32 command use the same
// observed installation, published-release selection and verified apply path.
#include "mod_update_windows.h"

#if _WIN32
#include "../platform/windows/resources.h"
#include "maintenance_releases.h"
#include "release_package.h"
#include <Windows.h>
#include <shellapi.h>
#if STFC_PROFILES_HOST
#include <stfc_profiles/windows_maintenance.h>
#endif
#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

namespace mod_updates::windows
{
namespace
{
  constexpr std::string_view maintenance_index =
      "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json";
  constexpr UINT maintenance_ready = WM_APP + 81;
  enum Control { installation = 501, observed, release_picker, explanation, status, refresh, install, close, backup };

  std::wstring MaintenanceWide(std::string_view value)
  {
    if (value.empty())
      return {};
    const auto count =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (!count)
      throw std::runtime_error("Maintenance text is not valid UTF-8.");
    std::wstring result(count, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(),
                        count);
    return result;
  }

  std::string MaintenanceUtf8(std::wstring_view value)
  {
    if (value.empty())
      return {};
    const auto count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (!count)
      throw std::runtime_error("Maintenance arguments are not valid Unicode.");
    std::string result(count, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(),
                        count, nullptr, nullptr);
    return result;
  }

  std::vector<ReleaseChoice> MaintenanceReleases(const std::function<bool()>& cancelled = {})
  {
    std::string index, list;
    try {
      index = FetchReleaseBodyCancellable(std::string(maintenance_index), max_index_bytes, false, cancelled);
    } catch (const std::exception&) { /* Explicit history repair can work while the recommendation feed is offline. */
    }
    if (!index.empty()) {
      const auto channels = detail::IndexChannels(index);
      const auto release  = channels.is_object() ? channels.find("release") : channels.end();
      if (!channels.is_object() || release == channels.end() || !release->is_string()
          || !ParseReleaseTag(release->get_ref<const std::string&>(), Channel::Release))
        index.clear();
    }
    try {
      list = FetchReleaseBodyCancellable("https://api.github.com/repos/Guffawaffle/stfc-mod/releases?per_page=30",
                                         8 * 1024 * 1024, false, cancelled);
    } catch (const std::exception&) {
      if (index.empty())
        throw;
      list = "[]";
    }
    if (cancelled && cancelled())
      throw std::runtime_error("Preparation cancelled; no sessions were closed.");
    return SelectMaintenanceReleases(list, index);
  }

  Package MaintenancePackage(std::string_view tag, const std::function<bool()>& cancelled)
  {
    if (!ParseReleaseTag(tag, Channel::Release))
      throw std::runtime_error("Choose a published stable release tag, for example v2.8.0.");
    const auto manifest =
        FetchReleaseBodyCancellable(std::string(package_release_root) + std::string(tag) + "/release-manifest.json",
                                    max_package_manifest_bytes, true, cancelled);
    const auto asset = SelectReleaseAsset(manifest, tag, Channel::Release, "version.dll");
    if (!asset)
      throw std::runtime_error("This release has no supported signed Windows package manifest.");
    return {asset->tag, asset->version, asset->source_commit, asset->sha256, asset->profiles_revision};
  }

  std::string InstallMaintenanceChoice(const std::filesystem::path& game, const ReleaseChoice& choice,
                                       const std::function<bool()>& cancelled = {}, bool newer_only = false)
  {
    const auto package = MaintenancePackage(choice.tag, cancelled);
    const auto bytes   = FetchReleaseBodyCancellable(std::string(package_release_root) + choice.tag + "/version.dll",
                                                     max_windows_update_bytes, true, cancelled);
    if (cancelled && cancelled())
      return "Reinstall cancelled; no sessions were closed.";
    return ReinstallRelease(game, bytes, package, newer_only);
  }

  std::string MaintenanceWarning(std::string_view tag)
  {
    // These published releases remain valid explicit repair choices. They are
    // never confused with the stable recommendation while its feed is held.
    if (tag == "v2.7.0" || tag == "v2.7.1" || tag == "v2.8.0")
      return "Known Windows updater issue: the session-review window can open hidden in this release.";
    return {};
  }

  struct MaintenanceWindow {
    bool                  initialized = false;
    std::filesystem::path game;
#if STFC_PROFILES_HOST
    std::unique_ptr<stfc::profiles::WindowsMaintenancePresentation> presentation;
#endif
    InstallationObservation    observation;
    std::vector<ReleaseChoice> releases;
    std::thread                worker;
    std::mutex                 mutex;
    std::string                result;
    bool                       busy = false, close_requested = false;
    std::atomic_bool           cancel_requested = false;
    InstallationObservation    pending_observation;
    std::vector<ReleaseChoice> pending_releases;
    HFONT                      font = nullptr, heading_font = nullptr;
    HBRUSH                     background = nullptr, surface = nullptr;
    bool                       fitting    = false;
    int                        layout_dpi = 0;
    ~MaintenanceWindow()
    {
      cancel_requested = true;
      if (worker.joinable())
        worker.join();
      if (font)
        DeleteObject(font);
      if (heading_font)
        DeleteObject(heading_font);
      if (background)
        DeleteObject(background);
      if (surface)
        DeleteObject(surface);
    }
  };

  struct MaintenancePlacement {
    int id, x, y, width, height;
  };

  std::vector<MaintenancePlacement> MaintenancePlacements(int width, int height)
  {
    if (width < 620 || height < 420)
      throw std::runtime_error("Update & repair needs a larger display work area at this scale.");
    const bool                        dense    = height < 520;
    const bool                        two_rows = width < 822;
    const int                         footer   = height - (two_rows ? 130 : 82);
    const int                         status_y = dense ? 218 : 270;
    std::vector<MaintenancePlacement> result{{0, 24, dense ? 16 : 20, width - 48, 38},
                                             {observed, 24, dense ? 60 : 72, width - 48, 28},
                                             {release_picker, 24, dense ? 100 : 116, width - 48, 260},
                                             {explanation, 24, dense ? 142 : 162, width - 48, dense ? 64 : 92},
                                             {status, 24, status_y, width - 48, footer - status_y - 12},
                                             {installation, 24, height - 28, width - 48, 20},
                                             {refresh, 24, footer, 132, 40}};
    if (two_rows) {
      result.push_back({backup, 172, footer, width - 196, 40});
      result.push_back({close, 24, footer + 48, 132, 40});
      result.push_back({install, 172, footer + 48, width - 196, 40});
    } else {
      result.push_back({backup, 172, footer, 246, 40});
      result.push_back({close, width - 388, footer, 130, 40});
      result.push_back({install, width - 242, footer, 218, 40});
    }
    return result;
  }

  bool FitMaintenanceLayout(HWND window, MaintenanceWindow& state)
  {
    if (state.fitting)
      return true;
    state.fitting = true;
    struct FinishFit {
      bool& fitting;
      ~FinishFit()
      { fitting = false; }
    } finish{state.fitting};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
      return false;
    const auto actual_dpi = GetDpiForWindow(window);
    RECT       frame{};
    if (!AdjustWindowRectExForDpi(&frame, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE,
                                  WS_EX_APPWINDOW, actual_dpi))
      return false;
    const int available_width  = monitor.rcWork.right - monitor.rcWork.left - (frame.right - frame.left) - 16;
    const int available_height = monitor.rcWork.bottom - monitor.rcWork.top - (frame.bottom - frame.top) - 16;
    const int dpi = std::min({static_cast<int>(actual_dpi), available_width * 96 / 620, available_height * 96 / 420});
    if (dpi < 72 || dpi * 4 < static_cast<int>(actual_dpi) * 3)
      return false;
    const int  width      = std::min(886, available_width * 96 / dpi);
    const int  height     = std::min(576, available_height * 96 / dpi);
    const auto placements = MaintenancePlacements(width, height);
    if (state.layout_dpi != dpi) {
      const auto font =
          CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      const auto heading =
          CreateFontW(-MulDiv(22, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      if (!font || !heading) {
        if (font)
          DeleteObject(font);
        if (heading)
          DeleteObject(heading);
        return false;
      }
      for (const auto& placement : placements)
        SendDlgItemMessageW(window, placement.id, WM_SETFONT, reinterpret_cast<WPARAM>(placement.id ? font : heading),
                            TRUE);
      if (state.font)
        DeleteObject(state.font);
      if (state.heading_font)
        DeleteObject(state.heading_font);
      state.font         = font;
      state.heading_font = heading;
      state.layout_dpi   = dpi;
    }
    RECT client{0, 0, MulDiv(width, dpi, 96), MulDiv(height, dpi, 96)};
    if (!AdjustWindowRectExForDpi(&client, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE,
                                  WS_EX_APPWINDOW, actual_dpi))
      return false;
    SetWindowPos(window, nullptr, 0, 0, client.right - client.left, client.bottom - client.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    for (const auto& placement : placements)
      MoveWindow(GetDlgItem(window, placement.id), MulDiv(placement.x, dpi, 96), MulDiv(placement.y, dpi, 96),
                 MulDiv(placement.width, dpi, 96), MulDiv(placement.height, dpi, 96), TRUE);
    return true;
  }

  void MaintenanceText(HWND window, int id, std::string_view text)
  { SetDlgItemTextW(window, id, MaintenanceWide(text).c_str()); }

  void MaintenanceSelection(HWND window, MaintenanceWindow& state)
  {
    const auto  selection = SendDlgItemMessageW(window, release_picker, CB_GETCURSEL, 0, 0);
    const bool  valid     = selection >= 0 && static_cast<size_t>(selection) < state.releases.size();
    std::string details   = "Choose a release from Guffawaffle's unofficial fork. Signature and package checks run "
                            "before any session closes. Settings and profiles are kept.";
    if (valid) {
      const auto& choice = state.releases[selection];
      if (!choice.published_at.empty())
        details += "\r\nPublished: " + choice.published_at;
      const auto warning = MaintenanceWarning(choice.tag);
      if (!warning.empty())
        details += "\r\n" + warning;
      if (const auto installed = mod_version::Parse(state.observation.version);
          installed && *ParseReleaseTag(choice.tag, Channel::Release) < *installed)
        details += "\r\nThis is an older release. Reinstalling it is an explicit rollback.";
    }
    MaintenanceText(window, explanation, details);
    EnableWindow(GetDlgItem(window, install), valid && !state.busy);
  }

  void MaintenanceControls(HWND window, MaintenanceWindow& state)
  {
    EnableWindow(GetDlgItem(window, refresh), !state.busy);
    EnableWindow(GetDlgItem(window, release_picker), !state.busy);
    EnableWindow(GetDlgItem(window, backup), !state.busy && state.observation.restore_available);
    SetDlgItemTextW(window, close, state.busy ? L"Cancel / close" : L"Close");
    MaintenanceSelection(window, state);
  }

  void MaintenanceRefresh(HWND window, MaintenanceWindow& state)
  {
    if (state.busy)
      return;
    if (state.worker.joinable())
      state.worker.join();
    state.busy             = true;
    state.cancel_requested = false;
    MaintenanceControls(window, state);
    MaintenanceText(window, status, "Inspecting the installation and checking published releases…");
    state.worker = std::thread([window, &state] {
      InstallationObservation    observation;
      std::vector<ReleaseChoice> choices;
      std::string                result;
      try {
        observation = ObserveInstallation(state.game);
        result      = observation.details;
        try {
          choices = MaintenanceReleases([&] { return state.cancel_requested.load(); });
          result += "\r\nReady. Select a release to reinstall, then review the running sessions.";
          if (std::none_of(choices.begin(), choices.end(), [](const auto& choice) { return choice.recommended; }))
            result +=
                "\r\nThe recommendation feed is unavailable. Explicit published release choices remain available.";
        } catch (const std::exception& error) {
          result += std::string("\r\nRelease lookup failed: ") + error.what()
                    + "\r\nThe installed files were kept. Refresh to retry.";
        }
      } catch (const std::exception& error) {
        result = std::string("Inspection failed: ") + error.what();
      }
      {
        std::lock_guard lock(state.mutex);
        state.pending_observation = std::move(observation);
        state.pending_releases    = std::move(choices);
        state.result              = std::move(result);
      }
      PostMessageW(window, maintenance_ready, 1, 0);
    });
  }

  void MaintenanceInstall(HWND window, MaintenanceWindow& state)
  {
    const auto selection = SendDlgItemMessageW(window, release_picker, CB_GETCURSEL, 0, 0);
    if (state.busy || selection < 0 || static_cast<size_t>(selection) >= state.releases.size())
      return;
    const auto  choice  = state.releases[selection];
    std::string confirm = "Reinstall " + choice.tag + " from Guffawaffle's fork?\n\n";
    if (const auto installed = mod_version::Parse(state.observation.version);
        installed && *ParseReleaseTag(choice.tag, Channel::Release) < *installed)
      confirm += "Roll back from " + state.observation.version + " to " + choice.version + ".\n\n";
    if (!MaintenanceWarning(choice.tag).empty())
      confirm += MaintenanceWarning(choice.tag) + "\n\n";
    confirm += "The download will be verified first. A session review will ask before any game closes. "
               "Your profiles and settings will be kept.";
    if (MessageBoxW(window, MaintenanceWide(confirm).c_str(), L"Reinstall STFC Mod",
                    MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2)
        != IDOK)
      return;
    if (state.worker.joinable())
      state.worker.join();
    state.busy             = true;
    state.cancel_requested = false;
    MaintenanceControls(window, state);
    MaintenanceText(window, status,
                    "Downloading and verifying " + choice.tag
                        + ". Games stay open until you confirm the session review.");
    state.worker = std::thread([window, &state, choice] {
      std::string result;
      try {
        result = InstallMaintenanceChoice(state.game, choice, [&] { return state.cancel_requested.load(); });
      } catch (const std::exception& error) {
        result = std::string("Reinstall stopped: ") + error.what();
      }
      {
        std::lock_guard lock(state.mutex);
        state.result = std::move(result);
      }
      PostMessageW(window, maintenance_ready, 0, 0);
    });
  }

  void MaintenanceRestore(HWND window, MaintenanceWindow& state)
  {
    if (state.busy || !state.observation.restore_available || state.observation.restore_identity.empty())
      return;
    const auto identity = state.observation.restore_identity;
    const auto text =
        MaintenanceWide("Restore verified local version " + state.observation.restore_version
                        + "?\n\nNo download is needed. Review the running sessions before anything closes. "
                          "Your profiles and settings will be kept.");
    if (MessageBoxW(window, text.c_str(), L"Restore verified backup", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2)
        != IDOK)
      return;
    if (state.worker.joinable())
      state.worker.join();
    state.busy             = true;
    state.cancel_requested = false;
    MaintenanceControls(window, state);
    MaintenanceText(window, status, "Rechecking the verified local backup before session review…");
    state.worker = std::thread([window, &state, identity] {
      std::string result;
      try {
        if (state.cancel_requested.load())
          result = "Restore cancelled; no sessions were closed.";
        else
          result = RestoreMaintenanceBackup(state.game, identity);
      } catch (const std::exception& error) {
        result = std::string("Restore stopped: ") + error.what();
      }
      {
        std::lock_guard lock(state.mutex);
        state.result = std::move(result);
      }
      PostMessageW(window, maintenance_ready, 0, 0);
    });
  }

  LRESULT CALLBACK MaintenanceWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
  {
    auto* state = reinterpret_cast<MaintenanceWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
      state = static_cast<MaintenanceWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (!state)
      return DefWindowProcW(window, message, wparam, lparam);
#if STFC_PROFILES_HOST
    LRESULT handled = 0;
    if (state->presentation && state->presentation->HandleMessage(window, message, wparam, lparam, handled))
      return handled;
#endif
    switch (message) {
      case WM_CREATE: {
        state->background = CreateSolidBrush(RGB(15, 26, 35));
        state->surface    = CreateSolidBrush(RGB(24, 40, 51));
        const auto dpi    = GetDpiForWindow(window);
        state->font =
            CreateFontW(-MulDiv(11, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        state->heading_font =
            CreateFontW(-MulDiv(22, dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        const auto control = [&](int id, const wchar_t* type, const wchar_t* text, DWORD style, int x, int y, int w,
                                 int h) {
          const auto child =
              CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
                              MulDiv(w, dpi, 96), MulDiv(h, dpi, 96), window,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
          SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(id == 0 ? state->heading_font : state->font), TRUE);
          return child;
        };
        control(0, L"STATIC", L"Update & repair STFC Mod", SS_NOPREFIX, 28, 24, 830, 40);
        control(installation, L"EDIT", state->game.c_str(), ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, 28, 78, 830, 26);
        control(observed, L"STATIC", L"Inspecting installed files…", 0, 28, 120, 830, 34);
        control(release_picker, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 28, 170, 830, 260);
        control(explanation, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 28,
                216, 830, 100);
        control(status, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 28, 330,
                830, 150);
        control(refresh, L"BUTTON", L"Refresh", WS_TABSTOP, 28, 506, 140, 44);
        control(backup, L"BUTTON", L"Restore verified backup", WS_TABSTOP, 188, 506, 260, 44);
        control(close, L"BUTTON", L"Close", WS_TABSTOP, 480, 506, 140, 44);
        control(install, L"BUTTON", L"Reinstall selected release", WS_TABSTOP, 640, 506, 218, 44);
#if STFC_PROFILES_HOST
        state->presentation->Attach(window, [window, state] { (void)FitMaintenanceLayout(window, *state); });
#endif
        if (!FitMaintenanceLayout(window, *state))
          return -1;
        state->initialized = true;
        MaintenanceRefresh(window, *state);
        return 0;
      }
      case WM_COMMAND:
        if (LOWORD(wparam) == release_picker && HIWORD(wparam) == CBN_SELCHANGE)
          MaintenanceSelection(window, *state);
        else if (LOWORD(wparam) == refresh)
          MaintenanceRefresh(window, *state);
        else if (LOWORD(wparam) == install)
          MaintenanceInstall(window, *state);
        else if (LOWORD(wparam) == backup)
          MaintenanceRestore(window, *state);
        else if (LOWORD(wparam) == close)
          SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
      case maintenance_ready: {
        if (state->worker.joinable())
          state->worker.join();
        state->busy = false;
        std::lock_guard lock(state->mutex);
        if (wparam) {
          state->observation = std::move(state->pending_observation);
          state->releases    = std::move(state->pending_releases);
          MaintenanceText(window, observed,
                          state->observation.version.empty()
                              ? "Installed state: " + state->observation.state
                              : "Installed: " + state->observation.version + " · " + state->observation.state);
          SendDlgItemMessageW(window, release_picker, CB_RESETCONTENT, 0, 0);
          size_t chosen = 0;
          for (size_t i = 0; i < state->releases.size(); ++i) {
            const auto& choice = state->releases[i];
            const auto  text = MaintenanceWide(choice.tag + (choice.recommended ? " · Recommended" : "")
                                               + (choice.version == state->observation.version ? " · Installed" : ""));
            SendDlgItemMessageW(window, release_picker, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
            if (choice.recommended)
              chosen = i;
          }
          if (!state->releases.empty())
            SendDlgItemMessageW(window, release_picker, CB_SETCURSEL, chosen, 0);
        }
        MaintenanceText(window, status, state->result);
        MaintenanceControls(window, *state);
        if (state->close_requested)
          DestroyWindow(window);
        return 0;
      }
      case WM_CTLCOLORSTATIC:
      case WM_CTLCOLOREDIT:
        SetTextColor(reinterpret_cast<HDC>(wparam), RGB(219, 235, 243));
        SetBkColor(reinterpret_cast<HDC>(wparam), RGB(15, 26, 35));
        return reinterpret_cast<LRESULT>(state->background);
      case WM_ERASEBKGND: {
        RECT rect{};
        GetClientRect(window, &rect);
        FillRect(reinterpret_cast<HDC>(wparam), &rect, state->background);
        return 1;
      }
      case WM_DPICHANGED:
      case WM_DISPLAYCHANGE:
      case WM_SETTINGCHANGE:
        (void)FitMaintenanceLayout(window, *state);
        return 0;
      case WM_CLOSE:
        if (state->busy) {
          state->close_requested  = true;
          state->cancel_requested = true;
          ShowMaintenance();
          MaintenanceText(window, status,
                          "Close requested. Waiting for the active operation to reach a safe stopping point. "
                          "Use Cancel in the session review to keep games running.");
        } else
          DestroyWindow(window);
        return 0;
      case WM_DESTROY:
        if (state->initialized)
          PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }

  nlohmann::json ObservationJson(const InstallationObservation& observed)
  {
    return {{"state", observed.state},
            {"version", observed.version},
            {"sha256", observed.sha256},
            {"signedPublisher", observed.signed_publisher},
            {"restoreAvailable", observed.restore_available},
            {"restoreVersion", observed.restore_version},
            {"details", observed.details}};
  }

  void MaintenanceOutput(const nlohmann::json& value, bool json, bool allow_dialog = true)
  {
    const std::string text   = (json ? value.dump() : value.dump(2)) + "\r\n";
    auto              output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!output || output == INVALID_HANDLE_VALUE) {
      AttachConsole(ATTACH_PARENT_PROCESS);
      output = GetStdHandle(STD_OUTPUT_HANDLE);
    }
    DWORD written = 0;
    DWORD mode    = 0;
    if (output && output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode)) {
      const auto wide = MaintenanceWide(text);
      if (WriteConsoleW(output, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr))
        return;
    }
    if (output && output != INVALID_HANDLE_VALUE
        && WriteFile(output, text.data(), static_cast<DWORD>(text.size()), &written, nullptr))
      return;
    // Run-box invocations have no console. Their read-only result still remains
    // visible instead of disappearing into a detached rundll32 process.
    if (allow_dialog)
      MessageBoxW(nullptr, MaintenanceWide(text).c_str(), L"STFC Mod maintenance", MB_OK | MB_ICONINFORMATION);
  }
} // namespace

void RunMaintenanceWindow()
{
  HMODULE running_module = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&RunMaintenanceWindow), &running_module)) {
    std::wstring path(32768, L'\0');
    const auto   length = GetModuleFileNameW(running_module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size())
      throw std::runtime_error("The running maintenance module path could not be inspected.");
    path.resize(length);
    if (std::filesystem::path(path).filename() == L"version.dll") {
      const auto error = OpenMaintenance();
      if (!error.empty())
        throw std::runtime_error(error);
      return;
    }
  }
  if (ShowMaintenance())
    return;
  MaintenanceWindow state;
  state.game = MaintenanceInstallation();
#if STFC_PROFILES_HOST
  state.presentation = std::make_unique<stfc::profiles::WindowsMaintenancePresentation>(state.game, "repair");
  if (state.presentation->Existing())
    return;
#endif
  HMODULE module = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     reinterpret_cast<LPCWSTR>(&RunMaintenanceWindow), &module);
  WNDCLASSEXW type{sizeof(type)};
  type.lpfnWndProc   = MaintenanceWindowProc;
  type.hInstance     = module;
  type.hCursor       = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  type.lpszClassName = L"STFCModMaintenanceV1";
  type.hIcon         = LoadIconW(module, MAKEINTRESOURCEW(STFC_MOD_BADGE_ICON));
  RegisterClassExW(&type);
  const auto context = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const auto dpi     = GetDpiForSystem();
  RECT       size{0, 0, MulDiv(886, dpi, 96), MulDiv(576, dpi, 96)};
  AdjustWindowRectExForDpi(&size, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0, dpi);
  const auto window =
      CreateWindowExW(WS_EX_APPWINDOW, type.lpszClassName, L"Update & repair STFC Mod · Guffawaffle fork",
                      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT, CW_USEDEFAULT,
                      size.right - size.left, size.bottom - size.top, nullptr, nullptr, module, &state);
  if (!window)
    throw std::runtime_error("The maintenance window could not be created.");
#if STFC_PROFILES_HOST
  if (!state.presentation->Present()) {
    state.cancel_requested = true;
    DestroyWindow(window);
    MSG quit{};
    while (PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE)) {}
    throw std::runtime_error("The maintenance window could not be made visible.");
  }
#else
  ShowWindow(window, SW_SHOWNORMAL);
  if (!IsWindowVisible(window))
    ShowWindow(window, SW_SHOWNORMAL);
#endif
  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    if (!IsDialogMessageW(window, &message)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }
  state.cancel_requested = true;
  if (IsWindow(window))
    DestroyWindow(window);
  if (state.worker.joinable())
    state.worker.join();
  if (context)
    SetThreadDpiAwarenessContext(context);
}

int RunMaintenanceCommand(std::wstring_view command)
{
  bool json = false;
  try {
    if (command.size() > 4096)
      throw std::runtime_error("Maintenance command is too long.");
    int        count = 0;
    const auto argv  = CommandLineToArgvW((L"maintenance " + std::wstring(command)).c_str(), &count);
    if (!argv)
      throw std::runtime_error("Maintenance arguments could not be parsed.");
    struct FreeArgs {
      LPWSTR* value;
      ~FreeArgs()
      { LocalFree(value); }
    } free{argv};
    std::vector<std::string>                     arguments;
    std::optional<std::pair<uint32_t, uint64_t>> wait_host;
    for (int i = 1; i < count; ++i) {
      if (std::wstring_view(argv[i]) == L"--wait-for-host") {
        if (wait_host || i + 2 >= count)
          throw std::runtime_error("Invalid retained-host handoff.");
        const auto process = mod_version::Number(MaintenanceUtf8(argv[++i]), UINT32_MAX);
        const auto created = mod_version::Number(MaintenanceUtf8(argv[++i]), UINT64_MAX);
        if (!process || !created || !*process || !*created)
          throw std::runtime_error("Invalid retained-host process identity.");
        wait_host = std::pair{static_cast<uint32_t>(*process), *created};
      } else if (std::wstring_view(argv[i]) == L"--json") {
        if (json)
          throw std::runtime_error("Do not repeat --json.");
        json = true;
      } else
        arguments.push_back(MaintenanceUtf8(argv[i]));
    }
    if (wait_host)
      AwaitMaintenanceHostExit(wait_host->first, wait_host->second);
    if (arguments.empty()) {
      if (json)
        throw std::runtime_error("Choose --status, --check or --releases with --json.");
      RunMaintenanceWindow();
      return 0;
    }
    const auto& action = arguments.front();
    if (action == "--help" && arguments.size() == 1) {
      MaintenanceOutput(
          {{"ok", true},
           {"usage", "rundll32 version.dll,STFCModMaintenanceV1 "
                     "[--status|--check|--releases|--show|--resume|--update|--reinstall vX.Y.Z] [--json]"},
           {"confirmation", "Update and reinstall always show a session review before closing games."}},
          json);
      return 0;
    }
    const bool reinstall = action == "--reinstall";
    if (arguments.size() != (reinstall ? 2 : 1)
        || (action != "--status" && action != "--check" && action != "--releases" && action != "--show"
            && action != "--resume" && action != "--update" && !reinstall))
      throw std::runtime_error("Unknown maintenance command. Use --help.");
    if (action == "--show") {
      bool shown = ShowMaintenance();
#if STFC_PROFILES_HOST
      if (!shown)
        shown = stfc::profiles::ShowExistingWindowsMaintenanceView(MaintenanceInstallation(), "repair");
#endif
      MaintenanceOutput({{"ok", shown},
                         {"shown", shown},
                         {"message", shown ? "Update window shown." : "No active session-review window was found."}},
                        json);
      return shown ? 0 : 1;
    }
    if (action == "--resume") {
      if (json)
        throw std::runtime_error("--resume opens the review/repair window; use --status for JSON observation.");
      RunMaintenanceWindow();
      return 0;
    }
    const auto game        = MaintenanceInstallation();
    const auto observation = ObserveInstallation(game);
    if (action == "--status") {
      auto       reply      = ObservationJson(observation);
      const bool available  = observation.state != "unavailable";
      reply["ok"]           = available;
      reply["installation"] = MaintenanceUtf8(game.native());
      MaintenanceOutput(reply, json);
      return available ? 0 : 1;
    }
    const auto choices = MaintenanceReleases();
    if (action == "--releases") {
      auto rows = nlohmann::json::array();
      for (const auto& choice : choices)
        rows.push_back({{"tag", choice.tag},
                        {"publishedAt", choice.published_at},
                        {"recommended", choice.recommended},
                        {"warning", MaintenanceWarning(choice.tag)}});
      MaintenanceOutput({{"ok", true}, {"releases", rows}}, json);
      return 0;
    }
    auto selected = choices.end();
    if (reinstall) {
      selected =
          std::find_if(choices.begin(), choices.end(), [&](const auto& choice) { return choice.tag == arguments[1]; });
      if (selected == choices.end())
        throw std::runtime_error(
            "Select one of --releases; only the recent stable releases and recommendation are accepted.");
    } else {
      selected = std::find_if(choices.begin(), choices.end(), [](const auto& choice) { return choice.recommended; });
      if (selected == choices.end())
        throw std::runtime_error("The recommendation feed is unavailable. Explicit --reinstall and --releases can "
                                 "still use release history.");
      const auto installed = mod_version::Parse(observation.version);
      const auto target    = ParseReleaseTag(selected->tag, Channel::Release);
      const bool newer     = installed && target && *target > *installed;
      if (action == "--check") {
        MaintenanceOutput({{"ok", true},
                           {"installed", observation.version},
                           {"recommended", selected->tag},
                           {"updateAvailable", newer}},
                          json);
        return 0;
      }
      if (!newer) {
        MaintenanceOutput(
            {{"ok", true},
             {"changed", false},
             {"message", "No newer recommended release. Use --reinstall for an explicit repair or rollback."}},
            json);
        return 0;
      }
    }
    if (MaintenanceRequiresHandoff()) {
      if (ShowMaintenance()) {
        MaintenanceOutput(
            {{"ok", true},
             {"changed", false},
             {"existing", true},
             {"message", "An existing session review was shown. This request has not installed another release."}},
            json);
        return 0;
      }
      auto relay = reinstall ? L"--reinstall " + MaintenanceWide(selected->tag) : std::wstring(L"--update");
      if (json)
        relay += L" --json";
      const auto error = OpenMaintenance(relay);
      if (!error.empty())
        throw std::runtime_error(error);
      MaintenanceOutput(
          {{"ok", true},
           {"started", true},
           {"installed", false},
           {"confirmationRequired", true},
           {"message",
            "The retained DLL worker will verify the release and show session review. Final results appear there."}},
          json, false); // The retained worker is waiting for this host to exit; never hold it in a modal dialog.
      return 0;
    }
    const auto result    = InstallMaintenanceChoice(game, *selected, {}, !reinstall);
    const bool changed   = result.starts_with("Installed signed ");
    const bool cancelled = result.starts_with("Reinstall cancelled");
    MaintenanceOutput(
        {{"ok", true}, {"changed", changed}, {"cancelled", cancelled}, {"result", result}, {"target", selected->tag}},
        json);
    return 0;
  } catch (const std::exception& error) {
    MaintenanceOutput({{"ok", false}, {"error", error.what()}}, json);
    return 1;
  }
}
} // namespace mod_updates::windows

extern "C" __declspec(dllexport) void CALLBACK STFCModMaintenanceV1W(HWND, HINSTANCE, LPWSTR command, int)
{
  try {
    ExitProcess(mod_updates::windows::RunMaintenanceCommand(command ? command : L""));
  } catch (const std::exception& error) {
    MessageBoxW(nullptr, mod_updates::windows::MaintenanceWide(error.what()).c_str(), L"STFC Mod maintenance",
                MB_OK | MB_ICONWARNING);
    ExitProcess(1);
  }
}
#endif
