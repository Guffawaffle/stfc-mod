// swiftc -parse-as-library src/launcher/macos/LauncherGame.swift tests/launcher_game.swift -o /tmp/launcher-game && /tmp/launcher-game
import Foundation

@main
struct LauncherGameTests {
  static func main() throws {
    let files = FileManager.default
    let suite = "launcher-game-" + UUID().uuidString
    let root = files.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent(suite, isDirectory: true)
    let defaults = UserDefaults(suiteName: suite)!
    defer {
      defaults.removePersistentDomain(forName: suite)
      try? files.removeItem(at: root)
    }

    func fixture(_ name: String) throws -> URL {
      let app = root.appendingPathComponent(name, isDirectory: true)
      let directory = app.appendingPathComponent("Contents/MacOS", isDirectory: true)
      try files.createDirectory(at: directory, withIntermediateDirectories: true)
      let executable = directory.appendingPathComponent("Star Trek Fleet Command")
      try Data().write(to: executable)
      try files.setAttributes([.posixPermissions: 0o700], ofItemAtPath: executable.path)
      return app
    }

    let managed = try fixture("Star Trek Fleet Command.app")
    let custom = try fixture("prime-1.000.53781.app")
    let other = try fixture("Another game.app")
    let ordinary = root.appendingPathComponent("ordinary")
    let first = try LauncherGame.reserveOrdinary(in: ordinary)
    let second = try LauncherGame.reserveOrdinary(in: ordinary)
    precondition(first != nil && second == nil)
    try first?.close()
    let retry = try LauncherGame.reserveOrdinary(in: ordinary)
    precondition(retry != nil)
    try retry?.close()

    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults)?.app == managed)

    // Seed the exact preference and catalog paths written by RC.3.
    let key = "launcher.ordinaryGameApp"
    let saved = custom.path + "/Contents/MacOS"
    defaults.set(custom.path, forKey: key)
    let reopened = UserDefaults(suiteName: suite)!
    precondition(LauncherGame.ordinary(installed: nil, defaults: reopened)?.app == custom)
    precondition(LauncherGame.resetOrdinary(installed: nil, defaults: defaults) == nil)
    precondition(defaults.string(forKey: key) == custom.path)

    // New and legacy unbound profiles use Xsolla even with a custom Default.
    precondition(LauncherGame.named(directory: "", installed: managed)?.app == managed)
    precondition(LauncherGame.named(directory: "", installed: nil) == nil)
    defaults.set(other.path, forKey: key)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults)?.app == other)
    precondition(LauncherGame.named(directory: saved, installed: managed)?.app == custom)
    precondition(LauncherGame.named(directory: saved, installed: nil)?.app == custom)
    precondition(LauncherGame.named(directory: "relative/Contents/MacOS", installed: managed) == nil)
    precondition(LauncherGame.named(directory: custom.path + "/bad/path", installed: managed) == nil)

    defaults.set(custom.path, forKey: key)
    try files.removeItem(at: custom)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults) == nil)
    precondition(LauncherGame.named(directory: saved, installed: managed) == nil)
    try files.createSymbolicLink(at: custom, withDestinationURL: other)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults) == nil)
    precondition(LauncherGame.named(directory: saved, installed: managed) == nil)

    // Only a valid managed install can clear Default, even during recovery.
    precondition(LauncherGame.resetOrdinary(installed: custom, defaults: defaults) == nil)
    precondition(defaults.string(forKey: key) == custom.path)
    precondition(LauncherGame.resetOrdinary(installed: managed, defaults: defaults)?.app == managed)
    precondition(defaults.string(forKey: key) == nil)
    precondition(LauncherGame.named(directory: saved, installed: managed) == nil)
    try files.removeItem(at: custom)
    _ = try fixture(custom.lastPathComponent)
    precondition(LauncherGame.named(directory: saved, installed: managed)?.app == custom)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults)?.app == managed)
    print("PASS: RC.3 app paths, unbound profiles, redirected apps and Xsolla recovery")
  }
}
