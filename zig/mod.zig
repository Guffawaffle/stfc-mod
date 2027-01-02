//! First-party code: the IL2CPP and Unity libraries, the mod, its platform entry points, and the macOS loader.
const std = @import("std");
const compat = @import("compat.zig");
const Ctx = @import("ctx.zig").Ctx;
const Lib = @import("ctx.zig").Lib;
const Options = @import("ctx.zig").Options;
const OptimizeMode = @import("ctx.zig").OptimizeMode;
const macos_min = @import("ctx.zig").macos_min;
const globFiles = @import("ctx.zig").globFiles;
const hostTool = @import("ctx.zig").hostTool;
const deps = @import("deps.zig");

/// Runtime bindings: metadata lookup, typed calls, strings, GC handles and detours. Also exposes Unity's
/// libil2cpp headers.
pub fn il2cpp(ctx: *const Ctx, spud: Lib) Lib {
    const b = ctx.b;
    var lib: Lib = .{
        .dependencies = ctx.libs(&.{spud}),
        .include_dirs = ctx.dirs(&.{ b.path("src/libs/il2cpp/include"), b.path("third_party/libil2cpp") }),
        // il2cpp/api.h asks the linker for GameAssembly.lib on Windows.
        .lib_dirs = if (ctx.isWindows()) ctx.dirs(&.{b.path("src/libs/il2cpp")}) else &.{},
    };
    const module = ctx.createModule(true);
    lib.includeInto(module);
    // hook.h builds on SPUD's detours.
    spud.includeInto(module);
    module.addCSourceFiles(.{
        .root = b.path("src/libs/il2cpp"),
        .files = &.{ "src/api.cc", "src/hook.cc", "src/il2cpp.cc" },
        .flags = ctx.cxxFlags("c++23", &.{}),
    });
    const artifact = ctx.staticLib("il2cpp", module);
    b.step("il2cpp", "Build the IL2CPP integration static library").dependOn(&b.addInstallArtifact(artifact, .{}).step);
    lib.artifact = artifact;
    return lib;
}

/// Unity engine bindings over il2cpp: core types, UI, input and instance tracking. Knows nothing about the game.
pub fn unity(ctx: *const Ctx, runtime: Lib, spud: Lib) Lib {
    const b = ctx.b;
    var lib: Lib = .{
        .include_dirs = ctx.dirs(&.{b.path("src/libs/unity/include")}),
        .system_libs = if (ctx.isWindows()) &.{"user32"} else &.{},
    };
    const module = ctx.createModule(true);
    lib.includeInto(module);
    runtime.includeInto(module);
    spud.includeInto(module);
    module.addCSourceFiles(.{
        .root = b.path("src/libs/unity"),
        .files = &.{ "src/input.cc", "src/tracker.cc" },
        .flags = ctx.cxxFlags("c++23", &.{}),
    });
    const artifact = ctx.staticLib("unity", module);
    b.step("unity", "Build the Unity bindings static library").dependOn(&b.addInstallArtifact(artifact, .{}).step);
    lib.artifact = artifact;
    return lib;
}

