// Manual whole-launcher updates. Game updates and profile/configuration data are separate.
import Foundation

enum ModUpdateChannel: String, Sendable {
  case release, pre
}

struct ModUpdateFailure: LocalizedError {
  let message: String
  var errorDescription: String? { message }
  init(_ message: String) { self.message = message }
}

struct ModUpdateVersion: Equatable, Comparable, Sendable {
  let numbers: [Int]
  let candidate: Int?
  let legacy: Bool
  let forkRevision: Int

  init(tag: String, channel: ModUpdateChannel) throws {
    let parts = tag.split(separator: "-", omittingEmptySubsequences: false)
    guard tag.hasPrefix("v"), parts.count <= 2 else { throw ModUpdateFailure("The update version is invalid.") }
    let components = parts[0].dropFirst().split(separator: ".", omittingEmptySubsequences: false)
    func number(_ text: Substring) -> Int? {
      guard !text.isEmpty, text.allSatisfy({ $0.isASCII && $0.isNumber }),
        text.count == 1 || text.first != "0", let value = Int(text), value <= 4_294_967_295 else { return nil }
      return value
    }
    let parsed = components.compactMap(number)
    // Match release_version.py: independent versions follow every legacy compatibility version.
    if components.count == 4, parsed.count == 4, parts.count == 2, parts[1].hasPrefix("guffa."),
      let revision = number(parts[1].dropFirst(6)), revision > 0 {
      numbers = parsed; candidate = nil; legacy = true; forkRevision = revision
      return
    }
    guard components.count == 3, parsed.count == 3, parsed[0] >= 2 else {
      throw ModUpdateFailure("The update version is invalid.")
    }
    numbers = parsed
    legacy = false; forkRevision = 0
    if parts.count == 2 {
      guard channel == .pre, parts[1].hasPrefix("rc."), let value = number(parts[1].dropFirst(3)), value > 0 else {
        throw ModUpdateFailure("The update does not match the selected channel.")
      }
      candidate = value
    } else {
      guard channel == .release else { throw ModUpdateFailure("The Pre channel requires an rc version.") }
      candidate = nil
    }
  }

  static func < (left: Self, right: Self) -> Bool {
    if left.legacy != right.legacy { return left.legacy }
    if left.numbers != right.numbers { return left.numbers.lexicographicallyPrecedes(right.numbers) }
    if left.legacy { return left.forkRevision < right.forkRevision }
    switch (left.candidate, right.candidate) {
    case (let a?, let b?): return a < b
    case (_?, nil): return true
    default: return false
    }
  }
}

struct ModUpdateCandidate: Sendable {
  static let repository = "Guffawaffle/stfc-mod"
  static let asset = "stfc-community-mod-installer.dmg"
  let tag: String
  let channel: ModUpdateChannel
  let source: String
  let profilesRevision: String
  let buildRun: String
  let sha256: String
  let version: ModUpdateVersion

  var downloadURL: URL {
    URL(string: "https://github.com/\(Self.repository)/releases/download/\(tag)/\(Self.asset)")!
  }

  static func hex(_ value: String, count: Int) -> Bool {
    value.count == count && value.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) }
      && value.contains(where: { $0 != "0" })
  }

  static func tag(in data: Data, channel: ModUpdateChannel) throws -> String {
    struct Index: Decodable { let schema: Int; let channels: [String: String] }
    let index = try JSONDecoder().decode(Index.self, from: data)
    guard index.schema == 1, let tag = index.channels[channel.rawValue] else {
      throw ModUpdateFailure("The mod update index does not contain this channel.")
    }
    _ = try ModUpdateVersion(tag: tag, channel: channel)
    return tag
  }

  static func read(_ data: Data, tag: String, channel: ModUpdateChannel) throws -> Self {
    struct Manifest: Decodable {
      struct Selection: Decodable { let profiles: Bool; let aai: Bool; let uiLab: Bool }
      let repository: String
      let tag: String
      let sourceCommit: String
      let sourceBranch: String
      let profilesRevision: String
      let buildRun: String
      let prerelease: Bool
      let featureSelection: Selection
      let payloadSha256: [String: String]
    }
    let manifest = try JSONDecoder().decode(Manifest.self, from: data)
    let version = try ModUpdateVersion(tag: tag, channel: channel)
    guard !version.legacy, manifest.repository == repository, manifest.tag == tag,
      manifest.prerelease == (channel == .pre),
      manifest.sourceBranch == (channel == .pre ? "play" : "main"),
      hex(manifest.sourceCommit, count: 40), hex(manifest.profilesRevision, count: 40),
      let run = UInt64(manifest.buildRun), run > 0,
      manifest.featureSelection.profiles, !manifest.featureSelection.aai, !manifest.featureSelection.uiLab,
      let digest = manifest.payloadSha256[asset], hex(digest, count: 64)
    else { throw ModUpdateFailure("The release manifest does not match this repository, channel or complete launcher package.") }
    return Self(tag: tag, channel: channel, source: manifest.sourceCommit, profilesRevision: manifest.profilesRevision,
      buildRun: manifest.buildRun, sha256: digest, version: version)
  }

  static func supportedInstalledPath(_ path: String) -> Bool {
    path.hasPrefix("/") && path.hasSuffix(".app") && !path.hasPrefix("/Volumes/")
      && !path.contains("/AppTranslocation/")
      && path.split(separator: "/").filter { $0.hasSuffix(".app") }.count == 1
  }
}

