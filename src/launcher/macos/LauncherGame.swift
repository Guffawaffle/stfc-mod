import Foundation

// Only Default is a launcher preference. Named profiles already have a game
// directory in the catalog, stored in the same transaction as the profile.
struct LauncherGame: Equatable, Sendable {
  static let ordinaryKey = "launcher.ordinaryGameApp"
  let app: URL
  var directory: URL { app.appendingPathComponent("Contents/MacOS", isDirectory: true) }

  init?(_ url: URL) {
    guard url.isFileURL, url.pathExtension.lowercased() == "app" else { return nil }
    let bundle = url.standardizedFileURL
    let executable = bundle.appendingPathComponent("Contents/MacOS/Star Trek Fleet Command")
    guard executable.resolvingSymlinksInPath().path == executable.path,
      FileManager.default.isExecutableFile(atPath: executable.path),
      (try? executable.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true else { return nil }
    app = bundle
  }

  static func ordinary(installed: @autoclosure () -> URL?, defaults: UserDefaults = .standard) -> Self? {
    guard let path = defaults.string(forKey: ordinaryKey) else { return installed().flatMap(Self.init) }
    guard path.hasPrefix("/") else { return nil }
    return Self(URL(fileURLWithPath: path, isDirectory: true))
  }

  // Clearing the override is safe only if Xsolla can supply a working app.
  static func setOrdinary(_ choice: Self?, installed: @autoclosure () -> URL?, defaults: UserDefaults = .standard) -> Self? {
    guard let app = choice?.app ?? installed(), let next = Self(app) else { return nil }
    defaults.set(choice?.app.path, forKey: ordinaryKey)
    return next
  }

  static func named(directory: String, installed: @autoclosure () -> URL?) -> Self? {
    // Profiles created before the picker used the Xsolla install. A later
    // change to Default must never redirect them, even when their app is gone.
    guard !directory.isEmpty else { return installed().flatMap(Self.init) }
    guard directory.hasPrefix("/") else { return nil }
    let url = URL(fileURLWithPath: directory, isDirectory: true)
    guard let game = Self(url.deletingLastPathComponent().deletingLastPathComponent()),
      game.directory.path == directory else { return nil }
    return game
  }

  var isAvailable: Bool { Self(app) != nil }

  // Two launcher windows can both see "stopped" until the first child starts.
  // Reserve the ordinary login before checking processes, independent of app path.
  static func reserveOrdinary(in directory: URL) throws -> FileHandle? {
    try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
    let path = directory.appendingPathComponent(".ordinary-launch.lock").path
    let fd = open(path, O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, S_IRUSR | S_IWUSR)
    guard fd >= 0 else { throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO) }
    guard flock(fd, LOCK_EX | LOCK_NB) == 0 else {
      let code = errno
      close(fd)
      if code == EWOULDBLOCK { return nil }
      throw POSIXError(POSIXErrorCode(rawValue: code) ?? .EIO)
    }
    return FileHandle(fileDescriptor: fd, closeOnDealloc: true)
  }

  func createArguments(name: String) -> [String] {
    ["create", name, "--game", directory.path]
  }
}