/// The `mods` static library and the binary the game loads: version.dll on Windows, the injected dylib and its
/// loader on macOS. `libs` is everything the mod compiles against.
pub fn add(ctx: *const Ctx, libs: []const Lib, development_package: bool) void {
    const b = ctx.b;
    const flags = ctx.cxxFlags("c++23", &.{
        "-fms-extensions",
        "-Wno-invalid-offsetof",
        "-Wno-deprecated-literal-operator",
        "-Wno-unused-command-line-argument",
    });

    // The mod compiles against dependency headers only. Libraries link at the final binary, so the mod's
    // translation units compile alongside its dependencies instead of after them.
    const module = ctx.createModule(true);
    module.addIncludePath(b.path("src/mod"));
    module.addCMacro("STFC_PROFILES_SOURCE_REVISION", b.fmt("\"{s}\"", .{@import("profiles.zig").revision}));
    module.addCMacro("STFC_DEVELOPMENT_PACKAGE", if (development_package) "1" else "0");
    if (ctx.options.update_channel_selection) module.addCMacro("STFC_UPDATE_CHANNEL_SELECTION", "1");
    if (ctx.options.moddbg) module.addCMacro("_MODDBG", "1");
    // As in PLAY's image producer, an explicit embedded image overrides the
    // original-background build preference; runtime image selection is separate.
    if (ctx.options.use_original_bg and ctx.options.bg_image.len == 0) module.addCMacro("_USE_ORIGINAL_BG", "1");
    for (libs) |lib| lib.includeInto(module);
    embedImages(ctx, module);
    addModSources(ctx, module, flags);
    const mods = ctx.staticLib("mods", module);
    const mods_step = b.step("mods", "Build the core mod static library");
    mods_step.dependOn(&b.addInstallArtifact(mods, .{}).step);
    for (libs) |lib| lib.addBuildDependencies(mods_step);

    const entry = ctx.createModule(true);
    entry.addIncludePath(b.path("src/mod"));
    entry.linkLibrary(mods);
    for (libs) |lib| lib.linkInto(entry);
    const entry_root = b.path(if (ctx.isWindows()) "src/platform/windows" else "src/platform/macos/dylib");
    entry.addCSourceFiles(.{
        .root = entry_root,
        .files = globFiles(b, entry_root, "", &.{".cc"}, &.{}),
        .flags = flags,
    });
    const library = b.addLibrary(.{
        .name = if (ctx.isWindows()) "version" else "stfc-community-mod",
        .linkage = .dynamic,
        .root_module = entry,
    });
    ctx.applyCompile(library);
    if (ctx.isWindows()) {
        // version.dll proxies the system DLL: the .def forwards its exports, the .rc carries the build identity.
        library.win32_module_definition = b.path(if (ctx.options.profiles)
            "src/platform/windows/profiles-version.def"
        else
            "src/platform/windows/version.def");
        const rc_flags = addBuildIdentity(ctx, entry, development_package);
        entry.addIncludePath(b.path("src/platform/windows"));
        entry.addWin32ResourceFile(.{
            .file = b.path("src/platform/windows/version.rc"),
            .flags = rc_flags,
            .include_paths = &.{ b.path("src/mod"), b.path("src/platform/windows"), b.path("assets/launcher-icons") },
        });
        inline for (.{ "shell32", "user32", "ole32", "oleaut32", "uuid", "gdi32" }) |lib| entry.linkSystemLibrary(lib, .{});
    }
    b.installArtifact(library);
    if (ctx.isMacos()) addLoader(ctx, flags);
}

fn addModSources(ctx: *const Ctx, module: *std.Build.Module, flags: []const []const u8) void {
    const b = ctx.b;
    const root = b.path("src/mod");
    if (ctx.isMacos() and ctx.optimize == OptimizeMode.ReleaseFast) {
        // Release builds on macOS spend most of their time parsing game headers. Batches of four features share
        // that work; the heavy sync units stay separate so they keep compiling in parallel.
        //
        // A batch is one translation unit, so names in the anonymous namespaces of its four files must not clash.
        // Batches follow file order: adding, renaming or merging a feature regroups them. This configuration is
        // the only one that catches a clash, so check feature changes with a macOS ReleaseFast build.
        ctx.addCxxBatches(module, "features", root, globFiles(b, root, "features", &.{".cc"}, &.{}), flags);
        const rest = globFiles(b, root, "", &.{".cc"}, &.{"features/"});
        module.addCSourceFiles(.{ .root = root, .files = rest, .flags = flags });
    } else {
        module.addCSourceFiles(.{ .root = root, .files = globFiles(b, root, "", &.{".cc"}, &.{}), .flags = flags });
    }

    if (ctx.isMacos()) {
        module.addCSourceFiles(.{ .root = root, .files = globFiles(b, root, "", &.{".mm"}, &.{}), .flags = flags });
        module.linkFramework("Cocoa", .{});
        module.linkFramework("UserNotifications", .{});
    } else if (ctx.isWindows()) {
        inline for (.{ "winmm", "rpcrt4", "runtimeobject", "mfuuid", "shlwapi", "ole32", "crypt32", "bcrypt", "wintrust", "version" }) |lib| module.linkSystemLibrary(lib, .{});
    }
}

