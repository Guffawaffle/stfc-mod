#ifdef __APPLE__
#include "claim_file_picker.h"
#include "settings/audio_file_picker.h"
#include "settings/image_file_picker.h"
#import <AppKit/AppKit.h>
#import <dispatch/dispatch.h>
#include <memory>

namespace
{
enum class Picker { Audio, Image, List, Folder };
std::future<std::string> OpenFilePicker(Picker kind)
{
  auto result = std::make_shared<std::promise<std::string>>();
  auto future = result->get_future();
  dispatch_async(dispatch_get_main_queue(), ^{
    @autoreleasepool {
      NSOpenPanel* panel = [NSOpenPanel openPanel];
      const bool folder = kind == Picker::Folder;
      [panel setTitle:folder ? @"Export Claim Guard list to folder"
                     : kind == Picker::List ? @"Import a Claim Guard list"
                     : kind == Picker::Image ? @"Choose a loading image" : @"Choose an alert sound"];
      [panel setCanChooseFiles:!folder];
      [panel setCanChooseDirectories:folder];
      [panel setAllowsMultipleSelection:NO];
      if (!folder)
        [panel setAllowedFileTypes:kind == Picker::List ? @[@"snapshot"]
                                   : kind == Picker::Image ? @[@"png", @"jpg", @"jpeg"] : @[@"wav", @"mp3"]];
      [panel beginWithCompletionHandler:^(NSModalResponse response) {
        const char* path = response == NSModalResponseOK ? [[[panel URL] path] UTF8String] : nullptr;
        result->set_value(path ? std::string(path) : std::string{});
      }];
    }
  });
  return future;
}
} // namespace
std::future<std::string> OpenAudioFilePicker() { return OpenFilePicker(Picker::Audio); }
std::future<std::string> OpenImageFilePicker() { return OpenFilePicker(Picker::Image); }
std::future<std::string> OpenClaimPicker(ClaimPicker mode)
{ return OpenFilePicker(mode == ClaimPicker::ExportFolder ? Picker::Folder : Picker::List); }
#endif