#if os(macOS)
import AppKit
import CryptoKit
import Darwin
import Security
import SwiftUI

private struct ModUpdateFileIdentity: Equatable, Sendable {
  let path: String
  let device: UInt64
  let inode: UInt64

  init(_ url: URL) throws {
    let canonical = url.resolvingSymlinksInPath().standardizedFileURL
    let attributes = try FileManager.default.attributesOfItem(atPath: canonical.path)
    guard let device = attributes[.systemNumber] as? NSNumber, let inode = attributes[.systemFileNumber] as? NSNumber else {
      throw ModUpdateFailure("Could not establish the selected installation's identity.")
    }
    path = canonical.path; self.device = device.uint64Value; self.inode = inode.uint64Value
  }

  func matches(_ url: URL) throws -> Bool { try Self(url) == self }
  func sameObject(_ url: URL) throws -> Bool {
    let other = try Self(url)
    return device == other.device && inode == other.inode
  }
}

// An exclusive private parent owns partial copies too. A replaced path is never cleaned up as ours.
struct ModUpdateOwnedDirectory: Sendable {
  let url: URL
  private let identity: ModUpdateFileIdentity

  init(parent: URL, prefix: String) throws {
    let directory = parent.appendingPathComponent(prefix + UUID().uuidString, isDirectory: true)
    guard mkdir(directory.path, S_IRWXU) == 0 else {
      throw ModUpdateFailure("Could not create a private update working folder.")
    }
    url = directory
    identity = try ModUpdateFileIdentity(directory)
  }

  func removeIfOwned() throws {
    guard try identity.matches(url) else { return }
    try FileManager.default.removeItem(at: url)
  }
}

// Swap the two names in one filesystem operation; unsupported volumes fail closed.
// Foundation uses this same Darwin primitive for replacement where swap is supported.
func ModUpdateExchange(_ first: URL, _ second: URL) throws {
  let failure: Int32 = first.withUnsafeFileSystemRepresentation { firstPath in
    guard let firstPath else { return EINVAL }
    return second.withUnsafeFileSystemRepresentation { secondPath in
      guard let secondPath else { return EINVAL }
      return renameatx_np(AT_FDCWD, firstPath, AT_FDCWD, secondPath, UInt32(RENAME_SWAP)) == 0 ? 0 : errno
    }
  }
  guard failure == 0 else {
    throw ModUpdateFailure("Atomic app replacement is unavailable (macOS error \(failure)). The current launcher was not moved aside.")
  }
}

private struct ModUpdateToolFailure: LocalizedError {
  let processStillRunning: Bool
  var errorDescription: String? {
    processStillRunning
      ? "A macOS verification tool did not stop after termination. Its working files must be retained."
      : "A macOS verification tool timed out and was stopped. Try again."
  }
}

// URLSession writes to disk off the UI thread. A serial delegate enforces hard byte limits, including unknown lengths.
private final class ModUpdateTransfer: NSObject, URLSessionDownloadDelegate, @unchecked Sendable {
  private var continuation: CheckedContinuation<URL, Error>?
  private var session: URLSession?
  private let limit: Int64
  private let progress: @Sendable (Double) -> Void
  private let destination = FileManager.default.temporaryDirectory.appendingPathComponent("stfc-mod-download-" + UUID().uuidString)

  init(limit: Int64, progress: @escaping @Sendable (Double) -> Void = { _ in }) {
    self.limit = limit; self.progress = progress
  }