/// Define the build identity as C++ string macros and as version resource defines. Returns the resource flags.
fn addBuildIdentity(ctx: *const Ctx, module: *std.Build.Module, development_package: bool) []const []const u8 {
    const b = ctx.b;
    var defines: [5][2][]const u8 = undefined;
    // Each value comes from -D<option>, then the environment, then the default.
    inline for (.{
        .{ "stfc_source_state_id", "STFC_SOURCE_STATE_ID", "unknown" },
        .{ "stfc_base_commit", "STFC_BASE_COMMIT", "unknown" },
        .{ "stfc_build_invocation_id", "STFC_BUILD_INVOCATION_ID", "zig-direct" },
        .{ "stfc_build_channel", "STFC_BUILD_CHANNEL", "local" },
    }, 0..) |field, i| {
        const option, const env, const default = field;
        const value = b.option([]const u8, option, "Build identity value") orelse
            compat.getEnv(b, env) orelse default;
        // Values land inside C and RC string literals; keep them to characters that need no escaping.
        if (value.len == 0 or value.len > 160) std.debug.panic("{s} must contain 1–160 characters", .{option});
        for (value) |char| if (!std.ascii.isAlphanumeric(char) and std.mem.indexOfScalar(u8, "._:+/-", char) == null)
            std.debug.panic("{s} contains unsupported identity characters", .{option});
        defines[i] = .{ env, value };
    }
    const mode = if (ctx.options.moddbg) "releasedbg" else if (ctx.isDebug()) "debug" else "release";
    defines[4] = .{ "STFC_BUILD_MODE", mode };

    var rc_flags: std.ArrayList([]const u8) = .empty;
    const dev_tag = b.option([]const u8, "stfc_development_tag", "Exact selected DEV package tag") orelse "";
    if (dev_tag.len > 0) {
        if (!development_package) @panic("a DEV tag requires the explicitly selected AAI development package");
        const header = compat.readFile(b, b.path("src/mod/version.h"), .limited(64 * 1024));
        var values: [5][]const u8 = undefined;
        inline for (.{ "VERSION_MAJOR", "VERSION_MINOR", "VERSION_REVISION", "VERSION_PATCH", "VERSION_FORK_REVISION" }, 0..) |key, i| {
            const offset = std.mem.indexOf(u8, header, key) orelse @panic("missing version component");
            const rest = std.mem.trimStart(u8, header[offset + key.len ..], " \t");
            values[i] = rest[0 .. std.mem.indexOfAny(u8, rest, " \t\r\n") orelse rest.len];
        }
        if (std.mem.eql(u8, values[4], "0")) {
            const major = std.fmt.parseInt(u32, values[0], 10) catch @panic("invalid version major");
            if (major < 2 or !std.mem.eql(u8, values[3], "0"))
                @panic("independent DEV versions require major >= 2 and a zero fourth component");
        }
        const prefix = if (std.mem.eql(u8, values[4], "0"))
            b.fmt("v{s}.{s}.{s}-dev.", .{ values[0], values[1], values[2] })
        else
            b.fmt("v{s}.{s}.{s}.{s}-guffa.{s}-dev.", .{ values[0], values[1], values[2], values[3], values[4] });
        if (!std.mem.startsWith(u8, dev_tag, prefix))
            std.debug.panic("DEV tag {s} differs from compiled prefix {s}", .{ dev_tag, prefix });
        const sequence = dev_tag[prefix.len..];
        if (sequence.len == 0 or sequence[0] == '0') @panic("DEV sequence must be canonical and positive");
        _ = std.fmt.parseInt(u32, sequence, 10) catch @panic("invalid DEV sequence");
        for (sequence) |character| if (!std.ascii.isDigit(character)) @panic("invalid DEV sequence");
        for ([_][2][]const u8{ .{ "STFC_DEVELOPMENT_TAG", dev_tag }, .{ "STFC_DEVELOPMENT_VERSION", dev_tag[1..] } }) |define| {
            module.addCMacro(define[0], b.fmt("\"{s}\"", .{define[1]}));
            rc_flags.appendSlice(b.allocator, &.{ "/D", b.fmt("{s}=\"{s}\"", .{ define[0], define[1] }) }) catch @panic("OOM");
        }
    }
    for (defines) |define| {
        const name, const value = define;
        const quoted = b.fmt("\"{s}\"", .{value});
        module.addCMacro(name, quoted);
        rc_flags.appendSlice(b.allocator, &.{ "/D", b.fmt("{s}={s}", .{ name, quoted }) }) catch @panic("OOM");
    }
    return rc_flags.items;
}

