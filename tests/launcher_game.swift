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
    precondition(LauncherGame.setOrdinary(LauncherGame(custom), installed: nil, defaults: defaults)?.app == custom)
    precondition(LauncherGame.setOrdinary(nil, installed: nil, defaults: defaults) == nil)
    let reopened = UserDefaults(suiteName: suite)!
    let chosen = LauncherGame.ordinary(installed: nil, defaults: reopened)!
    precondition(chosen.app == custom)
    precondition(LauncherGame.named(directory: "", installed: managed)?.app == managed)
    precondition(LauncherGame.named(directory: "", installed: nil) == nil)

    let arguments = chosen.createArguments(name: "Profile A")
    precondition(arguments == ["create", "Profile A", "--game", custom.path + "/Contents/MacOS"])
    let saved = arguments[3]
    defaults.set(other.path, forKey: LauncherGame.ordinaryKey)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults)?.app == other)
    precondition(LauncherGame.named(directory: saved, installed: managed)?.app == custom)
    precondition(LauncherGame.named(directory: saved, installed: nil)?.app == custom)
    precondition(LauncherGame.named(directory: "relative/Contents/MacOS", installed: managed) == nil)
    precondition(LauncherGame.named(directory: custom.path + "/bad/path", installed: managed) == nil)

    defaults.set(custom.path, forKey: LauncherGame.ordinaryKey)
    try files.removeItem(at: custom)
    precondition(!chosen.isAvailable)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults) == nil)
    precondition(LauncherGame.named(directory: saved, installed: managed) == nil)
    try files.createSymbolicLink(at: custom, withDestinationURL: other)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults) == nil)
    precondition(LauncherGame.named(directory: saved, installed: managed) == nil)
    precondition(LauncherGame.setOrdinary(chosen, installed: managed, defaults: defaults) == nil)
    precondition(defaults.string(forKey: LauncherGame.ordinaryKey) == custom.path)
    precondition(LauncherGame.setOrdinary(nil, installed: managed, defaults: defaults)?.app == managed)
    precondition(defaults.string(forKey: LauncherGame.ordinaryKey) == nil)
    precondition(LauncherGame.ordinary(installed: managed, defaults: defaults)?.app == managed)
    print("PASS: ordinary app persistence, named game selection, legacy profiles and missing apps")
  }
}