  static func allowed(_ url: URL?) -> Bool {
    guard let url, url.scheme == "https", url.user == nil, url.password == nil,
      url.port == nil || url.port == 443 else { return false }
    return ["raw.githubusercontent.com", "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"].contains(url.host ?? "")
  }

  func fetch(_ url: URL) async throws -> URL {
    guard Self.allowed(url) else { throw ModUpdateFailure("The download URL is not an approved HTTPS endpoint.") }
    return try await withCheckedThrowingContinuation { continuation in
      self.continuation = continuation
      let configuration = URLSessionConfiguration.ephemeral
      configuration.timeoutIntervalForRequest = 60
      configuration.timeoutIntervalForResource = 900
      let queue = OperationQueue(); queue.maxConcurrentOperationCount = 1
      let session = URLSession(configuration: configuration, delegate: self, delegateQueue: queue)
      self.session = session
      var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData)
      request.setValue("STFC-Community-Mod-Launcher", forHTTPHeaderField: "User-Agent")
      session.downloadTask(with: request).resume()
    }
  }

  func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
    completionHandler(Self.allowed(request.url) ? request : nil)
  }

  func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didWriteData bytesWritten: Int64,
    totalBytesWritten: Int64, totalBytesExpectedToWrite: Int64) {
    if totalBytesWritten > limit || totalBytesExpectedToWrite > limit {
      downloadTask.cancel(); finish(.failure(ModUpdateFailure("The mod download exceeds its size limit.")))
    } else if totalBytesExpectedToWrite > 0 {
      progress(min(1, Double(totalBytesWritten) / Double(totalBytesExpectedToWrite)))
    }
  }

  func urlSession(_ session: URLSession, downloadTask: URLSessionDownloadTask, didFinishDownloadingTo location: URL) {
    guard continuation != nil else { return }
    do {
      guard let response = downloadTask.response as? HTTPURLResponse, response.statusCode == 200,
        Self.allowed(response.url),
        let size = try location.resourceValues(forKeys: [.fileSizeKey]).fileSize, size > 0, Int64(size) <= limit else {
        throw ModUpdateFailure("The update server did not return a complete bounded download.")
      }
      try FileManager.default.moveItem(at: location, to: destination)
      finish(.success(destination))
    } catch { finish(.failure(error)) }
  }

  func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
    if let error { finish(.failure(error)) }
  }

  private func finish(_ result: Result<URL, Error>) {
    guard let continuation else { return }
    self.continuation = nil
    continuation.resume(with: result)
    session?.finishTasksAndInvalidate(); session = nil
  }
}

private struct ModUpdatePrepared: Sendable {
  let workspace: ModUpdateOwnedDirectory
  let app: URL
  let candidate: ModUpdateCandidate
  let team: String
}

private enum ModUpdateSystem {
  static let bundleID = "com.stfcmod.startrekpatch"
  // Published v2.5.0 macos-provenance.json, selected signing run 46572400529/1.
  static let officialTeam = "TQ48U9ZBBH"

  static func tool(_ executable: String, _ arguments: [String]) throws {
    let process = Process()
    process.executableURL = URL(fileURLWithPath: executable); process.arguments = arguments
    process.environment = LauncherBuildIdentity.gameEnvironment().filter { !$0.key.hasPrefix("DYLD_") }
    process.standardInput = FileHandle.nullDevice; process.standardOutput = FileHandle.nullDevice
    process.standardError = FileHandle.nullDevice
    let exited = DispatchSemaphore(value: 0)
    process.terminationHandler = { _ in exited.signal() }
    try process.run()
    if exited.wait(timeout: .now() + 120) == .timedOut {
      if process.isRunning { process.terminate() }
      var stopped = exited.wait(timeout: .now() + 3) == .success
      if !stopped {
        if process.isRunning { _ = kill(process.processIdentifier, SIGKILL) }
        stopped = exited.wait(timeout: .now() + 3) == .success
      }
      // The termination handler is delivered after Foundation observes/reaps exit.
      // Never block indefinitely when even SIGKILL has not produced an exit observation.
      if stopped { process.waitUntilExit() }
      throw ModUpdateToolFailure(processStillRunning: !stopped)
    }
    process.waitUntilExit()
    guard process.terminationReason == .exit, process.terminationStatus == 0 else {
      throw ModUpdateFailure("macOS rejected the package during \(URL(fileURLWithPath: executable).lastPathComponent) verification.")
    }
  }