/// Generate one header per image, holding the PNG bytes the mod draws at run time.
pub fn embedImages(ctx: *const Ctx, module: *std.Build.Module) void {
    const b = ctx.b;
    const images = b.addWriteFiles();
    // Header, symbol, and source image. Built-in images resolve from the repository, so the build runs from any
    // directory; a custom -Dbg_image stays relative to where the user ran it.
    const custom_bg = ctx.options.bg_image;
    const bg_image: std.Build.LazyPath =
        if (custom_bg.len == 0) b.path("assets/loadingscreen.png") else .{ .cwd_relative = custom_bg };
    const Image = struct { []const u8, []const u8, std.Build.LazyPath };
    const table = [_]Image{
        .{ "embedded_loading_image.h", "g_embeddedLoadingImage", bg_image },
        .{ "embedded_cc_logo_image.h", "g_embeddedCCLogoImage", b.path("assets/launcher-icons/masterwaffle-badge.png") },
        .{ "embedded_reset_image.h", "g_embeddedResetImage", b.path("assets/reset-icon.png") },
        .{ "embedded_clear_crew.h", "g_embeddedClearCrew", b.path("assets/icons/clear-crew.png") },
        .{ "embedded_starbase_icon.h", "g_embeddedStarbaseIcon", b.path("assets/icons/alliance-starbase.png") },
        .{ "embedded_diplomacy_markers.h", "g_embeddedDiplomacyMarkers", b.path("assets/icons/diplomacy-markers.png") },
        .{ "embedded_mj_hat.h", "g_embeddedMjHat", b.path("assets/icons/mj-hat.png") },
        .{ "embedded_station_housing.h", "g_embeddedStationHousing", b.path("assets/data/station_housing.json") },
        .{ "embedded_starbase_systems.h", "g_embeddedStarbaseSystems", b.path("assets/data/starbase_systems.json") },
    };
    for (table) |entry| {
        const header, const symbol, const path = entry;
        const data = compat.readFile(b, path, .limited(64 * 1024 * 1024));
        var out: std.Io.Writer.Allocating = .init(b.allocator);
        // Adjacent string literals of \x escapes. An initializer list of one expression per byte costs Clang far
        // more time and memory. The literal adds a null byte, so _SIZE carries the real length.
        out.writer.print("#pragma once\n#include <cstddef>\nstatic const unsigned char {s}[] =\n", .{symbol}) catch
            @panic("OOM");
        const hex = "0123456789abcdef";
        var offset: usize = 0;
        while (offset < data.len) {
            const chunk = data[offset..@min(offset + 64, data.len)];
            var escaped: [64 * 4]u8 = undefined;
            for (chunk, 0..) |byte, i| escaped[i * 4 ..][0..4].* = .{ '\\', 'x', hex[byte >> 4], hex[byte & 15] };
            out.writer.print("\"{s}\"\n", .{escaped[0 .. chunk.len * 4]}) catch @panic("OOM");
            offset += chunk.len;
        }
        if (data.len == 0) out.writer.writeAll("\"\"\n") catch @panic("OOM");
        out.writer.print(";\nstatic const size_t {s}_SIZE = {d};\n", .{ symbol, data.len }) catch @panic("OOM");
        _ = images.add(header, out.written());
    }
    module.addIncludePath(images.getDirectory());
}

