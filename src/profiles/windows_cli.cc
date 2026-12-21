// Keep the pinned Profiles CLI unchanged on native Windows.
#include "../mod/wine_compat.h"

#include <cstdio>
#include <string_view>

int ProfilesMain(int argc, wchar_t** argv);

int wmain(int argc, wchar_t** argv)
{
  if (!wine_compat::Detected())
    return ProfilesMain(argc, argv);

  for (int i = 1; i < argc; ++i) {
    if (std::wstring_view(argv[i]) == L"--json") {
      std::puts(
          R"({"apiVersion":2,"ok":false,"error":{"code":"unsupported_platform","message":"STFC Profiles is disabled under Wine."}})");
      return 1;
    }
  }
  std::fputs("STFC Profiles is disabled under Wine. Start the game normally.\n", stderr);
  return 1;
}
