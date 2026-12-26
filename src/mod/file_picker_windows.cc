#if _WIN32
#include "background_task.h"
#include "settings/audio_file_picker.h"
#include "settings/folder_picker.h"
#include "settings/image_file_picker.h"
#include <Windows.h>
#include <filesystem>
#include <shobjidl.h>
#include <stdexcept>
#include <wrl/client.h>

namespace
{
enum class PickerKind { Audio, Image, Folder };

std::future<std::string> OpenFilePicker(PickerKind kind)
{
  return mod_tasks::RunBackground([kind]() -> std::string {
    struct Apartment {
      HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
      ~Apartment()
      {
        if (SUCCEEDED(result))
          CoUninitialize();
      }
    } apartment;
    auto check = [](HRESULT result) {
      if (FAILED(result))
        throw std::runtime_error("Cannot open the file picker");
    };
    check(apartment.result);
    Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
    check(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
    DWORD options = 0;
    check(dialog->GetOptions(&options));
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    if (kind == PickerKind::Folder) {
      check(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_DONTADDTORECENT));
      check(dialog->SetTitle(L"Choose a private export folder"));
    } else {
      check(dialog->SetOptions(options | FOS_FILEMUSTEXIST));
      const bool              image  = kind == PickerKind::Image;
      const COMDLG_FILTERSPEC filter = image
                                           ? COMDLG_FILTERSPEC{L"Images (*.png; *.jpg; *.jpeg)", L"*.png;*.jpg;*.jpeg"}
                                           : COMDLG_FILTERSPEC{L"Audio files (*.wav; *.mp3)", L"*.wav;*.mp3"};
      check(dialog->SetFileTypes(1, &filter));
      check(dialog->SetTitle(image ? L"Choose a loading image" : L"Choose an alert sound"));
    }
    // Unowned: a modal dialog owned by the Unity window would disable game input.
    const auto result = dialog->Show(nullptr);
    if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
      return {};
    check(result);
    Microsoft::WRL::ComPtr<IShellItem> item;
    check(dialog->GetResult(&item));
    PWSTR raw = nullptr;
    check(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
    struct PathMemory {
      PWSTR value;
      ~PathMemory()
      { CoTaskMemFree(value); }
    } memory{raw};
    const auto utf8 = std::filesystem::path(raw).u8string();
    return std::string(reinterpret_cast<const char*>(utf8.data()), utf8.size());
  });
}
} // namespace
std::future<std::string> OpenAudioFilePicker()
{ return OpenFilePicker(PickerKind::Audio); }
std::future<std::string> OpenImageFilePicker()
{ return OpenFilePicker(PickerKind::Image); }
std::future<std::string> OpenExportFolderPicker()
{ return OpenFilePicker(PickerKind::Folder); }
#endif
