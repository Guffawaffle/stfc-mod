//! Native test fixtures. They link the same libraries as the shipped mod, and run without the game.
const std = @import("std");
const builtin = @import("builtin");
const compat = @import("compat.zig");
const Ctx = @import("ctx.zig").Ctx;
const Lib = @import("ctx.zig").Lib;
const deps = @import("deps.zig");

/// The libraries the fixtures link. They are the production artifacts, built at -Doptimize.
pub const Libs = struct {
    il2cpp: Lib,
    spdlog: Lib,
    spud: Lib,
    proto: Lib,
    proto_runtime: Lib,
    toml: Lib,
    toml_editor: Lib,
    cpr: ?Lib = null,
    curl: ?Lib = null,
};

pub const Steps = struct {
    build_tests: *std.Build.Step,
    test_sync: *std.Build.Step,
    test_sync_upload: *std.Build.Step,
};

/// Register the fixture steps. Fixture code compiles at -Dtest-optimize, so a Debug fixture keeps its assertions
/// while sharing release libraries with the shipped build.
pub fn add(build_ctx: *const Ctx, libs: Libs) Steps {
    const ctx = build_ctx.withOptimize(build_ctx.options.test_optimize orelse build_ctx.optimize);
    const b = ctx.b;
    const build_tests = b.step("build-tests", "Compile the tests without running them");
    const test_il2cpp = b.step("test-il2cpp", "Build and run the IL2CPP boundary tests (native targets only)");
    const test_mod = b.step("test-mod", "Build and run the settings and shortcut tests (native targets only)");
    const test_settings_models = b.step("test-settings-models", "Run the preserved downstream play settings and owned callback fixtures");
    const test_sync = b.step("test-sync", "Run sync record and delivery regression tests without the game");
    const test_sync_upload = b.step("test-sync-upload", "Run the production uploader against a synthetic loopback listener");
    if (!ctx.isWindows() and !ctx.isMacos())
        test_sync_upload.dependOn(&b.addFail("The production CPR uploader fixture requires the Windows/macOS product dependency closure; pure sync fixtures remain portable").step);
    const test_launcher = b.step("test-launcher", "Run launcher delta and archive tests (Linux/macOS targets)");
    const test_spud = b.step("test-spud", "Run native SPUD regression tests");
    const flags = ctx.cxxFlags("c++23", &.{});
    const mod_flags = ctx.cxxFlags("c++23", &.{ "-Wno-deprecated-literal-operator", "-Wno-invalid-offsetof", "-Wno-deprecated-declarations" });

    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        if (ctx.options.update_channel_selection) module.addCMacro("STFC_UPDATE_CHANNEL_SELECTION", "1");
        deps.nlohmannJson(ctx).includeInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/release_index_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, "release-index-tests", module);
    }

    // Explicit local science check, outside the existing CI test aggregates.
    {
        const check = b.step("test-update-packages", "Run the signed-update metadata policy study");
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        deps.nlohmannJson(ctx).includeInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/release_package_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, check, check, "release-package-tests", module);
    }

    {
        const check = b.step("test-update-windows", "Run isolated Windows update verification and protocol checks");
        if (ctx.isWindows()) {
            const module = ctx.createModule(true);
            module.addIncludePath(b.path("src/mod"));
            module.addCMacro("STFC_PROFILES_SOURCE_REVISION", b.fmt("\"{s}\"", .{@import("profiles.zig").revision}));
            deps.nlohmannJson(ctx).includeInto(module);
            module.addCSourceFile(.{ .file = b.path("tests/mod_update_windows_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
            inline for (.{ "bcrypt", "crypt32", "wintrust", "version", "advapi32", "user32", "shell32", "ole32", "uuid", "gdi32" }) |lib| module.linkSystemLibrary(lib, .{});
            addFixture(ctx, check, check, "mod-update-windows-tests", module);
        } else {
            check.dependOn(&b.addFail("The native update fixture requires Windows").step);
        }
    }

    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/warp_click_intent_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, "warp-click-intent-tests", module);
    }

    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/audio_coalescing_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, "audio-coalescing-tests", module);
    }
    {
        const module = settingsModule(ctx, libs);
        module.addCMacro("NOTIFICATION_AUDIO_TEST", "1");
        module.addCSourceFiles(.{
            .files = &.{ "tests/audio_dispatch_test.cc", "src/mod/features/notification_audio.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        addFixture(ctx, build_tests, test_mod, "audio-dispatch-tests", module);
    }
    if (ctx.isWindows() or ctx.isMacos()) {
        const module = settingsModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{ "tests/notification_audio_files_test.cc", "src/mod/features/notification_audio.cc", "src/mod/features/notification_audio_files.cc", "src/mod/notification_audio_windows.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        if (ctx.isWindows()) inline for (.{ "winmm", "mfuuid", "shlwapi", "ole32" }) |lib| module.linkSystemLibrary(lib, .{});
        if (ctx.isMacos()) {
            module.addCSourceFile(.{ .file = b.path("src/mod/features/notification_audio_mac.mm"), .flags = flags });
            module.linkFramework("Cocoa", .{});
        }
        addFixture(ctx, build_tests, test_mod, "notification-audio-files-tests", module);
    }

    inline for (.{ "build_identity", "keyboard_layout_diagnostics", "officer_preset_handoff", "officer_sort_compare", "discovery_tow_policy", "native_text_entry", "mining_preview_poll" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, b.fmt("{s}-tests", .{fixture}), module);
    }

    inline for (.{ "image_file_setting", "image_path_validator", "file_picker_task" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        if (comptime std.mem.eql(u8, fixture, "image_file_setting"))
            run.addDirectoryArg(b.path(".zig-cache/image-file-setting-fixture"));
        test_settings_models.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }

    inline for (.{ "keyboard_layout", "keyboard_chord" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("src/libs/unity/include"));
        module.addIncludePath(b.path("src/libs/il2cpp/include"));
        module.addIncludePath(b.path("third_party/libil2cpp"));
        libs.il2cpp.includeInto(module);
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_tests.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        if (ctx.isWindows()) module.linkSystemLibrary("user32", .{});
        const exe = ctx.executable(b.fmt("{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_mod.dependOn(&b.addRunArtifact(exe).step);
    }
    {
        const module = settingsModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{ "tests/keyboard_shortcut_test.cc", "tests/keyboard_layout_no_host.cc", "src/mod/shortcuts.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        addFixture(ctx, build_tests, test_mod, "keyboard-shortcut-tests", module);
    }
    {
        const module = settingsModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{ "tests/shortcut_capture_guard_test.cc", "tests/keyboard_layout_no_host.cc", "src/mod/shortcuts.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        addFixture(ctx, build_tests, test_mod, "shortcut-capture-guard-tests", module);
    }

    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/fleet_opc_sample_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("fleet-opc-sample-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_mod.dependOn(&b.addRunArtifact(exe).step);
    }

    inline for (.{ "boolean_settings", "choice_setting", "slider_setting", "settings_maintenance", "settings_search", "settings_metadata", "page_catalog", "native_boolean_callback", "settings_row_quarantine", "settings_row_insertion", "settings_page_publication", "shortcut_editor" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("third_party/libil2cpp"));
        if (comptime std.mem.eql(u8, fixture, "settings_maintenance"))
            module.addCMacro("STFC_SETTINGS_TEXT_ENTRY_FIXTURE", "1");
        if (comptime std.mem.eql(u8, fixture, "shortcut_editor")) {
            module.addIncludePath(b.path("src/libs/unity/include"));
            libs.il2cpp.includeInto(module);
            libs.toml.includeInto(module);
        }
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = if (comptime std.mem.eql(u8, fixture, "shortcut_editor")) ctx.cxxFlags("c++23", &.{ "-Wno-invalid-offsetof", "-UNDEBUG" }) else ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_settings_models.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }

    const test_toml_editor = b.step("test-toml-editor", "Run the pinned preparation engine and preserving editor fixtures");
    const test_runtime_config = b.step("test-runtime-config", "Run pure runtime-setting writer and host lifecycle fixtures");
    const test_runtime_reload = b.step("test-runtime-reload", "Run pure pending-setting reload overlay fixtures");
    const test_mod_state = b.step("test-mod-state", "Run isolated mod-state transaction and writer fixtures");
    const test_basic_gameplay = b.step("test-basic-gameplay", "Run actual gameplay mutation helpers through the preserving file worker");
    const test_gameplay_presentation = b.step("test-gameplay-presentation", "Run pure gameplay presentation and lifecycle policies");
    const test_officer_preset_order = b.step("test-officer-preset-order", "Run canonical and presentation officer preset order policies");
    const test_hud_visibility = b.step("test-hud-visibility", "Run HUD baseline restoration and native refresh sequence policies");
    const test_toast_parameters = b.step("test-toast-parameters", "Run toast parameter source selection and formatting fixtures");
    const test_haven_visuals = b.step("test-haven-visuals", "Run Haven shared discovery, ownership and restoration fixtures");
    const test_planned_system_warp = b.step("test-planned-system-warp", "Run retained ordinary system warp qualification and action routing fixtures");
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/haven_visuals_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("haven-visuals-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_haven_visuals.dependOn(&run.step);
        test_gameplay_presentation.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/game_data_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("game-data-tests", module);
        const run = b.addRunArtifact(exe);
        b.step("test-game-data", "Run shared game data observation tests").dependOn(&run.step);
    }
    inline for (.{ "event_follow", "event_leaderboard", "event_refresh" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, b.fmt("{s}-tests", .{fixture}), module);
    }
    inline for (.{ "officer_preset_order", "hud_visibility", "toast_parameters", "planned_system_warp", "galaxy_policy", "galaxy_selection_pins", "galaxy_selection_policy" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("third_party/libil2cpp"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_gameplay_presentation.dependOn(&run.step);
        test_mod.dependOn(&run.step);
        if (comptime std.mem.eql(u8, fixture, "officer_preset_order")) test_officer_preset_order.dependOn(&run.step);
        if (comptime std.mem.eql(u8, fixture, "hud_visibility")) test_hud_visibility.dependOn(&run.step);
        if (comptime std.mem.eql(u8, fixture, "toast_parameters")) test_toast_parameters.dependOn(&run.step);
        if (comptime std.mem.eql(u8, fixture, "planned_system_warp")) test_planned_system_warp.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        deps.nlohmannJson(ctx).linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/galaxy_housing_data_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, "galaxy-housing-data-tests", module);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.toml_editor.linkInto(module);
        module.addCSourceFiles(.{
            .files = &.{ "tests/basic_gameplay_settings_test.cc", "src/mod/runtime_config_writer.cc", "src/mod/toml_editor.cc", "src/mod/config_save.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("basic-gameplay-settings-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_basic_gameplay.dependOn(&run.step);
        test_runtime_config.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    const test_ship_pins = b.step("test-ship-pins", "Run stable ship identity/order, pointer policy and receipt fixtures");
    const test_checked_ship_order = b.step("test-checked-ship-order", "Run checked native-order reconciliation policy fixtures");
    inline for (.{ "pinned_ship_order", "pin_receipt_flow", "pin_pointer_policy", "checked_ship_order" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        if (comptime std.mem.eql(u8, fixture, "pinned_ship_order") or std.mem.eql(u8, fixture, "pin_receipt_flow"))
            deps.nlohmannJson(ctx).linkInto(module);
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}_test.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_ship_pins.dependOn(&run.step);
        test_mod.dependOn(&run.step);
        if (comptime std.mem.eql(u8, fixture, "checked_ship_order")) test_checked_ship_order.dependOn(&run.step);
    }
    {
        // The unchanged full fixture combines engine and C ABI checks. Its C ABI
        // implementation/export macro is test-only, never a product dependency.
        const module = ctx.createModule(true);
        libs.toml_editor.linkInto(module);
        deps.nlohmannJson(ctx).linkInto(module);
        module.addIncludePath(b.path("third_party/stfc_toml/test_support/include"));
        module.addCMacro("STFC_TOML_BUILD", "1");
        module.addCSourceFiles(.{
            .files = &.{ "third_party/stfc_toml/test_support/editor_test.cc", "third_party/stfc_toml/test_support/native.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("shared-toml-core-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_toml_editor.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.toml_editor.linkInto(module);
        module.addCSourceFiles(.{
            .files = &.{ "tests/toml_editor_test.cc", "src/mod/toml_editor.cc", "src/mod/config_save.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("toml-editor-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_toml_editor.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.toml_editor.linkInto(module);
        // This fixture includes the writer TU under compile-time save/thread
        // seams. Do not link another writer or editor implementation into it.
        module.addCSourceFile(.{ .file = b.path("tests/runtime_config_writer_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("runtime-config-writer-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_runtime_config.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("tests"));
        libs.toml_editor.linkInto(module);
        // Includes the production adapter with fake hook/worker boundaries.
        // No native game binding, real settings path or worker owner is linked.
        module.addCSourceFile(.{ .file = b.path("tests/runtime_config_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("runtime-config-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_runtime_config.dependOn(&run.step);
        test_mod.dependOn(&run.step);
        if (ctx.isWindows()) {
            // The strict harness spawns only this disposable fixture executable;
            // its four force-close cases must self-exit within bounded deadlines.
            const force_close = b.addSystemCommand(&.{ "python", "-B" });
            force_close.addFileArg(b.path("scripts/test-runtime-force-close.py"));
            force_close.addArtifactArg(exe);
            force_close.has_side_effects = true;
            test_runtime_config.dependOn(&force_close.step);
            test_mod.dependOn(&force_close.step);
        }
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("tests"));
        libs.toml_editor.linkInto(module);
        module.addCSourceFiles(.{
            .files = &.{ "tests/settings_persistence_integration_test.cc", "src/mod/toml_editor.cc", "src/mod/config_save.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("settings-persistence-integration-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_runtime_config.dependOn(&run.step);
        test_settings_models.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.toml.linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/runtime_reload_test.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("runtime-reload-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_runtime_reload.dependOn(&run.step);
        test_runtime_config.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }
    inline for (.{ "transaction", "writer" }) |kind| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.spdlog.linkInto(module);
        deps.nlohmannJson(ctx).linkInto(module);
        // Transaction includes its real owner TU with a private fixture path;
        // writer is header-only. Neither target links a second state owner.
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/mod_state_{s}_test.cc", .{kind})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("mod-state-{s}-tests", .{kind}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_mod_state.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }

    // Checked startup document replacement, with test-only failure controls in
    // the failure TU and exclusively owned temporary filesystem state.
    const test_config_save = b.step("test-config-save", "Run isolated checked configuration-output fixtures");
    inline for (.{ false, true }) |failure| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.toml.linkInto(module);
        const save_flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"});
        module.addCSourceFile(.{
            .file = b.path(if (failure) "tests/config_save_failure_test.cc" else "tests/config_save_test.cc"),
            .flags = save_flags,
        });
        // The failure fixture includes the production TU under compile-time
        // write/close substitutions; do not compile a duplicate owner there.
        if (!failure) module.addCSourceFile(.{ .file = b.path("src/mod/config_save.cc"), .flags = save_flags });
        const exe = ctx.executable(if (failure) "config-save-failure-tests" else "config-save-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_config_save.dependOn(&run.step);
        test_mod.dependOn(&run.step);
    }

    inline for (.{ "profile_bootstrap", "profile_hook_targets" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("src/profiles"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}.cc", .{fixture})), .flags = flags });
        addFixture(ctx, build_tests, test_mod, b.fmt("{s}-tests", .{fixture}), module);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.spdlog.linkInto(module);
        module.addCMacro("STFC_PROFILES_HOST", "1");
        module.addCSourceFiles(.{ .files = &.{ "tests/profile_paths.cc", "src/mod/file.cc" }, .flags = flags });
        const exe = ctx.executable("profile-paths-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        inline for (.{ "ordinary", "custom-relative", "custom-absolute", "custom-directory", "custom-directory-absolute", "named", "unprepared" }) |mode| {
            const run = b.addRunArtifact(exe);
            run.addArg(mode);
            test_mod.dependOn(&run.step);
        }
        if (ctx.isMacos()) {
            const run = b.addRunArtifact(exe);
            run.addArg("mac-legacy-migration");
            test_mod.dependOn(&run.step);
        }
    }

    var mac_native_detour_target: ?std.Build.LazyPath = null;
    {
        const module = ctx.createModule(true);
        libs.il2cpp.includeInto(module);
        libs.spud.linkInto(module);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFiles(.{ .files = &.{ "tests/aai_detour_test.cc", "src/libs/il2cpp/src/hook.cc" }, .flags = flags });
        if (!ctx.isMacos()) module.addCSourceFile(.{ .file = b.path("tests/aai_detour_target.cc"), .flags = flags });
        const exe = ctx.executable("aai-detour-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        if (ctx.isMacos() and builtin.os.tag == .macos) {
            // The production fit check requires LC_FUNCTION_STARTS. Zig 0.16's
            // linker emits an empty table, so Apple ld owns only this test target.
            const target = b.addSystemCommand(&.{ "xcrun", "clang++", "-dynamiclib", "-std=c++23", "-O0", "-g" });
            target.addArgs(&.{ "-arch", if (ctx.isAarch64()) "arm64" else "x86_64" });
            target.addArgs(&.{ "-isysroot", ctx.sysroot.macos_sdk.?, "-mmacosx-version-min=" ++ @import("ctx.zig").macos_min });
            target.addArg("-Wl,-function_starts");
            const order = b.addWriteFiles().add("aai-detour-target.order", "_AaiDetourTarget\n_AaiDetourTargetEnd\n");
            target.addPrefixedFileArg("-Wl,-order_file,", order);
            target.addFileArg(b.path("tests/aai_detour_target.cc"));
            target.addArg("-o");
            const image = target.addOutputFileArg("libaai-detour-target.dylib");
            mac_native_detour_target = image;
            run.addFileArg(image);
            build_tests.dependOn(&b.addInstallFile(image, "lib/libaai-detour-target.dylib").step);
        }
        test_il2cpp.dependOn(&run.step);
        b.step("test-aai-detour", "Run the real native AAI host detour fixture").dependOn(&run.step);
    }

    // HookSet policy over SPUD's public generic installable-hook seam. Unsafe modes each need a fresh process:
    // the production native-state latch is monotonic and intentionally has no test reset API.
    {
        const module = ctx.createModule(true);
        libs.il2cpp.includeInto(module);
        libs.spud.linkInto(module);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFiles(.{ .files = &.{ "tests/hook_installation.cc", "src/libs/il2cpp/src/hook.cc" }, .flags = flags });
        const exe = ctx.executable("hook-installation-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_il2cpp.dependOn(&b.addRunArtifact(exe).step);
        inline for (.{ "rollback-failed", "install-throws", "mutation-then-error", "protection-failed", "detach-throws", "suspension-unavailable", "unknown-error" }) |mode| {
            const run = b.addRunArtifact(exe);
            run.addArg(mode);
            test_il2cpp.dependOn(&run.step);
        }
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/frame_callbacks.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_mod, "frame-callbacks-tests", module);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.il2cpp.includeInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/installation.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_mod, "installation-tests", module);
    }

    // The action queue decisions in src/mod, header-only.
    inline for (.{ "fleet_alert_arrival", "fleet_alert_opc", "incoming_attack_dedup" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/{s}.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        addFixture(ctx, build_tests, test_mod, b.fmt("{s}-tests", .{fixture}), module);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path("tests/action_queue.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_mod, "action-queue-tests", module);
    }

    // Opt-in local camera regressions. Keep this outside the existing CI/build-tests
    // aggregate; contributors can reproduce the focused checks with one command.
    const test_navigation = b.step("test-navigation", "Run local orbit and camera batching regressions");
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        libs.il2cpp.linkInto(module);
        if (ctx.options.use_original_bg and ctx.options.bg_image.len == 0) module.addCMacro("_USE_ORIGINAL_BG", "1");
        libs.spdlog.linkInto(module);
        libs.toml.includeInto(module);
        deps.nlohmannJson(ctx).includeInto(module);
        module.addIncludePath(b.path("src/libs/unity/include"));
        @import("mod.zig").embedImages(ctx, module);
        module.addCSourceFile(.{ .file = b.path("src/libs/unity/src/input.cc"), .flags = flags });
        if (ctx.isWindows()) inline for (.{ "runtimeobject", "ole32", "oleaut32", "user32" }) |lib| module.linkSystemLibrary(lib, .{});
        module.addCSourceFile(.{ .file = b.path("tests/system_orbit_test.cc"), .flags = ctx.cxxFlags("c++23", &.{ "-Wno-deprecated-literal-operator", "-Wno-invalid-constexpr", "-Wno-invalid-offsetof", "-Wno-deprecated-declarations", "-UNDEBUG" }) });
        const exe = ctx.executable("system_orbit-tests", module);
        test_navigation.dependOn(&b.addRunArtifact(exe).step);
    }

    // IL2CPP bindings and GC handles against a fake runtime API defined in each test file.
    {
        const module = ctx.createModule(true);
        libs.il2cpp.linkInto(module);
        // The fake API must precede consumers so the linker does not pull in production API storage.
        if (ctx.options.use_original_bg and ctx.options.bg_image.len == 0) module.addCMacro("_USE_ORIGINAL_BG", "1");
        module.addCSourceFile(.{ .file = b.path("tests/il2cpp_bindings.cc"), .flags = mod_flags });
        libs.spdlog.linkInto(module);
        libs.toml.includeInto(module);
        deps.nlohmannJson(ctx).includeInto(module);
        module.addIncludePath(b.path("src/mod"));
        module.addIncludePath(b.path("src/libs/unity/include"));
        // The production Galaxy fixture consumes the same generated housing
        // bytes/header as the mod, rather than a second fixture catalog.
        @import("mod.zig").embedImages(ctx, module);
        module.addCSourceFile(.{ .file = b.path("src/libs/unity/src/input.cc"), .flags = flags });
        const exe = ctx.executable("il2cpp-bindings-tests", module);
        inline for (.{ "native", "count", "group", "type", "list-unmanaged", "platform-unmanaged", "list-pointer", "byte-pointer", "byte-shape", "identity", "bytes", "rtc" }) |mode| {
            const intake = b.addRunArtifact(exe);
            intake.addArg("sync-intake-" ++ mode);
            test_il2cpp.dependOn(&intake.step);
        }
        const error_notices = b.addRunArtifact(exe);
        error_notices.addArg("error-notices");
        b.step("test-error-notices", "Check error notice selection and refresh throttling").dependOn(&error_notices.step);
        const keyboard_confirm = b.addRunArtifact(exe);
        keyboard_confirm.addArg("keyboard-confirm-focus");
        b.step("test-keyboard-confirm", "Run native popup confirmation focus and submit-order regressions").dependOn(&keyboard_confirm.step);
        test_il2cpp.dependOn(&keyboard_confirm.step);
        if (ctx.isWindows()) inline for (.{ "runtimeobject", "ole32", "oleaut32", "user32" }) |lib| module.linkSystemLibrary(lib, .{});
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_il2cpp.dependOn(&b.addRunArtifact(exe).step);
        inline for (.{ "haven-visual-events", "haven-history-native", "haven-zoom-native", "haven-zoom-missing-position", "haven-zoom-missing-orthographic", "haven-zoom-foreign-position", "haven-zoom-foreign-rotation", "haven-zoom-widened-provider", "haven-zoom-widened-frame", "haven-zoom-widened-output-frame", "haven-orbit-native", "scale-native", "scale-missing-local", "loading-login-consumer", "loading-transition-consumer", "loading-tips-consumer" }) |mode| {
            const presentation_case = b.addRunArtifact(exe);
            presentation_case.addArg(mode);
            test_il2cpp.dependOn(&presentation_case.step);
        }
        // Metadata resolution is process-cached. Missing required array-class
        // metadata must be observed before any successful lookup in this process.
        inline for (.{ "array-class-missing", "string-class-missing" }) |mode| {
            const missing_class = b.addRunArtifact(exe);
            missing_class.addArg(mode);
            test_il2cpp.dependOn(&missing_class.step);
        }
        inline for (.{ "queue-native", "queue-field-pointer", "queue-list-pointer", "queue-alias", "queue-response-layout", "queue-result-layout", "fleet-native" }) |mode| {
            const queue_case = b.addRunArtifact(exe);
            queue_case.addArg(mode);
            test_il2cpp.dependOn(&queue_case.step);
        }
        inline for (.{ "instant-warp-native", "instant-warp-missing-override", "settings-slider-consumer" }) |mode| {
            const warp_case = b.addRunArtifact(exe);
            warp_case.addArg(mode);
            test_il2cpp.dependOn(&warp_case.step);
        }
        inline for (.{ "preview-cargo", "preview-cargo-field" }) |mode| {
            const preview_case = b.addRunArtifact(exe);
            preview_case.addArg(mode);
            test_il2cpp.dependOn(&preview_case.step);
        }
        inline for (.{ "camera-native", "camera-missing-minimum", "galaxy-presentation-lifecycle", "galaxy-presentation-overlays", "galaxy-presentation-profiles", "galaxy-presentation-alias", "galaxy-selection-native", "galaxy-selection-alias", "galaxy-selection-fallback-alias", "galaxy-selection-resolved-alias" }) |mode| {
            const map_case = b.addRunArtifact(exe);
            map_case.addArg(mode);
            if (mac_native_detour_target) |image| {
                if (std.mem.eql(u8, mode, "galaxy-presentation-alias") or std.mem.eql(u8, mode, "galaxy-presentation-profiles"))
                    map_case.addFileArg(image);
            }
            test_il2cpp.dependOn(&map_case.step);
        }
        if (ctx.isWindows()) {
            const claim_case = b.addRunArtifact(exe);
            claim_case.addArg("shop-claims-native");
            test_il2cpp.dependOn(&claim_case.step);
        }
        inline for (.{ "navigation-search", "navigation-card", "service-endpoints", "service-buffs", "preset-save-new", "preset-save-edge" }) |mode| {
            const navigation_ui_case = b.addRunArtifact(exe);
            navigation_ui_case.addArg(mode);
            test_il2cpp.dependOn(&navigation_ui_case.step);
        }
        inline for (.{ "navigation-badges", "shop-limits-native", "fleet-selection-native", "fleet-ability-native", "fleet-ability-id-field", "fleet-ability-timer-type", "screen-actions-buttons", "screen-actions-pending", "screen-actions-routing", "screen-actions-stepping", "hotkey-screen-order", "discovery-tow-native", "discovery-tow-reject-arity", "discovery-tow-reject-unsigned", "discovery-tow-reject-generic", "discovery-tow-reject-vector", "discovery-tow-virtual-equals", "discovery-tow-shared", "discovery-tow-reject-null-plan", "discovery-tow-reject-null-start", "discovery-tow-reject-null-instance", "discovery-tow-reject-null-tow", "discovery-tow-reject-null-ctor", "discovery-tow-reject-null-support", "discovery-tow-reject-byref-void", "discovery-tow-reject-shared-invoker" }) |mode| {
            const navigation_case = b.addRunArtifact(exe);
            navigation_case.addArg(mode);
            test_il2cpp.dependOn(&navigation_case.step);
        }
        inline for (.{ "fleet-ability-gates", "discovery-tow-maintenance" }) |mode| {
            const recovery_gate = b.addRunArtifact(exe);
            recovery_gate.addArg(mode);
            test_il2cpp.dependOn(&recovery_gate.step);
        }
        inline for (.{ "store-research-native", "store-research-bad-id", "store-fields-mismatch" }) |mode| {
            const store_case = b.addRunArtifact(exe);
            store_case.addArg(mode);
            test_il2cpp.dependOn(&store_case.step);
        }
        inline for (.{ "fleet-presentation-native", "fleet-presentation-missing-index", "fleet-presentation-missing-zoom", "fleet-presentation-missing-level", "chat-native-channels", "chat-native-avatars", "chat-native-titles", "chat-native-navigation", "opc-consumer-lifecycle", "opc-consumer-render", "opc-consumer-sample", "ship-tech-donors" }) |mode| {
            const presentation_case = b.addRunArtifact(exe);
            presentation_case.addArg(mode);
            test_il2cpp.dependOn(&presentation_case.step);
        }
        if (ctx.isWindows()) inline for (.{ "cargo-native", "cargo-context-pointer", "cargo-snap-invalid", "cargo-inherited-hook", "cargo-format-signature" }) |mode| {
            const cargo_case = b.addRunArtifact(exe);
            cargo_case.addArg(mode);
            test_il2cpp.dependOn(&cargo_case.step);
        };
        // Avatar field/target qualification is also process-cached. Exercise
        // absent native retention support and each malformed schema separately.
        inline for (.{
            "chat-avatar-native",                 "chat-avatar-reject-profile-type",
            "chat-avatar-reject-avatar-type",     "chat-avatar-reject-admin-type",
            "chat-avatar-reject-keep-type",       "chat-avatar-reject-static",
            "chat-avatar-reject-byref",           "chat-avatar-reject-header-offset",
            "chat-avatar-reject-negative-offset", "chat-avatar-reject-overflow-offset",
            "chat-avatar-reject-end-offset",      "chat-avatar-reject-undersized-owner",
            "chat-avatar-method-static",          "chat-avatar-method-generic",
            "chat-avatar-method-inflated",        "chat-avatar-method-return",
            "chat-avatar-method-parameters",      "chat-avatar-method-inherited",
            "chat-avatar-method-null-code",       "chat-avatar-method-missing",
        }) |mode| {
            const avatar_case = b.addRunArtifact(exe);
            avatar_case.addArg(mode);
            test_il2cpp.dependOn(&avatar_case.step);
        }
        // The movement binding also caches its qualified signature. Each
        // incompatible layout must be presented before its first resolution.
        inline for (.{
            "warp-reject-static",              "warp-reject-virtual",             "warp-reject-missing",
            "warp-reject-byref-void",          "warp-reject-payload",             "warp-reject-nullable-class",
            "warp-reject-vector-class",        "warp-reject-u4-result",           "warp-reject-u8-course",
            "warp-reject-u8-move",             "warp-reject-u8-validator",        "warp-reject-u4-depth",
            "warp-reject-null-move-code",      "warp-reject-null-invoker",        "warp-reject-null-getter-code",
            "warp-reject-null-course-code",    "warp-reject-null-validator-code", "warp-reject-null-vector-invoker",
            "warp-reject-null-shared-invoker", "warp-reject-null-reference-code",
        }) |mode| {
            const invalid_warp = b.addRunArtifact(exe);
            invalid_warp.addArg(mode);
            test_il2cpp.dependOn(&invalid_warp.step);
        }
    }
    {
        const module = ctx.createModule(true);
        libs.il2cpp.linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/il2cpp_gc.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_il2cpp, "il2cpp-gc-tests", module);
    }
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/libs/unity/include"));
        libs.il2cpp.linkInto(module);
        libs.spud.linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/unity_tracker.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_il2cpp, "unity-tracker-tests", module);
    }

    // Settings, shortcuts and reload. The fixture paths are defined on mod_logic.cc alone, so the shared settings
    // objects compile with identical flags and come from Clang's cache for the second fixture.
    {
        const module = settingsModule(ctx, libs);
        module.addCSourceFile(.{
            .file = b.path("tests/mod_logic.cc"),
            .flags = ctx.cxxFlags("c++23", &.{
                "-Wno-deprecated-literal-operator",
                b.fmt("-DSTFC_SHORTCUT_DEFAULTS={s}", .{quotedPath(b, "tests/shortcut_defaults.toml")}),
                b.fmt("-DSTFC_EXAMPLE_SETTINGS={s}", .{
                    quotedPath(b, "docs/configuration/example_community_patch_settings_en.toml"),
                }),
            }),
        });
        module.addCSourceFiles(.{
            .files = &.{
                "src/mod/shortcuts.cc",
                "src/mod/config.cc",
                "src/mod/config_save.cc",
                "src/mod/file.cc",
                "tests/runtime_config_no_host.cc",
                "tests/keyboard_layout_no_host.cc",
                "src/mod/arguments.cc",
                "src/mod/features/notification_audio.cc",
                "src/mod/features/notification_audio_files.cc",
                "src/mod/notification_audio_windows.cc",
            },
            .flags = mod_flags,
        });
        if (ctx.isWindows()) {
            // file.cc reads the command line through CommandLineToArgvW.
            module.linkSystemLibrary("shell32", .{});
            inline for (.{ "winmm", "mfuuid", "shlwapi", "ole32" }) |lib| module.linkSystemLibrary(lib, .{});
        }
        if (ctx.isMacos()) {
            module.addCSourceFiles(.{
                .files = &.{ "src/mod/file_macos.mm", "src/mod/features/notification_audio_mac.mm" },
                .flags = flags,
            });
            module.linkFramework("Cocoa", .{});
        }
        addFixture(ctx, build_tests, test_mod, "mod-logic-tests", module);
    }
    {
        const module = settingsModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{
                "tests/config_reload.cc",
                "src/mod/shortcuts.cc",
                "src/mod/config.cc",
                "src/mod/config_save.cc",
                "src/mod/features/notification_audio.cc",
                "src/mod/features/notification_audio_files.cc",
                "src/mod/notification_audio_windows.cc",
                "tests/runtime_config_no_host.cc",
                "tests/keyboard_layout_no_host.cc",
            },
            .flags = ctx.cxxFlags("c++23", &.{ "-Wno-deprecated-literal-operator", "-Wno-invalid-offsetof", "-Wno-deprecated-declarations", "-UNDEBUG" }),
        });
        if (ctx.isWindows()) inline for (.{ "winmm", "mfuuid", "shlwapi", "ole32" }) |lib| module.linkSystemLibrary(lib, .{});
        if (ctx.isMacos()) {
            module.addCSourceFile(.{ .file = b.path("src/mod/features/notification_audio_mac.mm"), .flags = flags });
            module.linkFramework("Cocoa", .{});
        }
        const exe = ctx.executable("config-reload-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        test_mod.dependOn(&b.addRunArtifact(exe).step);
        const startup_failure = b.addRunArtifact(exe);
        startup_failure.addArg("startup-output-failure");
        test_mod.dependOn(&startup_failure.step);
        test_config_save.dependOn(&startup_failure.step);
        inline for (.{ "startup-invalid-primary", "startup-missing-primary" }) |mode| {
            const primary = b.addRunArtifact(exe);
            primary.addArg(mode);
            test_mod.dependOn(&primary.step);
            test_config_save.dependOn(&primary.step);
        }
    }

    inline for (.{ false, true }) |development_package| {
        const module = settingsModule(ctx, libs);
        libs.toml_editor.linkInto(module);
        // The catalog's lazy picker admission uses the shared frame declarations.
        // This remains header-only: synthetic owners supply those functions.
        libs.spud.includeInto(module);
        deps.nlohmannJson(ctx).linkInto(module);
        module.addCMacro("STFC_SETTINGS_TEXT_ENTRY_FIXTURE", "1");
        module.addCMacro("STFC_DEVELOPMENT_PACKAGE", if (development_package) "1" else "0");
        module.addCSourceFiles(.{
            .files = &.{
                "tests/config_settings_test.cc",
                "tests/sync_routes_fixture.cc",
                "src/mod/settings/config_settings.cc",
                "src/mod/settings/audio_alerts.cc",
                "src/mod/settings/mod_pages.cc",
                "src/mod/settings/shortcut_settings.cc",
                "src/mod/settings/maintenance_pages.cc",
                "src/mod/shortcuts.cc",
                "src/mod/config.cc",
                "src/mod/config_save.cc",
                "tests/keyboard_layout_no_host.cc",
                "src/mod/features/notification_audio.cc",
                "src/mod/features/notification_audio_files.cc",
                "src/mod/notification_audio_windows.cc",
            },
            .flags = ctx.cxxFlags("c++23", &.{ "-Wno-deprecated-literal-operator", "-Wno-invalid-offsetof", "-Wno-deprecated-declarations", "-UNDEBUG" }),
        });
        if (ctx.isWindows()) inline for (.{ "winmm", "mfuuid", "shlwapi", "ole32" }) |lib| module.linkSystemLibrary(lib, .{});
        if (ctx.isMacos()) {
            module.addCSourceFile(.{ .file = b.path("src/mod/features/notification_audio_mac.mm"), .flags = flags });
            module.linkFramework("Cocoa", .{});
        }
        const exe = ctx.executable(if (development_package) "config-settings-dev-tests" else "config-settings-tests", module);
        const run = b.addRunArtifact(exe);
        if (development_package) {
            b.step("test-config-settings-dev", "Run the DEV-only settings catalog fixture locally").dependOn(&run.step);
        } else {
            build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
            test_mod.dependOn(&run.step);
            test_settings_models.dependOn(&run.step);
        }
    }

    {
        const module = settingsModule(ctx, libs);
        libs.spud.includeInto(module);
        module.addCSourceFiles(.{
            .files = &.{ "tests/audio_settings_test.cc", "src/mod/settings/audio_alerts.cc" },
            .flags = ctx.cxxFlags("c++23", &.{ "-Wno-invalid-offsetof", "-Wno-deprecated-literal-operator", "-UNDEBUG" }),
        });
        const exe = ctx.executable("audio-settings-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_mod.dependOn(&run.step);
        test_settings_models.dependOn(&run.step);
    }

    {
        const module = settingsModule(ctx, libs);
        module.addCMacro("STFC_SETTINGS_TEXT_ENTRY_FIXTURE", "1");
        module.addCSourceFiles(.{
            .files = &.{ "tests/maintenance_pages_test.cc", "src/mod/settings/maintenance_pages.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("maintenance-pages-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_mod.dependOn(&run.step);
        test_settings_models.dependOn(&run.step);
    }

    const test_sync_input = b.step("test-sync-input", "Run pure reservation queue and processor-health fixtures");
    const test_sync_diagnostic = b.step("test-sync-diagnostic", "Run pure diagnostic envelope and admission fixtures");
    {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        deps.nlohmannJson(ctx).linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/sync_diagnostic.cc"), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable("sync-diagnostic-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_sync_diagnostic.dependOn(&run.step);
        test_sync.dependOn(&run.step);
    }
    inline for (.{ "queue", "health" }) |fixture| {
        const module = ctx.createModule(true);
        module.addIncludePath(b.path("src/mod"));
        module.addCSourceFile(.{ .file = b.path(b.fmt("tests/sync_input_{s}.cc", .{fixture})), .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}) });
        const exe = ctx.executable(b.fmt("sync-input-{s}-tests", .{fixture}), module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        test_sync_input.dependOn(&run.step);
        test_sync.dependOn(&run.step);
    }

    {
        const module = syncModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{ "tests/sync_diagnostic_state.cc", "src/mod/sync/diagnostics.cc", "src/mod/sync/state.cc" },
            .flags = ctx.cxxFlags("c++23", &.{"-UNDEBUG"}),
        });
        const exe = ctx.executable("sync-diagnostic-state-tests", module);
        build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
        const run = b.addRunArtifact(exe);
        b.step("test-sync-diagnostic-state", "Run the actual diagnostic publisher and session/target state fixtures").dependOn(&run.step);
        test_sync.dependOn(&run.step);
    }

    // Sync records and delivery state over the generated protobuf messages.
    {
        const module = syncModule(ctx, libs);
        module.addCSourceFiles(.{
            .files = &.{
                "tests/sync_logic.cc",           "src/mod/sync/journal.cc",      "src/mod/sync/proto_json.cc",
                "src/mod/sync/local_account.cc", "src/mod/sync/local_export.cc", "src/mod/sync/records.cc",
                "src/mod/sync/state.cc",
            },
            .flags = mod_flags,
        });
        if (ctx.isWindows()) {
            module.addCSourceFiles(.{ .files = &.{ "src/mod/sync/account_store_windows.cc", "src/mod/config_save.cc" }, .flags = mod_flags });
            module.linkSystemLibrary("crypt32", .{});
            module.linkSystemLibrary("user32", .{});
        }
        addFixture(ctx, build_tests, test_sync, "sync-logic-tests", module);
    }

    // Launcher deltas in C++, plus the Swift archive code when the host can run swiftc.
    if (ctx.isLinux() or ctx.isMacos()) {
        const module = ctx.createModule(true);
        deps.rsync(ctx).linkInto(module);
        module.addCSourceFiles(.{
            .files = &.{ "tests/launcher_rsync.cc", "src/launcher/macos/rsync.cc" },
            .flags = flags,
        });
        addFixture(ctx, build_tests, test_launcher, "launcher-rsync-tests", module);
        if (builtin.os.tag == .macos and ctx.isMacos()) {
            const compile = b.addSystemCommand(&.{ "xcrun", "swiftc", "-parse-as-library", "-o" });
            const exe = compile.addOutputFileArg("launcher-archive-tests");
            compile.addFileArg(b.path("src/launcher/macos/UpdaterFileOperations.swift"));
            compile.addFileArg(b.path("tests/launcher_archive.swift"));
            const run = std.Build.Step.Run.create(b, "launcher-archive-tests");
            run.addFileArg(exe);
            run.addDirectoryArg(b.path("tests/fixtures/launcher"));
            test_launcher.dependOn(&run.step);
        }
    } else {
        test_launcher.dependOn(&b.addFail("The launcher rsync tests require a Linux or macOS target").step);
    }

    // x64 runs an installed hook. ARM64 checks emission at a synthetic distant address.
    if (ctx.target.result.cpu.arch == .x86_64) {
        const module = ctx.createModule(true);
        libs.spud.linkInto(module);
        module.addCSourceFile(.{ .file = b.path("tests/spud_relocation.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_spud, "spud-relocation-tests", module);
        if (ctx.isWindows()) {
            const snapshot = ctx.createModule(true);
            libs.spud.linkInto(snapshot);
            snapshot.linkSystemLibrary("advapi32", .{});
            snapshot.addCSourceFile(.{ .file = b.path("tests/windows_thread_snapshot.cc"), .flags = flags });
            addFixture(ctx, build_tests, test_spud, "windows-thread-snapshot-tests", snapshot);
        }
    } else if (ctx.isAarch64()) {
        const module = ctx.createModule(true);
        libs.spud.linkInto(module);
        module.addIncludePath(b.path("third_party/spud/src"));
        module.addCMacro("SPUD_AARCH64_SUPPORT", "1");
        module.addCSourceFile(.{ .file = b.path("tests/spud_arm64_return.cc"), .flags = flags });
        addFixture(ctx, build_tests, test_spud, "spud-arm64-return-tests", module);
    } else {
        test_spud.dependOn(&b.addFail("The SPUD relocation test requires an x86_64 or ARM64 target").step);
    }
    return .{ .build_tests = build_tests, .test_sync = test_sync, .test_sync_upload = test_sync_upload };
}

/// Attach the platform transport fixture only after the actual product CPR
/// library exists. Linux never constructs a second platform/network stack.
pub fn addSyncUpload(build_ctx: *const Ctx, libs: Libs, steps: Steps) void {
    const ctx = build_ctx.withOptimize(build_ctx.options.test_optimize orelse build_ctx.optimize);
    const b = ctx.b;
    const module = syncModule(ctx, libs);
    (libs.cpr orelse @panic("The uploader fixture must reuse the existing product CPR library")).linkInto(module);
    (libs.curl orelse @panic("The uploader fixture must reuse the existing product CURL library")).linkInto(module);
    module.addCSourceFiles(.{
        .files = &.{
            "tests/sync_upload.cc",
            "src/mod/sync/upload.cc",
            "src/mod/sync/state.cc",
            "src/mod/sync/diagnostics.cc",
            "src/mod/sync/journal.cc",
            "src/mod/sync/local_export.cc",
            "src/mod/sync/proto_json.cc",
        },
        .flags = ctx.cxxFlags("c++23", &.{ "-Wno-invalid-offsetof", "-UNDEBUG" }),
    });
    const exe = ctx.executable("sync-upload-tests", module);
    if (ctx.isWindows()) module.linkSystemLibrary("rpcrt4", .{});
    steps.build_tests.dependOn(&b.addInstallArtifact(exe, .{}).step);
    const run = b.addSystemCommand(&.{ if (ctx.isWindows()) "python" else "python3", "-B" });
    run.addFileArg(b.path("scripts/test-sync-loopback.py"));
    run.addArtifactArg(exe);
    run.has_side_effects = true;
    steps.test_sync_upload.dependOn(&run.step);
    steps.test_sync.dependOn(&run.step);
}

fn syncModule(ctx: *const Ctx, libs: Libs) *std.Build.Module {
    const b = ctx.b;
    const module = ctx.createModule(true);
    module.addIncludePath(b.path("src/mod"));
    module.addIncludePath(b.path("src/libs/unity/include"));
    libs.il2cpp.includeInto(module);
    inline for (.{ libs.proto, libs.proto_runtime, libs.spdlog, libs.toml, deps.nlohmannJson(ctx) }) |lib|
        lib.linkInto(module);
    return module;
}

/// `test-deps` and `build-dependency-test`: exercise protobuf, zlib and the HTTPS backend as the platform links
/// them. Arguments after `--` pass an optional test URL and CA file.
pub fn addDependencySmoke(ctx: *const Ctx, libs: []const Lib) void {
    const b = ctx.b;
    const module = ctx.createModule(true);
    for (libs) |lib| lib.linkInto(module);
    module.addCSourceFile(.{ .file = b.path("tests/dependency_smoke.cc"), .flags = ctx.cxxFlags("c++23", &.{}) });
    const exe = ctx.executable("dependency-smoke", module);
    const run = b.addRunArtifact(exe);
    compat.addPassthruArgs(run);
    b.step("test-deps", "Run protobuf, zlib and HTTPS backend checks; optionally pass a test URL and CA file")
        .dependOn(&run.step);
    const build_step = b.step("build-dependency-test", "Cross-compile the dependency smoke executable");
    build_step.dependOn(&b.addInstallArtifact(exe, .{}).step);
}

/// Mod headers, logging and TOML for the settings fixtures. il2cpp contributes headers only; settings code never
/// calls into the runtime.
fn settingsModule(ctx: *const Ctx, libs: Libs) *std.Build.Module {
    const b = ctx.b;
    const module = ctx.createModule(true);
    if (ctx.options.update_channel_selection) module.addCMacro("STFC_UPDATE_CHANNEL_SELECTION", "1");
    if (ctx.options.use_original_bg and ctx.options.bg_image.len == 0) module.addCMacro("_USE_ORIGINAL_BG", "1");
    module.addIncludePath(b.path("src/mod"));
    module.addIncludePath(b.path("src/libs/unity/include"));
    libs.spdlog.linkInto(module);
    libs.toml.linkInto(module);
    libs.il2cpp.includeInto(module);
    return module;
}

/// Install `module` as an executable under `build-tests`, and run it under `run_step`.
fn addFixture(
    ctx: *const Ctx,
    build_step: *std.Build.Step,
    run_step: *std.Build.Step,
    name: []const u8,
    module: *std.Build.Module,
) void {
    const b = ctx.b;
    const exe = ctx.executable(name, module);
    build_step.dependOn(&b.addInstallArtifact(exe, .{}).step);
    run_step.dependOn(&b.addRunArtifact(exe).step);
}

/// `path` from the repository root as a C string literal.
fn quotedPath(b: *std.Build, path: []const u8) []const u8 {
    return std.json.Stringify.valueAlloc(b.allocator, compat.pathFromRoot(b, path), .{}) catch @panic("OOM");
}