  static func info(_ app: URL) throws -> [String: Any] {
    let data = try Data(contentsOf: app.appendingPathComponent("Contents/Info.plist"))
    guard let result = try PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any] else {
      throw ModUpdateFailure("The launcher bundle metadata is missing.")
    }
    return result
  }

  static func signedTeam(_ app: URL) throws -> String {
    var code: SecStaticCode?
    guard SecStaticCodeCreateWithPath(app as CFURL, [], &code) == errSecSuccess, let code else {
      throw ModUpdateFailure("The launcher does not have a usable code signature.")
    }
    let flags = SecCSFlags(rawValue: kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSCheckNestedCode)
    guard SecStaticCodeCheckValidity(code, flags, nil) == errSecSuccess else {
      throw ModUpdateFailure("The launcher signature is invalid. Reinstall a signed release before applying an update.")
    }
    var information: CFDictionary?
    guard SecCodeCopySigningInformation(code, SecCSFlags(rawValue: kSecCSSigningInformation), &information) == errSecSuccess,
      let dictionary = information as? [String: Any], let team = dictionary[kSecCodeInfoTeamIdentifier as String] as? String,
      team.range(of: "^[A-Z0-9]{10}$", options: .regularExpression) != nil,
      dictionary[kSecCodeInfoIdentifier as String] as? String == bundleID else {
      throw ModUpdateFailure("Unsigned or local launcher builds may inspect updates, but cannot replace themselves.")
    }
    try verify(app, team: team)
    return team
  }

  static func verify(_ app: URL, team: String) throws {
    var code: SecStaticCode?; var requirement: SecRequirement?
    let expression = "anchor apple generic and identifier \"\(bundleID)\" and certificate leaf[subject.OU] = \"\(team)\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and notarized"
    guard SecStaticCodeCreateWithPath(app as CFURL, [], &code) == errSecSuccess,
      SecRequirementCreateWithString(expression as CFString, [], &requirement) == errSecSuccess,
      let code, let requirement,
      SecStaticCodeCheckValidity(code, SecCSFlags(rawValue: kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSCheckNestedCode), requirement) == errSecSuccess else {
      throw ModUpdateFailure("The complete launcher is not notarized with the expected developer and bundle identity.")
    }
    // Security.framework above explicitly checks every architecture; use the standard codesign strict pass too.
    try tool("/usr/bin/codesign", ["--verify", "--deep", "--strict", app.path])
  }

  static func validateContents(_ app: URL, candidate: ModUpdateCandidate, team: String) throws {
    let metadata = try info(app)
    guard metadata["CFBundleIdentifier"] as? String == bundleID,
      metadata["STFCReleaseTag"] as? String == candidate.tag,
      metadata["STFCBuildChannel"] as? String == candidate.channel.rawValue,
      metadata["STFCSourceCommit"] as? String == candidate.source,
      metadata["STFCBuildRunID"] as? String == candidate.buildRun else {
      throw ModUpdateFailure("The downloaded app identity does not match the release manifest.")
    }
    for path in ["Contents/MacOS/macOSLauncher", "Contents/stfc-community-mod-loader",
      "Contents/libstfc-community-mod.dylib", "Contents/stfc-profiles"] {
      guard try app.appendingPathComponent(path).resourceValues(forKeys: [.isRegularFileKey]).isRegularFile == true else {
        throw ModUpdateFailure("The downloaded app is missing a required launcher component.")
      }
    }
    let receipt = try String(contentsOf: app.appendingPathComponent("Contents/Resources/notices/profiles/source.txt"), encoding: .utf8)
      .split(whereSeparator: \.isNewline).map(String.init)
    guard receipt == ["Guffawaffle/stfc-profiles", candidate.profilesRevision] else {
      throw ModUpdateFailure("The bundled Profiles component does not match the release manifest.")
    }
    try verify(app, team: team)
  }

  static func hash(_ file: URL) throws -> String {
    let handle = try FileHandle(forReadingFrom: file); defer { try? handle.close() }
    var hash = SHA256()
    while let data = try handle.read(upToCount: 1_048_576), !data.isEmpty { hash.update(data: data) }
    return hash.finalize().map { String(format: "%02x", $0) }.joined()
  }

  static func safeTree(_ app: URL) throws {
    let root = app.resolvingSymlinksInPath().standardizedFileURL.path + "/"
    let keys: Set<URLResourceKey> = [.fileSizeKey, .isRegularFileKey]
    guard let iterator = FileManager.default.enumerator(at: app, includingPropertiesForKeys: Array(keys)) else {
      throw ModUpdateFailure("The downloaded app cannot be inspected.")
    }
    var count = 0; var bytes: Int64 = 0
    for case let child as URL in iterator {
      count += 1
      guard child.resolvingSymlinksInPath().standardizedFileURL.path.hasPrefix(root) else {
        throw ModUpdateFailure("The app contains a link outside its bundle.")
      }
      let values = try child.resourceValues(forKeys: keys)
      if values.isRegularFile == true { bytes += Int64(values.fileSize ?? 0) }
      guard count <= 100_000, bytes <= 2_147_483_648 else { throw ModUpdateFailure("The expanded app exceeds its inspection limit.") }
    }
  }

  static func prepare(_ dmg: URL, candidate: ModUpdateCandidate, team: String) throws -> ModUpdatePrepared {
    var outsideWorkspace = true
    defer { if outsideWorkspace { try? FileManager.default.removeItem(at: dmg) } }
    guard try hash(dmg) == candidate.sha256 else { throw ModUpdateFailure("The downloaded disk image failed its SHA-256 check.") }
    let workspace = try ModUpdateOwnedDirectory(parent: FileManager.default.temporaryDirectory, prefix: "stfc-mod-inspect-")
    let root = workspace.url
    let mount = root.appendingPathComponent("mounted", isDirectory: true)
    var mountIdentity: ModUpdateFileIdentity?
    var detachRequired = false
    var attachSucceeded = false
    var processUncertain = false
    var cleanupFinished = false
    func detachAndConfirm() -> Bool {
      if detachRequired {
        do { try tool("/usr/bin/hdiutil", ["detach", mount.path]) }
        catch { if error is ModUpdateToolFailure { processUncertain = true } }
      }
      guard !processUncertain else { return false }
      if let mountIdentity { return (try? mountIdentity.matches(mount)) == true }
      return !detachRequired
    }
    // This cleanup exists before any attach attempt, including a failed or partially completed attach.
    defer { if !cleanupFinished && detachAndConfirm() { try? workspace.removeIfOwned() } }
    do {
      try FileManager.default.createDirectory(at: mount, withIntermediateDirectories: false)
      mountIdentity = try ModUpdateFileIdentity(mount)
      let image = root.appendingPathComponent("installer.dmg")
      try FileManager.default.moveItem(at: dmg, to: image)
      outsideWorkspace = false
      detachRequired = true
      try tool("/usr/bin/hdiutil", ["attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount.path, image.path])
      attachSucceeded = true
      let mountedApp = mount.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      guard mountedApp.resolvingSymlinksInPath().path == mountedApp.path else {
        throw ModUpdateFailure("The disk image does not contain the expected application.")
      }
      try safeTree(mountedApp)
      try validateContents(mountedApp, candidate: candidate, team: team)
      let copied = root.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      try FileManager.default.copyItem(at: mountedApp, to: copied)
      try validateContents(copied, candidate: candidate, team: team)
      guard detachAndConfirm() else { throw ModUpdateFailure("The disk image could not be confirmed detached.") }
      detachRequired = false
      cleanupFinished = true
      return ModUpdatePrepared(workspace: workspace, app: copied, candidate: candidate, team: team)
    } catch {
      if (error as? ModUpdateToolFailure)?.processStillRunning == true { processUncertain = true }
      // A failed attach can leave DiskImages service work outstanding after hdiutil exits.
      // Attempt detach, but retain the owned mountpoint/image whenever attach did not complete successfully.
      if detachRequired && !attachSucceeded { processUncertain = true }
      let safeToRemove = detachAndConfirm()
      cleanupFinished = true
      if safeToRemove { try? workspace.removeIfOwned(); throw error }
      throw ModUpdateFailure("\(error.localizedDescription) The disk image or tool state is uncertain; working files were kept at \(root.path).")
    }
  }

  static func writableSelf(_ app: URL) throws {
    guard ModUpdateCandidate.supportedInstalledPath(app.path), app.resolvingSymlinksInPath().path == app.path else {
      throw ModUpdateFailure("Move a signed launcher out of the disk image or App Translocation into a writable Applications folder first.")
    }
    let parent = app.deletingLastPathComponent()
    let volume = try parent.resourceValues(forKeys: [.volumeIsReadOnlyKey, .volumeIsLocalKey])
    guard volume.volumeIsReadOnly == false, volume.volumeIsLocal == true,
      FileManager.default.isWritableFile(atPath: parent.path) else {
      throw ModUpdateFailure("The launcher folder is read-only or is not a local writable volume.")
    }
  }

  static func install(_ prepared: ModUpdatePrepared, app: URL, original: ModUpdateFileIdentity,
    originalInfoHash: String, game: URL, target: ModUpdateFileIdentity,
    checkGameClosed: @Sendable () async throws -> Void) async throws -> URL {
    #if PROFILES_PREVIEW
    let reservation = try InstallationReservation.acquire(gameDirectory: game.appendingPathComponent("Contents/MacOS", isDirectory: true), forUpdate: true)
    defer { reservation.release() }
    try writableSelf(app)
    let lockURL = app.deletingLastPathComponent().appendingPathComponent("." + app.lastPathComponent + ".mod-update.lock")
    let descriptor = open(lockURL.path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR)
    guard descriptor >= 0 else { throw ModUpdateFailure("Could not reserve this launcher for replacement.") }
    defer { close(descriptor) }
    guard flock(descriptor, LOCK_EX | LOCK_NB) == 0 else { throw ModUpdateFailure("Another launcher update is active.") }
    guard try original.matches(app), try target.matches(game), try signedTeam(app) == prepared.team,
      try hash(app.appendingPathComponent("Contents/Info.plist")) == originalInfoHash else {
      throw ModUpdateFailure("The launcher or selected installation changed. Check for updates again.")
    }
    try await checkGameClosed()
    let parent = app.deletingLastPathComponent()
    let staging = try ModUpdateOwnedDirectory(parent: parent, prefix: "STFC-Mod-recovery-")
    var retainRecovery = false
    defer { if !retainRecovery { try? staging.removeIfOwned() } }
    let staged = staging.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    try FileManager.default.copyItem(at: prepared.app, to: staged)
    try safeTree(staged)
    try validateContents(staged, candidate: prepared.candidate, team: prepared.team)
    let stagedIdentity = try ModUpdateFileIdentity(staged)
    guard try original.matches(app), try target.matches(game),
      try hash(app.appendingPathComponent("Contents/Info.plist")) == originalInfoHash else {
      throw ModUpdateFailure("The update target changed while staging.")
    }
    try await checkGameClosed()
    try ModUpdateExchange(staged, app)
    // The original now occupies the staged name. Keep this owned directory across success,
    // process interruption, and failed rollback; the normal app path always stays occupied.
    retainRecovery = true
    do {
      guard try original.sameObject(staged), try stagedIdentity.sameObject(app) else {
        throw ModUpdateFailure("The app identities changed during atomic replacement. Recovery files were retained at \(staging.url.path).")
      }
      try validateContents(app, candidate: prepared.candidate, team: prepared.team)
      return staged
    } catch {
      guard try original.sameObject(staged), try stagedIdentity.sameObject(app) else {
        throw ModUpdateFailure("A concurrent app change prevented rollback. Recovery files were retained at \(staging.url.path).")
      }
      try ModUpdateExchange(staged, app)
      guard try original.sameObject(app), try stagedIdentity.sameObject(staged) else {
        throw ModUpdateFailure("Rollback identity could not be confirmed. Recovery files were retained at \(staging.url.path).")
      }
      retainRecovery = false
      throw error
    }
    #else
    throw ModUpdateFailure("This launcher has no installation reservation support. Install a signed Profiles-enabled release to apply updates.")
    #endif
  }
}

@MainActor final class ModUpdateController: ObservableObject {
  @Published private(set) var busy = false
  @Published private(set) var status = "Check manually for a complete launcher update."
  @Published private(set) var progress: Double?
  @Published private(set) var candidate: ModUpdateCandidate?
  @Published private(set) var inspected = false
  @Published private(set) var installed = false
  @Published private(set) var applyProblem = ""
  private var prepared: ModUpdatePrepared?
  private var target: ModUpdateFileIdentity?
  private let app = Bundle.main.bundleURL.standardizedFileURL
  private var original: ModUpdateFileIdentity?
  private var originalInfoHash: String?
  private var trustedTeam: String?
  let channel = (Bundle.main.object(forInfoDictionaryKey: "STFCBuildChannel") as? String).flatMap(ModUpdateChannel.init(rawValue:))
  let installedTag = Bundle.main.object(forInfoDictionaryKey: "STFCReleaseTag") as? String ?? ""

  var canApply: Bool { inspected && !busy && !installed && applyProblem.isEmpty }

  func check(inspectChannel: ModUpdateChannel, gameApp: URL?) async {
    guard !busy, !installed else { return }
    busy = true; defer { busy = false; progress = nil }
    if let prepared { try? prepared.workspace.removeIfOwned() }
    prepared = nil; candidate = nil; inspected = false; applyProblem = ""
    target = gameApp.flatMap { try? ModUpdateFileIdentity($0) }
    status = "Checking \(inspectChannel.rawValue == "pre" ? "Pre" : "Release") mod updates…"
    do {
      let feedURL = URL(string: "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json")!
      let feed = try await metadata(feedURL, limit: 4096)
      let tag = try ModUpdateCandidate.tag(in: feed, channel: inspectChannel)
      let manifestURL = URL(string: "https://github.com/Guffawaffle/stfc-mod/releases/download/\(tag)/release-manifest.json")!
      let update = try ModUpdateCandidate.read(await metadata(manifestURL), tag: tag, channel: inspectChannel)
      if channel == inspectChannel, let current = try? ModUpdateVersion(tag: installedTag, channel: inspectChannel), update.version <= current {
        status = "\(LauncherBuildIdentity.displayVersion) is up to date."
        return
      }
      candidate = update
      do {
        guard channel == inspectChannel, (try? ModUpdateVersion(tag: installedTag, channel: inspectChannel)) != nil else {
          throw ModUpdateFailure("Inspection only: this build has no installed Release/Pre identity for the selected channel.")
        }
        try ModUpdateSystem.writableSelf(app)
        let currentInfo = try ModUpdateSystem.info(app)
        for key in ["STFCReleaseTag", "STFCBuildChannel", "STFCSourceCommit"] {
          guard let actual = currentInfo[key] as? String,
            actual == Bundle.main.object(forInfoDictionaryKey: key) as? String else {
            throw ModUpdateFailure("The installed launcher changed on disk. Reopen it before checking again.")
          }
        }
        original = try ModUpdateFileIdentity(app)
        originalInfoHash = try ModUpdateSystem.hash(app.appendingPathComponent("Contents/Info.plist"))
        trustedTeam = try await Task.detached { try ModUpdateSystem.signedTeam(Bundle.main.bundleURL.standardizedFileURL) }.value
        guard target != nil else { throw ModUpdateFailure("The configured game installation is unavailable. Check again after selecting an installed game.") }
        #if !PROFILES_PREVIEW
        throw ModUpdateFailure("This build has no installation reservation support. Inspection is available; applying is blocked.")
        #endif
      } catch { applyProblem = error.localizedDescription; trustedTeam = nil }
      status = "\(update.tag) is available. Download to verify the complete launcher."
    } catch { status = "Mod update check failed: \(error.localizedDescription)" }
  }

  private func metadata(_ url: URL, limit: Int64 = 131_072) async throws -> Data {
    let file = try await ModUpdateTransfer(limit: limit).fetch(url)
    defer { try? FileManager.default.removeItem(at: file) }
    return try Data(contentsOf: file)
  }

  func download() async {
    guard !busy, !installed, let candidate else { return }
    busy = true; defer { busy = false; progress = nil }
    status = "Downloading \(candidate.tag)…"; progress = 0
    do {
      let file = try await ModUpdateTransfer(limit: 1_073_741_824) { [weak self] value in
        Task { @MainActor in self?.progress = value }
      }.fetch(candidate.downloadURL)
      status = "Verifying download, notarization and bundled components…"; progress = nil
      let team = trustedTeam ?? ModUpdateSystem.officialTeam
      prepared = try await Task.detached { try ModUpdateSystem.prepare(file, candidate: candidate, team: team) }.value
      inspected = true
      status = "\(candidate.tag) verified. Quit the game before installing and reopening the launcher."
    } catch { status = "Mod update download or verification failed: \(error.localizedDescription)" }
  }

  func apply(resolveGame: @escaping @MainActor () throws -> URL) async {
    guard canApply, let prepared, let original, let originalInfoHash, let target else { return }
    busy = true; defer { busy = false }
    status = "Installing verified launcher…"
    do {
      let currentGame = try resolveGame().resolvingSymlinksInPath().standardizedFileURL
      guard try target.matches(currentGame) else { throw ModUpdateFailure("The configured game changed. Check for updates again.") }
      let closed: @Sendable () async throws -> Void = {
        try await MainActor.run {
          let selected = try resolveGame().resolvingSymlinksInPath().standardizedFileURL
          guard try target.matches(selected) else { throw ModUpdateFailure("The selected installation changed while updating.") }
          let gameID = Bundle(url: selected)?.bundleIdentifier
          for running in NSWorkspace.shared.runningApplications {
            if let bundle = running.bundleURL, bundle.resolvingSymlinksInPath().standardizedFileURL.path == selected.path {
              throw ModUpdateFailure("Quit the selected game before applying the mod update.")
            }
            if let executable = running.executableURL, executable.resolvingSymlinksInPath().path.hasPrefix(selected.path + "/") {
              throw ModUpdateFailure("Quit the selected game before applying the mod update.")
            }
            if gameID != nil, running.bundleIdentifier == gameID, running.bundleURL == nil {
              throw ModUpdateFailure("A game process could not be identified safely. Quit it before updating.")
            }
          }
        }
      }
      let currentApp = app
      let backup = try await Task.detached {
        try await ModUpdateSystem.install(prepared, app: currentApp, original: original, originalInfoHash: originalInfoHash,
          game: currentGame, target: target, checkGameClosed: closed)
      }.value
      installed = true
      status = "Installed \(prepared.candidate.tag). Reopen the launcher to use it. Your previous launcher is kept at \(backup.path)."
    } catch { status = "Mod update could not be applied: \(error.localizedDescription)" }
  }

  func reopen() {
    guard installed, !busy else { return }
    let configuration = NSWorkspace.OpenConfiguration(); configuration.createsNewApplicationInstance = true
    NSWorkspace.shared.openApplication(at: app, configuration: configuration) { _, error in
      Task { @MainActor in
        if let error { self.status = "The update is installed. Reopen the launcher manually: \(error.localizedDescription)" }
        else { NSApplication.shared.terminate(nil) }
      }
    }
  }
}

struct ModUpdatePanel: View {
  @Environment(\.dismiss) private var dismiss
  @ObservedObject var update: ModUpdateController
  let gameApp: @MainActor () throws -> URL
  @State private var inspectPre = false
  @State private var confirmApply = false

  var body: some View {
    VStack(alignment: .leading, spacing: 14) {
      Text("Mod update").font(.title2.bold())
      Text("Installed: \(LauncherBuildIdentity.displayVersion)").foregroundStyle(.secondary)
      Text("Updates the complete mod launcher. Game updates use the separate Game update button. Profile data and TOML files stay in their existing folders.")
        .font(.callout).fixedSize(horizontal: false, vertical: true)
      if update.channel == nil {
        Toggle("Inspect the Pre channel", isOn: $inspectPre).disabled(update.busy)
        Text("Local, CI and DEV builds can inspect signed packages. Applying requires an installed signed Release or Pre launcher.").font(.caption).foregroundStyle(.secondary)
      }
      if let candidate = update.candidate { Text("Available: \(candidate.tag)").fontWeight(.semibold) }
      if let value = update.progress { ProgressView(value: value) }
      else if update.busy { ProgressView().controlSize(.small) }
      Text(update.status).textSelection(.enabled).fixedSize(horizontal: false, vertical: true)
        .accessibilityAddTraits(.updatesFrequently)
      if !update.applyProblem.isEmpty { Text(update.applyProblem).font(.caption).foregroundStyle(.secondary) }
      HStack {
        Button("Check now") {
          Task { await update.check(inspectChannel: update.channel ?? (inspectPre ? .pre : .release), gameApp: try? gameApp()) }
        }.disabled(update.busy || update.installed)
        Button("Download & inspect") { Task { await update.download() } }
          .disabled(update.busy || update.candidate == nil || update.inspected || update.installed)
        Button(update.installed ? "Reopen launcher" : "Install update…") {
          if update.installed { update.reopen() } else { confirmApply = true }
        }.disabled(!update.installed && !update.canApply)
        Button("Done") { dismiss() }.disabled(update.busy).keyboardShortcut(.cancelAction)
      }
    }
    .padding(24).frame(width: 560)
    .alert("Install the verified mod update?", isPresented: $confirmApply) {
      Button("Install update") { Task { await update.apply(resolveGame: gameApp) } }
      Button("Cancel", role: .cancel) {}
    } message: {
      Text("Quit the selected game first. The launcher will replace its complete app and keep a backup. Reopen the launcher afterward. Your profile data and TOML files are preserved.")
    }
  }
}
#endif
