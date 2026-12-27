#ifdef __APPLE__
#include "settings/audio_file_picker.h"
#include "settings/folder_picker.h"
#include "settings/image_file_picker.h"
#import <AppKit/AppKit.h>
#import <dispatch/dispatch.h>
#include <memory>

namespace
{
enum class PickerKind { Audio, Image, Folder };

std::future<std::string> OpenFilePicker(PickerKind kind)
{
  auto result = std::make_shared<std::promise<std::string>>();
  auto future = result->get_future();
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      NSOpenPanel* panel = [NSOpenPanel openPanel];
      const bool folder = kind == PickerKind::Folder;
      [panel setCanChooseFiles:!folder];
      [panel setCanChooseDirectories:folder];
      [panel setAllowsMultipleSelection:NO];
      if (folder) {
        [panel setTitle:@"Choose a private export folder"];
        [panel setCanCreateDirectories:YES];
      } else {
        const bool image = kind == PickerKind::Image;
        [panel setTitle:image ? @"Choose a loading image" : @"Choose an alert sound"];
        [panel setAllowedFileTypes:image ? @[@"png", @"jpg", @"jpeg"] : @[@"wav", @"mp3"]];
      }
      [panel beginWithCompletionHandler:^(NSModalResponse response) {
        const char* path = response == NSModalResponseOK ? [[[panel URL] path] UTF8String] : nullptr;
        result->set_value(path ? std::string(path) : std::string{});
      }];
    }
  });
  return future;
}
} // namespace
std::future<std::string> OpenAudioFilePicker() { return OpenFilePicker(PickerKind::Audio); }
std::future<std::string> OpenImageFilePicker() { return OpenFilePicker(PickerKind::Image); }
std::future<std::string> OpenExportFolderPicker()
{ return OpenFilePicker(PickerKind::Folder); }
#endif
