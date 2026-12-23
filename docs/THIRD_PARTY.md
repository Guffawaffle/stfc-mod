# Third-party dependencies

`build.zig.zon` pins fetched libraries by immutable URL and Zig content hash.
Zig fetches a `protoc` executable only for the build host.
Preserve upstream licenses and notices when distributing source or binaries.

## Downstream build products

The explicitly enabled products in `zig/aai.zig` and
`zig/shared_toml.zig` do not enter the default mod's
link, install or feature graph. The original foundation qualification limits are in
[the M1 checkpoint](migration/M1-FOUNDATION.md).

AAI source is GPL-3.0 at `e12d0a615b5e0f8fafb5d859dc6c2931858e806b`.
Its native archive additionally uses lazy, content-pinned simdutf 8.2.0
(Apache-2.0 or MIT; retain `LICENSE-APACHE` and `LICENSE-MIT`). No simdutf
vendor source is modified. The standalone TOML producer retains the owning
repository's license and its component third-party notices.

Profiles is bundled by default. Its GPL-3.0 source revision is recorded in
`zig/profiles.zig` and pinned by immutable URL and Zig content hash in `build.zig.zon`.
It links the downstream isolation adapter into the existing bootstrap and installs the matching CLI.
The Mac launcher links a separate catalog/C API archive against the SDK's libc++ headers.
The Profiles standalone bootstrap and vendored SPUD are not built.

Windows also uses static libarchive 3.8.9, XZ/liblzma 5.8.3 and the mod's pinned zlib 1.3.2.
The Windows producer requires native Windows with XMake 3.0.8 and Visual Studio, the Profiles-owned libarchive recipe,
and XMake recipes pinned at `fc22e7373c18d9920f54c6b93c19c2dd91fa0b1f`.
It retains the static MSVC runtime and disables OpenSSL and unused archive dependencies.
The source-pinned libarchive and XZ notices are copied to `share/stfc-profiles/notices/windows`,
including libarchive's BSD-2-Clause/component notices and XZ's 0BSD/component licenses.
The Mac Profiles core does not compile the Windows archive updater.

## Fetched libraries

| Dependency | Pin | License or notices | Purpose |
| --- | --- | --- | --- |
| [spdlog](https://github.com/gabime/spdlog) | 1.17.0 | MIT, bundled fmt notices | Logging |
| [toml++](https://github.com/marzer/tomlplusplus) | 3.4.0 | MIT | Settings |
| [JSON for Modern C++](https://github.com/nlohmann/json) | 3.12.0 | MIT | Sync |
| [protobuf](https://github.com/protocolbuffers/protobuf) | 35.1 | BSD-3-Clause | Lite runtime and host `protoc` |
| Bundled utf8_range | Protobuf 35.1 archive | MIT | UTF-8 validation |
| [Abseil](https://github.com/abseil/abseil-cpp) | 20250512.1 | Apache-2.0 | Protobuf runtime |
| [CPR](https://github.com/libcpr/cpr) | 1.14.2 | MIT | HTTP client |
| [curl](https://github.com/curl/curl) | 8.21.0 | curl license | Windows HTTPS with Schannel; macOS uses Apple's system libcurl |
| [zlib](https://github.com/madler/zlib) | 1.3.2 | Zlib | HTTP decompression |
| [Zydis](https://github.com/zyantific/zydis) | 4.1.0 | MIT | SPUD x86 disassembly |
| [Zycore](https://github.com/zyantific/zycore-c) | 1.5.0 | MIT | Zydis |
| [Capstone](https://github.com/capstone-engine/capstone) | 6.0.0-Alpha5 | BSD-3-Clause and component notices | SPUD ARM64 disassembly, on ARM64 builds only |
| [inifile-cpp](https://github.com/Rookfighter/inifile-cpp) | 7e49789411beba98ca2c98940c40f7ca7e4b23b5 | MIT | macOS loader |
| [librsync](https://github.com/librsync/librsync) | 2.3.4 | LGPL-2.1-or-later | Launcher delta patches |

## Vendored sources

| Directory | Source and changes |
| --- | --- |
| `third_party/spud` | SPUD at `e4d0c78be89ef2587af33dd634ae5e8071935be7`, with ARM64 trampoline returns through `x0` or `x8` when captured instructions prove an overwrite before use, optional transaction failure details captured before rollback, and a Windows startup optimization. Each feature installation transaction reads the game's thread IDs from a fresh [system process query](https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntquerysysteminformation) and falls back to Toolhelp if unavailable or invalid. MIT `LICENSE`. |
| `third_party/libil2cpp` | Unity IL2CPP SDK headers. Two sparsehash includes use its public include path. Individual Unity notices are retained. |
| `third_party/sparsehash/include/sparsehash` | Header snapshot with BSD-3-Clause notices. |
| `third_party/stfc_toml` | GPL-3.0 shared TOML preparation engine from downstream `45d1deaffddc3706e5c8232cf746ca46ef67be91`, with a local finite-scalar float formatter change that emits shortest lossless double tokens. `SOURCE.json` records original paths, blobs and hashes plus the local patch identity. Only the inline engine header enters the mod and uses its existing compiled toml++ provider. Original C ABI source/header and the complete fixture are isolated under `test_support`; they do not add native C exports or another parser to the product. Original MIT dependency notices are retained. |

SPUD uses its C++ sources only. Clang reads the hook context register inline, so the MSVC-only MASM helper is not assembled.
The build consumes IL2CPP headers only.

The macOS launcher extracts 7z updates with Apple's `/usr/bin/tar`, which uses the system libarchive.

## Generated files and SDKs

The protobuf C++ build selects the sync message roots and their transitive field types from the complete schemas.
It copies retained message descriptors verbatim, including field numbers and options.
The Abseil source manifest covers protobuf-lite's linked symbols on supported platforms, including each platform's waiter implementation.
Recheck Windows, ARM64 macOS, Intel macOS, and native test links when updating these pins.
Logging and HTTP sources compile in compatible batches to share header parsing. Abseil and protobuf-lite also use batches on macOS.
Their upstream source files are unchanged.

macOS links Apple's system libcurl and uses its SDK headers. Its curl and TLS versions follow macOS updates rather than `build.zig.zon`.
Windows compiles the pinned curl sources with Schannel. Neither platform builds OpenSSL.
Librsync uses a checked-in configuration header.
Normal builds need no Perl, CMake, or MASM.

`zig/toolchains.zon` pins the Windows SDK archive separately. Its temporary URL is not committed.
The macOS SDK pin is empty until an archive is supplied.
See [SDK provisioning](../CONTRIBUTING.md#provision-sdks) for archive formats and host requirements.