/// The macOS loader executable, which launches the game with the dylib injected.
fn addLoader(ctx: *const Ctx, flags: []const []const u8) void {
    const b = ctx.b;
    const root = b.path("src/platform/macos/loader");
    const module = ctx.createModule(true);
    deps.inifileCpp(ctx).linkInto(module);
    module.addCSourceFiles(.{
        .root = root,
        .files = globFiles(b, root, "", &.{ ".cc", ".mm" }, &.{}),
        .flags = flags,
    });
    module.linkFramework("Foundation", .{});
    b.installArtifact(ctx.executable("stfc-community-mod-loader", module));
}

/// `macos-universal`: run this build for both macOS architectures and lipo the dylib and loader together.
/// Each architecture is a child `zig build` because one graph resolves a single -Dtarget.
pub fn addUniversal(b: *std.Build, optimize: std.builtin.OptimizeMode, options: Options, aai_options: anytype) void {
    const step = b.step("macos-universal", "Build and merge ARM64 and Intel macOS dylib and loader");
    const lipo = hostTool(b, "lipo", "zig/tools/lipo.zig", .ReleaseSafe);
    var prefixes: [2]std.Build.LazyPath = undefined;
    inline for (.{ "aarch64", "x86_64" }, 0..) |arch, i| {
        const child = b.addSystemCommand(&.{
            b.graph.zig_exe,
            "build",
            "-Dtarget=" ++ arch ++ "-macos." ++ macos_min,
            b.fmt("-Doptimize={s}", .{@tagName(optimize)}),
            b.fmt("-Dlto={}", .{options.lto orelse false}),
            b.fmt("-Dmoddbg={}", .{options.moddbg}),
            b.fmt("-Duse_original_bg={}", .{options.use_original_bg}),
        });
        child.addArg(b.fmt("-Dprofiles={}", .{options.profiles}));
        child.addArg(b.fmt("-Dupdate-channel-selection={}", .{options.update_channel_selection}));
        if (options.bg_image.len != 0) child.addArg(b.fmt("-Dbg_image={s}", .{options.bg_image}));
        if (options.macos_sdk) |sdk| child.addArg(b.fmt("-Dmacos-sdk={s}", .{sdk}));
        if (aai_options.host) {
            child.addArg("-Daai-host=true");
            if (aai_options.source) |source| child.addArg(b.fmt("-Daai-source={s}", .{source}));
            child.addArg(b.fmt("-Daai-ui-lab={}", .{aai_options.ui_lab}));
            child.addArg(b.fmt("-Daai-allow-dirty={}", .{aai_options.allow_dirty}));
        }
        child.addArg("--prefix");
        prefixes[i] = child.addOutputDirectoryArg(arch);
        child.setCwd(b.path(""));
        // The child reads sources Zig cannot track from here, so it must run every time.
        child.has_side_effects = true;
    }
    inline for (.{ "lib/libstfc-community-mod.dylib", "bin/stfc-community-mod-loader" }) |binary| {
        const merge = b.addRunArtifact(lipo);
        merge.addFileArg(prefixes[0].path(b, binary));
        merge.addFileArg(prefixes[1].path(b, binary));
        const merged = merge.addOutputFileArg(std.fs.path.basename(binary));
        step.dependOn(&b.addInstallFile(merged, binary).step);
    }
    if (options.profiles) {
        const merge = b.addRunArtifact(lipo);
        merge.addFileArg(prefixes[0].path(b, "bin/stfc-profiles"));
        merge.addFileArg(prefixes[1].path(b, "bin/stfc-profiles"));
        const merged = merge.addOutputFileArg("stfc-profiles");
        step.dependOn(&b.addInstallFile(merged, "bin/stfc-profiles").step);
        step.dependOn(&b.addInstallFile(merged, "lib/stfc-profiles").step);
        inline for (.{ "source.txt", "LICENSE" }) |name|
            step.dependOn(&b.addInstallFile(prefixes[0].path(b, "share/stfc-profiles/" ++ name), "share/stfc-profiles/" ++ name).step);
    }
}
