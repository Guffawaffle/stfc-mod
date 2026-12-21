// Manual whole-launcher updates. Game updates and profile/configuration data are separate.
import Foundation

enum ModUpdateChannel: String, Codable, Sendable {
  case release, pre
}

enum ModUpdatePreferences {
  #if STFC_UPDATE_CHANNEL_SELECTION
  static let channelSelectionEnabled = true
  #else
  static let channelSelectionEnabled = false
  #endif
  static let channelKey = "launcher.modUpdateChannel"

  static func channel(in defaults: UserDefaults = .standard) -> ModUpdateChannel {
    guard channelSelectionEnabled else { return .release }
    return defaults.string(forKey: channelKey).flatMap(ModUpdateChannel.init(rawValue:)) ?? .release
  }

  static func save(_ channel: ModUpdateChannel, in defaults: UserDefaults = .standard) {
    guard channelSelectionEnabled else { return }
    defaults.set(channel.rawValue, forKey: channelKey)
  }
}

struct ModUpdateFailure: LocalizedError {
  let message: String
  let reason: ModUpdateCheckReport.Reason?
  let code: Int?
  var errorDescription: String? { message }
  init(_ message: String, reason: ModUpdateCheckReport.Reason? = nil, code: Int? = nil) {
    self.message = message; self.reason = reason; self.code = code
  }
}

// Only the current error may contain paths. Never persist or copy the raw message.
struct ModUpdateCheckFailure: LocalizedError {
  enum Step: String, Codable {
    case digest = "Disk image checksum"
    case workspace = "Temporary folder"
    case assess = "Disk image assessment"
    case attach = "Mount disk image"
    case root = "Application path"
    case tree = "Application files"
    case mounted = "Mounted application"
    case copy = "Copy application"
    case copied = "Copied application"
    case detach = "Eject disk image"
  }
  let step: Step
  let cause: Error
  var retainedAt: URL? = nil

  var errorDescription: String? {
    let detail = "\(step.rawValue) · \(cause.localizedDescription)"
    guard let retainedAt else { return detail }
    return detail + " The disk image or tool state is uncertain. Working files were kept at \(retainedAt.path)."
  }

  // A failed attach may have partially mounted the image. Never retry a detach or
  // issue one while another utility may still be using the mount point.
  static func withMountedImage(workspace: URL, assess: () throws -> Void, attach: () throws -> Void,
    inspect: (inout Step) throws -> Void, detach: () throws -> Void) throws {
    var step = Step.assess
    do {
      try assess()
      step = .attach
      try attach()
      step = .root
      try inspect(&step)
      step = .detach
      try detach()
    } catch {
      let uncertain = (error as? ModUpdateFailure)?.reason == .stillRunning
      var retain = uncertain || step == .attach || step == .detach
      if !uncertain && step != .assess && step != .detach {
        do { try detach() } catch { retain = true }
      }
      throw Self(step: step, cause: error, retainedAt: retain ? workspace : nil)
    }
  }
}

// Last failure only. Codes, known version tags and fixed labels survive a manual launcher replacement.
struct ModUpdateCheckReport: Codable, Equatable {
  enum Reason: String, Codable {
    case mismatch = "Checksum mismatch"
    case identity = "Release identity"
    case component = "Required component"
    case permission = "Executable permission"
    case profiles = "Profiles identity"
    case signature = "Signature or notarization (OSStatus)"
    case toolExit = "Tool exit status"
    case toolSignal = "Tool signal"
    case timeout = "Tool timeout"
    case stillRunning = "Tool still running"
    case mountIdentity = "Mount point changed"
    case cocoa = "NSCocoaErrorDomain"
    case posix = "NSPOSIXErrorDomain"
  }
  private static let key = "launcher.lastModVerificationFailure"
  let date: Date
  let runningTag: String?
  let target: String?
  let step: ModUpdateCheckFailure.Step
  let reason: Reason?
  let code: Int?
  let retained: Bool

  init(_ failure: ModUpdateCheckFailure, runningTag: String, target: String?) {
    date = Date()
    self.runningTag = ModUpdateFeedback.safeTag(runningTag)
    self.target = target.flatMap(ModUpdateFeedback.safeTag)
    step = failure.step
    retained = failure.retainedAt != nil
    if let problem = failure.cause as? ModUpdateFailure {
      reason = problem.reason; code = problem.code
    } else {
      let native = failure.cause as NSError
      reason = native.domain == NSCocoaErrorDomain ? .cocoa : native.domain == NSPOSIXErrorDomain ? .posix : nil
      code = reason == nil ? nil : native.code
    }
  }

  func save(in defaults: UserDefaults = .standard) {
    if let data = try? JSONEncoder().encode(self) { defaults.set(data, forKey: Self.key) }
  }

  static func load(in defaults: UserDefaults = .standard) -> Self? {
    guard let data = defaults.data(forKey: key), data.count <= 1024,
      let report = try? JSONDecoder().decode(Self.self, from: data),
      report.runningTag == report.runningTag.flatMap(ModUpdateFeedback.safeTag),
      report.target == report.target.flatMap(ModUpdateFeedback.safeTag) else { return nil }
    return report
  }

  static func clearAfterInstall(_ observed: Self?, in defaults: UserDefaults = .standard) -> Self? {
    // Another launcher may have recorded a later failure while this one was open.
    let current = load(in: defaults)
    guard let observed, current == observed else { return current }
    defaults.removeObject(forKey: key)
    return nil
  }

  var savedSupportText: String {
    "Saved history · Last failed download check · \(date.ISO8601Format())\n" + supportText
  }

  var supportText: String {
    var lines = ["STFC Community Mod · Update", "Phase · Check download", "Step · \(step.rawValue)",
      "Running launcher at failure · \(runningTag ?? "Unknown")", "Target at failure · \(target ?? "Unknown")"]
    if let reason { lines.append("Reason · \(reason.rawValue)" + (code.map { " \($0)" } ?? "")) }
    if retained { lines.append("Working files retained at failure") }
    return lines.joined(separator: "\n")
  }
}

// An installation reservation covers one game. Every game uses the same
// launcher, including during startup before it appears in NSWorkspace.
// Lock an existing file so launching never needs write access to Applications.
func reserveModLauncher(forUpdate: Bool, executable: URL? = Bundle.main.executableURL) throws -> FileHandle {
  guard let executable else {
    throw ModUpdateFailure("Couldn’t locate the running launcher.")
  }
  let handle = try FileHandle(forReadingFrom: executable)
  guard flock(handle.fileDescriptor, (forUpdate ? LOCK_EX : LOCK_SH) | LOCK_NB) == 0 else {
    try? handle.close()
    throw ModUpdateFailure(forUpdate ? "A game is starting or running. Quit it before updating the launcher."
      : "A launcher update is in progress. Wait for it to finish before starting the game.")
  }
  return handle
}

struct ModUpdateFeedback: Equatable {
  enum Stage: String {
    case check = "Check for updates"
    case download = "Download"
    case verify = "Check download"
    case install = "Install"
    case restore = "Restore"
    case reopen = "Reopen launcher"
  }
  let heading: String
  let message: String
  var stage: Stage? = nil
  var target: String? = nil
  var technical: String? = nil
  var errorCode: Int? = nil
  var errorDomain: String? = nil
  var choiceID: String? = nil
  var verification: ModUpdateCheckReport? = nil

  static func completed(release: String, restored: Bool, recoveryWarning: String) -> Self {
    let heading = restored ? "\(release) is restored" : "\(release) is installed"
    let message = recoveryWarning.isEmpty ? "Reopen the launcher to use this version."
      : "Backup history may be incomplete. Check Installation details before reopening the launcher."
    return Self(heading: heading, message: message, technical: recoveryWarning.isEmpty ? nil : recoveryWarning)
  }

  static func failure(_ stage: Stage, target: String? = nil, choiceID: String? = nil, error: Error,
    runningTag: String = "") -> Self {
    let knownTarget = target.flatMap { safeTag($0) }
    let check = (error as? ModUpdateCheckFailure).map { ModUpdateCheckReport($0, runningTag: runningTag, target: knownTarget) }
    let version = knownTarget.map { String($0.dropFirst()) }
    let subject = version ?? "the update"
    let heading: String
    let message: String
    switch stage {
    case .check:
      heading = version.map { "Couldn’t check \($0)" } ?? "Couldn’t check for updates"
      message = "Check again, or browse Official downloads."
    case .download:
      heading = "Couldn’t download \(subject)"
      message = "Try downloading again. If it keeps stopping, use Official downloads."
    case .verify:
      heading = "Couldn’t check the download for \(subject)"
      message = check.map { "Stopped at “\($0.step.rawValue)”. See Installation details." }
        ?? "See Installation details before retrying."
    case .install:
      heading = "Couldn’t finish installing \(subject)"
      message = "Quit all copies of STFC. Check the installation details before trying again."
    case .restore:
      heading = "Couldn’t restore \(version ?? "the saved version")"
      message = "Check the installation details before trying again."
    case .reopen:
      heading = "Open the launcher again"
      message = "Quit this launcher, then open the same STFC Community Mod app in Finder."
    }
    let native = error as NSError
    let domain = [NSURLErrorDomain, NSCocoaErrorDomain, NSPOSIXErrorDomain].contains(native.domain) ? native.domain : nil
    return Self(heading: heading, message: message, stage: stage, target: knownTarget,
      technical: error.localizedDescription, errorCode: domain == nil ? nil : native.code, errorDomain: domain,
      choiceID: choiceID, verification: check)
  }

  func forSelection(_ choice: ModUpdateMaintenanceChoice?) -> Self {
    guard choiceID != choice?.id else { return self }
    if choiceID == nil && stage != nil { return self } // A general check failure still applies.
    switch choice {
    case .published?: return Self(heading: "Version selected", message: "Download the selected version to continue.")
    case .saved?: return Self(heading: "Saved version selected", message: "Restore the selected version when you’re ready.")
    case nil: return Self(heading: "Choose a version", message: "Check for updates or choose a version to install.")
    }
  }

  fileprivate static func safeTag(_ tag: String) -> String? {
    for channel in [ModUpdateChannel.release, .pre] {
      if (try? ModUpdateVersion(tag: tag, channel: channel)) != nil { return tag }
    }
    return nil
  }

  func supportText(runningTag: String) -> String? {
    if let verification { return verification.supportText }
    guard let stage else { return nil }
    var lines = ["STFC Community Mod · Update", "Phase · \(stage.rawValue)"]
    lines.append("Running launcher · \(Self.safeTag(runningTag) ?? "Unknown")")
    if let target, let tag = Self.safeTag(target) { lines.append("Target · \(tag)") }
    if let errorCode, let errorDomain { lines.append("System error · \(errorDomain) \(errorCode)") }
    return lines.joined(separator: "\n")
  }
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
  // Published v2.5.0 macos-provenance.json, selected signing run 46572400529/1.
  static let publisherTeam = "TQ48U9ZBBH"
  let tag: String
  let channel: ModUpdateChannel
  let source: String
  let profilesRevision: String
  let buildRun: String
  let sha256: String
  let version: ModUpdateVersion

  var release: ModUpdateReleaseIdentity {
    ModUpdateReleaseIdentity(tag: tag, channel: channel, source: source,
      profilesRevision: profilesRevision, buildRun: buildRun)
  }

  var downloadURL: URL {
    URL(string: "https://github.com/\(Self.repository)/releases/download/\(tag)/\(Self.asset)")!
  }

  static func releasePageURL(tag: String, channel: ModUpdateChannel?) -> URL? {
    guard let channel, let version = try? ModUpdateVersion(tag: tag, channel: channel), !version.legacy else { return nil }
    return URL(string: "https://github.com/\(repository)/releases/tag/\(tag)")
  }

  static func publishedChannel(tag: String) -> ModUpdateChannel? {
    guard tag.utf8.count <= 64 else { return nil }
    for channel in [ModUpdateChannel.release, .pre] {
      if let version = try? ModUpdateVersion(tag: tag, channel: channel), !version.legacy { return channel }
    }
    return nil
  }

  static func displayTag(_ tag: String, channel: ModUpdateChannel?) -> String {
    channel == .pre && publishedChannel(tag: tag) == .pre ? tag + " · Pre-release" : tag
  }

  static func installedDisplay(tag: String, buildChannel: String?, fallback: String) -> String {
    if buildChannel == "pre" {
      return publishedChannel(tag: tag) == .pre ? displayTag(tag, channel: .pre) : fallback + " · Pre-release test build"
    }
    if buildChannel == "local" || buildChannel == "study" { return fallback + " · Local test build" }
    return fallback
  }

  static let officialDownloadsURL = URL(string: "https://github.com/\(repository)/releases")!

  static func hex(_ value: String, count: Int) -> Bool {
    value.count == count && value.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) }
      && value.contains(where: { $0 != "0" })
  }

  struct Selection: Sendable {
    let tag: String
    let channel: ModUpdateChannel
    let version: ModUpdateVersion
  }

  static func select(in data: Data, subscription: ModUpdateChannel) throws -> Selection {
    try selections(in: data, subscription: subscription)[0]
  }

  static func selections(in data: Data, subscription: ModUpdateChannel) throws -> [Selection] {
    struct Entry: Decodable {
      let tag: String?
      init(from decoder: Decoder) throws { tag = try? decoder.singleValueContainer().decode(String.self) }
    }
    struct Index: Decodable {
      let schema: Int
      let channels: [String: Entry]
      enum CodingKeys: String, CodingKey { case schema, channels, currentChannels }

      init(from decoder: Decoder) throws {
        let values = try decoder.container(keyedBy: CodingKeys.self)
        schema = try values.decode(Int.self, forKey: .schema)
        let legacy = try values.decode([String: Entry].self, forKey: .channels)
        // Only absence permits the legacy table; invalid current metadata must fail.
        channels = values.contains(.currentChannels)
          ? try values.decode([String: Entry].self, forKey: .currentChannels) : legacy
      }
    }
    let index = try JSONDecoder().decode(Index.self, from: data)
    guard index.schema == 1, let stableTag = index.channels["release"]?.tag else {
      throw ModUpdateFailure("The mod update index does not contain a valid Release channel.")
    }
    let stable = Selection(tag: stableTag, channel: .release, version: try ModUpdateVersion(tag: stableTag, channel: .release))
    guard subscription == .pre, let entry = index.channels["pre"] else { return [stable] }
    guard let preTag = entry.tag else { throw ModUpdateFailure("The Pre-release channel is invalid.") }
    guard !preTag.isEmpty else { return [stable] }
    let pre = Selection(tag: preTag, channel: .pre, version: try ModUpdateVersion(tag: preTag, channel: .pre))
    guard pre.version != stable.version else { return [stable] }
    return pre.version > stable.version ? [pre, stable] : [stable, pre]
  }

  @MainActor static func selectUpdate(from selections: [Selection], installedTag: String, installedChannel: ModUpdateChannel?,
    metadata: (URL) async throws -> Data) async throws -> Selection? {
    guard let installedChannel, let installed = try? ModUpdateVersion(tag: installedTag, channel: installedChannel) else {
      throw ModUpdateFailure("The installed launcher has no published version to compare. Choose a signed release in More options.")
    }
    let newer = selections.filter { $0.version > installed }
    guard !newer.isEmpty else { return nil }
    let installedDate = try await publicationDate(tag: installedTag, channel: installedChannel, metadata: metadata)
    var lookupError: Error?
    for candidate in newer {
      do {
        let date = try await publicationDate(tag: candidate.tag, channel: candidate.channel, metadata: metadata)
        // Validated timestamps have the same fixed-width UTC representation.
        if date >= installedDate { return candidate }
      } catch is CancellationError {
        throw CancellationError()
      } catch {
        if lookupError == nil { lookupError = error }
      }
    }
    if let lookupError { throw lookupError }
    return nil
  }

  @MainActor private static func publicationDate(tag: String, channel: ModUpdateChannel,
    metadata: (URL) async throws -> Data) async throws -> String {
    struct Publication: Decodable {
      let tag: String
      let draft: Bool
      let prerelease: Bool
      let publishedAt: String?
      enum CodingKeys: String, CodingKey { case tag = "tag_name", draft, prerelease, publishedAt = "published_at" }
    }
    let url = URL(string: "https://api.github.com/repos/\(repository)/releases/tags/\(tag)")!
    let data = try await metadata(url)
    guard let release = try? JSONDecoder().decode(Publication.self, from: data),
      release.tag == tag, !release.draft, release.prerelease == (channel == .pre),
      let date = release.publishedAt, ModUpdateReleaseHistory.publishedTimestamp(date) else {
      throw ModUpdateFailure("GitHub did not provide a matching publication date for \(tag).")
    }
    return date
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

// Recovery is operational state beside the app, never a setting or a saved profile selection.
// Its data remains untrusted until the native adapter verifies the retained app and
// independently observes the replacement target. It is never shutdown authority.
struct ModUpdateReleaseChoice: Equatable, Identifiable, Sendable {
  let tag: String
  let publishedAt: String
  var recommended: Bool
  var channel: ModUpdateChannel = .release
  var releaseNotes = ""
  var id: String { tag }
}

enum ModUpdateReleaseHistory {
  static let maximumBytes = 8 * 1024 * 1024
  static let pageSize = 100
  static let maximumPages = 10
  static let maximumPublications = pageSize * maximumPages
  static let maximumReleaseNotesBytes = 16 * 1024
  static let missingReleaseNotes = "Release notes aren’t available for this version."

  // GitHub's body is display text, never release identity or installation authority.
  static func boundedReleaseNotes(_ body: String?) -> String {
    guard let body else { return "" }
    var bytes = Array(body.utf8.prefix(maximumReleaseNotesBytes))
    while !bytes.isEmpty && String(bytes: bytes, encoding: .utf8) == nil { bytes.removeLast() }
    let text = (String(bytes: bytes, encoding: .utf8) ?? "")
      .replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n")
    let scalars = text.unicodeScalars.filter { $0 == "\n" || $0 == "\t" || !CharacterSet.controlCharacters.contains($0) }
    return String(String.UnicodeScalarView(scalars)).trimmingCharacters(in: .whitespacesAndNewlines)
  }

  private struct Row: Decodable {
    let draft: Bool
    let prerelease: Bool
    let tag: String?
    let publishedAt: String?
    let invalidPublication: Bool
    let releaseNotes: String
    enum CodingKeys: String, CodingKey { case draft, prerelease, tag = "tag_name", publishedAt = "published_at", body }
    init(from decoder: Decoder) throws {
      let values = try decoder.container(keyedBy: CodingKeys.self)
      draft = try values.decode(Bool.self, forKey: .draft)
      prerelease = try values.decode(Bool.self, forKey: .prerelease)
      tag = try? values.decode(String.self, forKey: .tag)
      publishedAt = try? values.decode(String.self, forKey: .publishedAt)
      releaseNotes = ModUpdateReleaseHistory.boundedReleaseNotes(try? values.decode(String.self, forKey: .body))
      if values.contains(.publishedAt), try !values.decodeNil(forKey: .publishedAt) {
        invalidPublication = publishedAt == nil
      } else { invalidPublication = false }
    }
  }

  struct Pages {
    private var rows: [Row] = []
    private(set) var pageCount = 0
    private(set) var byteCount = 0
    private(set) var complete = false
    private(set) var publishedCount = 0
    private(set) var discoveryNote = ""
    var nextPage: Int { pageCount + 1 }
    var remainingBytes: Int { maximumBytes - byteCount }
    init() {}

    mutating func append(_ data: Data, recommendation: Data? = nil, includePrereleases: Bool = false) throws {
      guard !complete, pageCount < maximumPages, !data.isEmpty, data.count <= remainingBytes else {
        throw ModUpdateFailure("Release history exceeds its supported page or byte bound.")
      }
      let page = try JSONDecoder().decode([Row].self, from: data)
      guard page.count <= pageSize, rows.count + page.count <= maximumPublications else {
        throw ModUpdateFailure("Release history contains too many publications.")
      }
      let combined = rows + page
      let choices = try ModUpdateReleaseHistory.selectRows(combined, recommendation: recommendation,
        allowEmpty: true, includePrereleases: includePrereleases)
      rows = combined
      pageCount += 1
      byteCount += data.count
      // An absent recommendation can be selectable without a date; it is not an observed publication.
      publishedCount = choices.filter { !$0.publishedAt.isEmpty }.count
      if page.count == pageSize {
        if remainingBytes == 0 {
          discoveryNote = "The release search reached its 8 MiB limit. Later pages may contain newer publications; showing available release choices."
        } else if pageCount == maximumPages {
          discoveryNote = "The release search reached its ten-page (1000 publication) limit. Later pages may contain newer publications; showing available release choices."
        }
      }
      complete = page.count < pageSize || pageCount == maximumPages || remainingBytes == 0
    }

    func select(recommendation: Data? = nil, includePrereleases: Bool = false) throws -> [ModUpdateReleaseChoice] {
      do { return try ModUpdateReleaseHistory.selectRows(rows, recommendation: recommendation, includePrereleases: includePrereleases) }
      catch {
        guard !discoveryNote.isEmpty else { throw error }
        throw ModUpdateFailure("\(discoveryNote) \(error.localizedDescription)")
      }
    }
  }

  static func publishedTimestamp(_ value: String) -> Bool {
    let bytes = Array(value.utf8)
    guard bytes.count == 20, bytes[4] == 45, bytes[7] == 45, bytes[10] == 84,
      bytes[13] == 58, bytes[16] == 58, bytes[19] == 90 else { return false }
    func number(_ start: Int, _ count: Int) -> Int? {
      let digits = bytes[start..<(start + count)]
      guard digits.allSatisfy({ (48...57).contains($0) }) else { return nil }
      return digits.reduce(0) { $0 * 10 + Int($1 - 48) }
    }
    guard let year = number(0, 4), year >= 1970, let month = number(5, 2), (1...12).contains(month),
      let day = number(8, 2), day >= 1, let hour = number(11, 2), hour <= 23,
      let minute = number(14, 2), minute <= 59, let second = number(17, 2), second <= 59 else { return false }
    let leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)
    let days = [31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
    return day <= days[month - 1]
  }

  // Release discovery never grants installation authority. Every chosen DMG and
  // app still passes the signed manifest, digest, publisher and notarization checks.
  static func select(_ releases: Data, recommendation: Data? = nil, limit: Int = 5,
    includePrereleases: Bool = false) throws -> [ModUpdateReleaseChoice] {
    guard !releases.isEmpty, releases.count <= maximumBytes else {
      throw ModUpdateFailure("Release history is empty or exceeds its supported bound.")
    }
    let rows = try JSONDecoder().decode([Row].self, from: releases)
    return try selectRows(rows, recommendation: recommendation, limit: limit, includePrereleases: includePrereleases)
  }

  private static func selectRows(_ rows: [Row], recommendation: Data?, limit: Int = 5,
    allowEmpty: Bool = false, includePrereleases: Bool = false) throws -> [ModUpdateReleaseChoice] {
    guard (1...20).contains(limit), rows.count <= maximumPublications else {
      throw ModUpdateFailure("Release history contains too many publications or an invalid selection bound.")
    }
    var recommended = ""
    if let recommendation, !recommendation.isEmpty {
      guard recommendation.count <= 4096 else { throw ModUpdateFailure("The release recommendation is oversized.") }
      let selection = try ModUpdateCandidate.select(in: recommendation, subscription: .release)
      guard !selection.version.legacy else { throw ModUpdateFailure("The release recommendation is not a supported stable release.") }
      recommended = selection.tag
    }
    var unique: [String: ModUpdateReleaseChoice] = [:]
    for row in rows {
      if row.draft || (row.prerelease && !includePrereleases) {
        guard recommended.isEmpty || row.tag != recommended else {
          throw ModUpdateFailure("The recommended release is not published as a stable release.")
        }
        continue
      }
      guard let tag = row.tag else { throw ModUpdateFailure("Release history contains a missing or invalid tag.") }
      if tag == recommended && row.prerelease { throw ModUpdateFailure("The recommended release is not published as a stable release.") }
      guard let channel = ModUpdateCandidate.publishedChannel(tag: tag), (channel == .pre) == row.prerelease else { continue }
      guard !row.invalidPublication else { throw ModUpdateFailure("Release history contains an invalid publication date.") }
      guard let publishedAt = row.publishedAt else {
        if tag == recommended { throw ModUpdateFailure("The recommended release has no publication date.") }
        continue
      }
      guard publishedTimestamp(publishedAt) else { throw ModUpdateFailure("Release history contains an invalid UTC publication date.") }
      if let prior = unique[tag], prior.publishedAt != publishedAt {
        throw ModUpdateFailure("Release history contains conflicting publication dates for one release.")
      }
      unique[tag] = ModUpdateReleaseChoice(tag: tag, publishedAt: publishedAt,
        recommended: tag == recommended && ModUpdateMaintenanceChoice.canRecommend(tag: tag, channel: channel),
        channel: channel, releaseNotes: row.releaseNotes)
    }
    let sorted = unique.values.sorted {
      if $0.publishedAt != $1.publishedAt { return $0.publishedAt > $1.publishedAt }
      return (try! ModUpdateVersion(tag: $0.tag, channel: $0.channel)) > (try! ModUpdateVersion(tag: $1.tag, channel: $1.channel))
    }
    var result = Array(sorted.prefix(limit))
    if !recommended.isEmpty, !result.contains(where: { $0.tag == recommended }) {
      result.append(unique[recommended] ?? ModUpdateReleaseChoice(tag: recommended, publishedAt: "",
        recommended: ModUpdateMaintenanceChoice.canRecommend(tag: recommended, channel: .release)))
    }
    guard allowEmpty || !result.isEmpty else { throw ModUpdateFailure("No published stable releases or recommendation are available.") }
    return result
  }
}

struct ModMaintenanceCommand: Equatable, Sendable {
  enum Action: String, Sendable { case status = "--status", check = "--check", releases = "--releases", update = "--update", reinstall = "--reinstall" }
  let action: Action
  let gamePath: String
  let tag: String?
  let json: Bool
  let includePrereleases: Bool

  static func parse(_ arguments: [String]) throws -> Self {
    guard arguments.first == "--mod-maintenance", arguments.count <= 8,
      arguments.allSatisfy({ $0.utf8.count <= 4096 && !$0.contains("\0") && !$0.contains("\n") && !$0.contains("\r") }) else {
      throw ModUpdateFailure("Use --mod-maintenance --status|--check|--releases [--include-prereleases]|--update|--reinstall vX.Y.Z[-rc.N] --game /absolute/Game.app [--json].")
    }
    var action: Action?, game: String?, tag: String?, json = false, includePrereleases = false
    var index = 1
    while index < arguments.count {
      let value = arguments[index]
      if value == "--game" {
        guard game == nil, index + 1 < arguments.count else { throw ModUpdateFailure("Supply --game once with an absolute game app path.") }
        index += 1; game = arguments[index]
      } else if value == "--json" {
        guard !json else { throw ModUpdateFailure("Do not repeat --json.") }
        json = true
      } else if value == "--include-prereleases" {
        guard !includePrereleases else { throw ModUpdateFailure("Do not repeat --include-prereleases.") }
        includePrereleases = true
      } else if let requested = Action(rawValue: value) {
        guard action == nil else { throw ModUpdateFailure("Choose one maintenance action.") }
        action = requested
        if requested == .reinstall {
          guard index + 1 < arguments.count else { throw ModUpdateFailure("Choose the Release or Pre tag to reinstall.") }
          index += 1; tag = arguments[index]
          guard let tag, ModUpdateCandidate.publishedChannel(tag: tag) != nil else {
            throw ModUpdateFailure("Reinstall requires a canonical Release or Pre tag such as v2.8.0 or v2.9.0-rc.1.")
          }
        }
      } else { throw ModUpdateFailure("Unknown maintenance argument: \(value)") }
      index += 1
    }
    guard let action, let game, ModUpdateRecoveryRecord.safePath(game), game.hasSuffix(".app") else {
      throw ModUpdateFailure("An action and explicit absolute --game app path are required.")
    }
    guard !includePrereleases || action == .releases else {
      throw ModUpdateFailure("--include-prereleases is only valid with --releases. An explicit RC reinstall selects its own channel.")
    }
    return Self(action: action, gamePath: game, tag: tag, json: json,
      includePrereleases: includePrereleases || tag.flatMap { ModUpdateCandidate.publishedChannel(tag: $0) } == .pre)
  }
}

struct ModUpdateReleaseIdentity: Codable, Equatable, Sendable {
  let tag: String
  let channel: ModUpdateChannel
  let source: String
  let profilesRevision: String
  let buildRun: String

  func validate() throws {
    let version = try ModUpdateVersion(tag: tag, channel: channel)
    guard tag.count <= 80, !version.legacy,
      ModUpdateCandidate.hex(source, count: 40), ModUpdateCandidate.hex(profilesRevision, count: 40),
      !buildRun.isEmpty, buildRun.utf8.allSatisfy({ (48...57).contains($0) }),
      buildRun.first != "0", UInt64(buildRun) != nil else {
      throw ModUpdateFailure("The retained release identity is invalid.")
    }
  }
}

struct ModUpdateFileIdentity: Codable, Equatable, Sendable {
  let path: String
  let device: UInt64
  let inode: UInt64
}

struct ModUpdateStoredApp: Codable, Equatable, Sendable {
  let identity: ModUpdateFileIdentity
  let release: ModUpdateReleaseIdentity
  let sha256: String
}

struct ModUpdateRecoveryRecord: Codable, Equatable, Sendable {
  static let maximumBytes = 65_536
  let schema: Int
  let repository: String
  let game: ModUpdateFileIdentity
  let current: ModUpdateStoredApp
  let previous: ModUpdateStoredApp?
  let recoveryDirectory: String
  let team: String

  static func safePath(_ path: String) -> Bool {
    path.hasPrefix("/") && path.utf8.count <= 4096 && !path.contains("\0") && !path.contains("\r") && !path.contains("\n")
      && !path.split(separator: "/", omittingEmptySubsequences: false).contains(where: { $0 == "." || $0 == ".." })
  }

  static func recoveryName(_ name: String) -> Bool {
    let prefix = "STFC-Mod-recovery-"
    return name.hasPrefix(prefix) && UUID(uuidString: String(name.dropFirst(prefix.count))) != nil
      && !name.contains("/") && !name.contains("\0")
  }

  func validate(appPath: String, gamePath: String) throws {
    guard schema == 1, repository == ModUpdateCandidate.repository,
      Self.safePath(appPath), ModUpdateCandidate.supportedInstalledPath(appPath),
      Self.safePath(gamePath), current.identity.path == appPath, game.path == gamePath,
      current.identity.inode != 0, game.inode != 0,
      ModUpdateCandidate.hex(current.sha256, count: 64), Self.recoveryName(recoveryDirectory),
      team == ModUpdateCandidate.publisherTeam else {
      throw ModUpdateFailure("The previous-version record does not match this app and installation.")
    }
    try current.release.validate()
    if let previous {
      let expected = URL(fileURLWithPath: appPath).deletingLastPathComponent()
        .appendingPathComponent(recoveryDirectory, isDirectory: true)
        .appendingPathComponent("STFC Community Mod.app", isDirectory: true).path
      guard previous.identity.path == expected, previous.identity.inode != 0,
        previous.identity.device == current.identity.device,
        ModUpdateCandidate.hex(previous.sha256, count: 64) else {
        throw ModUpdateFailure("The retained version is not compatible with this installation.")
      }
      try previous.release.validate()
    }
  }

  static func read(_ data: Data, appPath: String, gamePath: String) throws -> Self {
    guard !data.isEmpty, data.count <= maximumBytes else { throw ModUpdateFailure("The recovery record exceeds its size limit.") }
    let result = try JSONDecoder().decode(Self.self, from: data)
    try result.validate(appPath: appPath, gamePath: gamePath)
    return result
  }
}

struct ModUpdateRecoveryChoice: Equatable, Identifiable, Sendable {
  let current: ModUpdateFileIdentity
  let currentSha256: String
  let game: ModUpdateFileIdentity
  let backup: ModUpdateStoredApp
  let team: String
  var tag: String { backup.release.tag }
  var id: String { backup.identity.path + ":" + backup.sha256 }

  // Inputs are newest transaction first. Prefer the verified predecessor, but
  // an identical repair must not hide a distinct rollback.
  static func ordered(_ choices: [Self], currentSha256: String, recorded: ModUpdateStoredApp? = nil) -> [Self] {
    let preferred = choices.first { $0.backup == recorded }
    if let preferred, preferred.backup.sha256 != currentSha256 { return [preferred] }
    let latest = choices.first { $0.backup.sha256 != currentSha256 } ?? preferred ?? choices.first
    return latest.map { [$0] } ?? []
  }

  static func previousToRetain(currentSha256: String, replaced: ModUpdateStoredApp?,
    retained: ModUpdateStoredApp?) -> ModUpdateStoredApp? {
    // Inputs have already passed full publisher/content verification. This only
    // chooses which observed backup to describe; it does not authorize restore.
    if let replaced, replaced.sha256 != currentSha256 { return replaced }
    if let retained, retained.sha256 != currentSha256 { return retained }
    return replaced
  }
}

// One presentation choice keeps published downloads distinct from observed local
// backups. Labels and ordering never authorize an installation or a restore.
enum ModUpdateMaintenanceChoice: Equatable, Identifiable, Sendable {
  case published(ModUpdateReleaseChoice)
  case saved(ModUpdateRecoveryChoice)

  static let firstUnifiedStable = try! ModUpdateVersion(tag: "v2.9.0", channel: .release)
  static func canRecommend(tag: String, channel: ModUpdateChannel) -> Bool {
    guard channel == .release, let version = try? ModUpdateVersion(tag: tag, channel: channel) else { return false }
    return version >= firstUnifiedStable
  }
  static func usesOlderLauncher(tag: String, channel: ModUpdateChannel) -> Bool {
    guard let version = try? ModUpdateVersion(tag: tag, channel: channel) else { return false }
    // The v2.9.0 release candidates already contain the unified launcher.
    return version.legacy || version.numbers.lexicographicallyPrecedes(firstUnifiedStable.numbers)
  }
  static func publishedID(tag: String, channel: ModUpdateChannel) -> String {
    "release:" + channel.rawValue + ":" + tag
  }
  var id: String {
    switch self {
    case .published(let release): return Self.publishedID(tag: release.tag, channel: release.channel)
    case .saved(let backup): return "saved:" + backup.id
    }
  }
  var tag: String {
    switch self {
    case .published(let release): return release.tag
    case .saved(let backup): return backup.tag
    }
  }
  var channel: ModUpdateChannel {
    switch self {
    case .published(let release): return release.channel
    case .saved(let backup): return backup.backup.release.channel
    }
  }
  var label: String {
    let version = ModUpdateCandidate.displayTag(tag, channel: channel)
    switch self {
    case .published(let release): return version + (release.recommended ? " · Recommended" : "")
    case .saved(let backup):
      return version + " · Saved on this Mac · Build " + backup.backup.release.buildRun
        + " · " + String(backup.backup.sha256.prefix(8))
    }
  }
  var publishedNotes: String? {
    guard case .published(let release) = self, !release.releaseNotes.isEmpty else { return nil }
    return release.releaseNotes
  }
  var sourceText: String {
    switch self {
    case .published(let release):
      return release.publishedAt.isEmpty ? "Published release"
        : "Published: " + release.publishedAt
    case .saved: return "Signed backup on this Mac · no download needed."
    }
  }
  func actionLabel(installedTag: String, installedChannel: ModUpdateChannel?) -> String {
    if case .saved = self { return "Restore from this Mac" }
    guard let installedChannel,
      let current = try? ModUpdateVersion(tag: installedTag, channel: installedChannel),
      let selected = try? ModUpdateVersion(tag: tag, channel: channel) else { return "Install" }
    if selected < current { return "Install older version" }
    return selected == current ? "Reinstall" : "Update"
  }
  static func available(releases: [ModUpdateReleaseChoice], backups: [ModUpdateRecoveryChoice],
    includePrereleases: Bool, checkedUpdate: ModUpdateReleaseChoice? = nil) -> [Self] {
    let checkedID = checkedUpdate.map { publishedID(tag: $0.tag, channel: $0.channel) }
    var published = releases.map { release -> Self in
      var choice = release
      choice.recommended = choice.recommended && canRecommend(tag: choice.tag, channel: choice.channel)
      return .published(choice)
    }
    if let checkedUpdate, !published.contains(where: { $0.id == checkedID }) {
      published.append(.published(checkedUpdate))
    }
    return (published + backups.map(Self.saved))
      .filter { includePrereleases || $0.channel != .pre || $0.id == checkedID }
  }

  static func selected(in choices: [Self], historyID: String, checkedUpdate: ModUpdateReleaseChoice?) -> Self? {
    if !historyID.isEmpty { return choices.first { $0.id == historyID } }
    guard let checkedUpdate else { return nil }
    let id = publishedID(tag: checkedUpdate.tag, channel: checkedUpdate.channel)
    return choices.first { $0.id == id }
  }
}

// Install and restore replace the launcher shared by every profile and game copy.
func modUpdateRequiresQuit(game: URL, gameID: String?, bundle: URL?, bundleID: String?, executable: URL?) -> Bool {
  if let gameID, !gameID.isEmpty, gameID == bundleID { return true }
  if bundle?.resolvingSymlinksInPath().standardizedFileURL.path == game.path { return true }
  guard let executable else { return false }
  let path = executable.resolvingSymlinksInPath().path
  return path.hasPrefix(game.path + "/") || path.hasSuffix("/Contents/MacOS/Star Trek Fleet Command")
}

#if os(macOS)
import AppKit
import Combine
import CryptoKit
import Darwin
import Security
import SwiftUI
#endif

extension ModUpdateFileIdentity {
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
  fileprivate let identity: ModUpdateFileIdentity

  init(parent: URL, prefix: String) throws {
    let directory = parent.appendingPathComponent(prefix + UUID().uuidString, isDirectory: true)
    guard mkdir(directory.path, S_IRWXU) == 0 else {
      let code = Int(errno)
      throw ModUpdateFailure("Could not create a private update working folder.", reason: .posix, code: code)
    }
    url = directory
    identity = try ModUpdateFileIdentity(directory)
  }

  func removeIfOwned() throws {
    guard try identity.matches(url) else { return }
    try FileManager.default.removeItem(at: url)
  }
}

#if os(macOS)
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

// URLSession writes to disk off the UI thread. A serial delegate enforces hard byte limits, including unknown lengths.
final class ModUpdateTransfer: NSObject, URLSessionDownloadDelegate, @unchecked Sendable {
  private var continuation: CheckedContinuation<URL, Error>?
  private var session: URLSession?
  private let limit: Int64
  private let progress: @Sendable (Double) -> Void
  private let queue: OperationQueue = {
    let queue = OperationQueue(); queue.maxConcurrentOperationCount = 1; return queue
  }()
  // Registration, cancellation and delegate completion all run on this one queue.
  private var cancelled = false, terminal = false
  private let destination = FileManager.default.temporaryDirectory.appendingPathComponent("stfc-mod-download-" + UUID().uuidString)

  init(limit: Int64, progress: @escaping @Sendable (Double) -> Void = { _ in }) {
    self.limit = limit; self.progress = progress
  }

  static func allowed(_ url: URL?) -> Bool {
    guard let url, url.scheme == "https", url.user == nil, url.password == nil,
      url.port == nil || url.port == 443 else { return false }
    return ["raw.githubusercontent.com", "api.github.com", "github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"].contains(url.host ?? "")
  }

  func fetch(_ url: URL) async throws -> URL {
    guard Self.allowed(url) else { throw ModUpdateFailure("The download URL is not an approved HTTPS endpoint.") }
    return try await withCheckedThrowingContinuation { continuation in
      queue.addOperation {
        guard !self.cancelled, !self.terminal else {
          continuation.resume(throwing: CancellationError()); return
        }
        self.continuation = continuation
        let configuration = URLSessionConfiguration.ephemeral
        configuration.timeoutIntervalForRequest = 60
        configuration.timeoutIntervalForResource = 900
        let session = URLSession(configuration: configuration, delegate: self, delegateQueue: self.queue)
        self.session = session
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData)
        request.setValue("STFC-Community-Mod-Launcher", forHTTPHeaderField: "User-Agent")
        session.downloadTask(with: request).resume()
      }
    }
  }

  func cancel() {
    queue.addOperation {
      guard !self.terminal else { return } // A completed file already belongs to the awaiting caller.
      self.cancelled = true
      self.finish(.failure(CancellationError()))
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
    terminal = true
    self.continuation = nil
    continuation.resume(with: result)
    switch result {
    case .success: session?.finishTasksAndInvalidate()
    case .failure: session?.invalidateAndCancel()
    }
    session = nil
  }
}
#endif

struct ModUpdatePrepared: Sendable {
  let workspace: ModUpdateOwnedDirectory
  let app: URL
  let release: ModUpdateReleaseIdentity
  let team: String
  let recoveryChoice: ModUpdateRecoveryChoice?
}

struct ModUpdateInstallResult: Sendable {
  let backup: URL
  let installedIdentity: ModUpdateFileIdentity
  let recoveryWarning: String

  // Launch Services can report either path for a launcher open during the swap.
  func containsLauncher(at bundle: URL?) -> Bool {
    guard let path = bundle?.resolvingSymlinksInPath().standardizedFileURL.path else { return false }
    return path == installedIdentity.path || path == backup.resolvingSymlinksInPath().standardizedFileURL.path
  }
}

// AppKit can cancel a quit. Only the will-terminate callback can consume this request,
// while terminate(_:) is on the stack. A later ordinary Quit must never reopen the app.
final class ModUpdateReopen {
  private var pending: ModUpdateFileIdentity?
  private var handedOff = false

  func request(app: URL, installed: ModUpdateFileIdentity, quit: () -> Void) throws {
    guard pending == nil, !handedOff else { return }
    guard try installed.matches(app) else {
      throw ModUpdateFailure("The launcher changed after installation.")
    }
    pending = installed
    quit()
    if pending != nil {
      pending = nil
      throw ModUpdateFailure("The launcher did not quit. No other copy was started.")
    }
  }

  func willTerminate(open: (URL) throws -> Void) throws {
    guard let installed = pending else { return }
    pending = nil
    handedOff = true
    let app = URL(fileURLWithPath: installed.path, isDirectory: true)
    guard try installed.matches(app) else {
      throw ModUpdateFailure("The launcher changed before it could reopen.")
    }
    try open(app)
  }
}

struct ModUpdateDiskObservation: Codable, Sendable {
  var state = "unavailable"
  var tag = ""
  var source = ""
  var sha256 = ""
  var signedPublisher = false
  var restoreAvailable = false
  var details = ""
}

enum ModUpdateSystem {
  static let bundleID = "com.stfcmod.startrekpatch"
  static let officialTeam = ModUpdateCandidate.publisherTeam

  // A system temp directory may have an aliased ancestor. Only resolve that
  // parent, never the bundle supplied by the disk image.
  static func inspectionWorkspace(in parent: URL = FileManager.default.temporaryDirectory) throws -> ModUpdateOwnedDirectory {
    try ModUpdateOwnedDirectory(parent: parent.resolvingSymlinksInPath(), prefix: "stfc-mod-inspect-")
  }

  static func mountedApplication(in mount: URL) throws -> URL {
    let app = mount.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    var attributes = stat()
    guard lstat(app.path, &attributes) == 0 else {
      let code = Int(errno)
      throw ModUpdateFailure("Could not inspect the application on the disk image.", reason: .posix, code: code)
    }
    guard attributes.st_mode & S_IFMT == S_IFDIR,
      app.resolvingSymlinksInPath().path == app.path else {
      throw ModUpdateFailure("The disk image does not contain the expected application.")
    }
    return app
  }

  #if os(macOS)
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
      throw stopped
        ? ModUpdateFailure("A macOS verification tool timed out and was stopped. Try again.", reason: .timeout)
        : ModUpdateFailure("A macOS verification tool did not stop after termination.", reason: .stillRunning)
    }
    process.waitUntilExit()
    guard process.terminationReason == .exit, process.terminationStatus == 0 else {
      throw ModUpdateFailure("macOS rejected the package during \(URL(fileURLWithPath: executable).lastPathComponent) verification.",
        reason: process.terminationReason == .exit ? .toolExit : .toolSignal, code: Int(process.terminationStatus))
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
    guard team == officialTeam else { throw ModUpdateFailure("The launcher publisher is not the recognized update publisher.") }
    try verify(app, team: team)
    return team
  }

  // Explicit repair authenticates the running host separately from damaged bundle
  // resources. This does not relax validation of any app we install or execute.
  static func runningPublisher(_ app: URL) throws -> String {
    var code: SecCode?; var requirement: SecRequirement?
    let expression = "anchor apple generic and identifier \"\(bundleID)\" and certificate leaf[subject.OU] = \"\(officialTeam)\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and notarized"
    guard SecCodeCopySelf([], &code) == errSecSuccess, let code,
      SecRequirementCreateWithString(expression as CFString, [], &requirement) == errSecSuccess, let requirement,
      SecCodeCheckValidity(code, [], requirement) == errSecSuccess else {
      throw ModUpdateFailure("Repair requires a running signed launcher from the recognized publisher.")
    }
    var staticCode: SecStaticCode?; var information: CFDictionary?
    guard SecCodeCopyStaticCode(code, [], &staticCode) == errSecSuccess, let staticCode,
      SecCodeCopySigningInformation(staticCode, SecCSFlags(rawValue: kSecCSSigningInformation), &information) == errSecSuccess,
      let dictionary = information as? [String: Any],
      dictionary[kSecCodeInfoTeamIdentifier as String] as? String == officialTeam,
      dictionary[kSecCodeInfoIdentifier as String] as? String == bundleID,
      let executable = dictionary[kSecCodeInfoMainExecutable as String] as? URL,
      executable.resolvingSymlinksInPath().standardizedFileURL
        == app.appendingPathComponent("Contents/MacOS/macOSLauncher").standardizedFileURL,
      Bundle.main.bundleURL.standardizedFileURL == app else {
      throw ModUpdateFailure("The running repair host does not match the selected launcher path.")
    }
    return officialTeam
  }

  static func baselinePublisher(_ app: URL, explicitRepair: Bool) throws -> String {
    if explicitRepair { return try runningPublisher(app) }
    return try signedTeam(app)
  }

  static func verify(_ app: URL, team: String) throws {
    var code: SecStaticCode?; var requirement: SecRequirement?
    let expression = "anchor apple generic and identifier \"\(bundleID)\" and certificate leaf[subject.OU] = \"\(team)\" and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and notarized"
    func check(_ status: OSStatus) throws {
      guard status == errSecSuccess else {
        throw ModUpdateFailure("The launcher signature or notarization check failed (OSStatus \(status)).",
          reason: .signature, code: Int(status))
      }
    }
    try check(SecStaticCodeCreateWithPath(app as CFURL, [], &code))
    try check(SecRequirementCreateWithString(expression as CFString, [], &requirement))
    guard let code, let requirement else {
      throw ModUpdateFailure("The launcher signature could not be inspected.", reason: .signature)
    }
    let flags = SecCSFlags(rawValue: kSecCSStrictValidate | kSecCSCheckAllArchitectures | kSecCSCheckNestedCode)
    try check(SecStaticCodeCheckValidity(code, flags, requirement))
    // Security.framework above explicitly checks every architecture; use the standard codesign strict pass too.
    try tool("/usr/bin/codesign", ["--verify", "--deep", "--strict", app.path])
  }

  static func validateContents(_ app: URL, candidate: ModUpdateCandidate, team: String) throws {
    try validateContents(app, release: candidate.release, team: team)
  }

  static func validateContents(_ app: URL, release: ModUpdateReleaseIdentity, team: String) throws {
    try release.validate()
    let metadata = try info(app)
    guard metadata["CFBundleIdentifier"] as? String == bundleID,
      metadata["STFCReleaseTag"] as? String == release.tag,
      metadata["STFCBuildChannel"] as? String == release.channel.rawValue,
      metadata["STFCSourceCommit"] as? String == release.source,
      metadata["STFCBuildRunID"] as? String == release.buildRun else {
      throw ModUpdateFailure("The downloaded app identity does not match the release manifest.", reason: .identity)
    }
    for path in ["Contents/MacOS/macOSLauncher", "Contents/stfc-community-mod-loader",
      "Contents/libstfc-community-mod.dylib", "Contents/stfc-profiles"] {
      guard try app.appendingPathComponent(path).resourceValues(forKeys: [.isRegularFileKey]).isRegularFile == true else {
        throw ModUpdateFailure("The downloaded app is missing a required launcher component.", reason: .component)
      }
    }
    for path in ["Contents/MacOS/macOSLauncher", "Contents/stfc-community-mod-loader", "Contents/stfc-profiles"] {
      guard FileManager.default.isExecutableFile(atPath: app.appendingPathComponent(path).path) else {
        throw ModUpdateFailure("A required launcher component is not executable.", reason: .permission)
      }
    }
    guard try profilesRevision(app) == release.profilesRevision else {
      throw ModUpdateFailure("The bundled Profiles component does not match the release manifest.", reason: .profiles)
    }
    try verify(app, team: team)
  }

  static func hash(_ file: URL) throws -> String {
    let handle = try FileHandle(forReadingFrom: file); defer { try? handle.close() }
    var hash = SHA256()
    while let data = try handle.read(upToCount: 1_048_576), !data.isEmpty { hash.update(data: data) }
    return hash.finalize().map { String(format: "%02x", $0) }.joined()
  }

  static func digest(_ data: Data) -> String {
    SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
  }

  static func profilesRevision(_ app: URL) throws -> String {
    let receipt = try FileHandle(forReadingFrom: app.appendingPathComponent("Contents/Resources/notices/profiles/source.txt"))
    defer { try? receipt.close() }
    let data = try receipt.read(upToCount: 1025) ?? Data()
    guard data.count <= 1024, let text = String(data: data, encoding: .utf8) else {
      throw ModUpdateFailure("The bundled Profiles identity is unavailable or too large.", reason: .profiles)
    }
    let lines = text.split(whereSeparator: \.isNewline).map(String.init)
    guard lines.count == 2, lines[0] == "Guffawaffle/stfc-profiles" else {
      throw ModUpdateFailure("The bundled Profiles identity is invalid.", reason: .profiles)
    }
    return lines[1]
  }

  static func installedRelease(_ app: URL, team: String) throws -> ModUpdateReleaseIdentity {
    guard team == officialTeam else { throw ModUpdateFailure("The previous app has no recognized release publisher.") }
    try verify(app, team: team)
    let metadata = try info(app)
    guard let tag = metadata["STFCReleaseTag"] as? String,
      let channelText = metadata["STFCBuildChannel"] as? String,
      let channel = ModUpdateChannel(rawValue: channelText),
      let source = metadata["STFCSourceCommit"] as? String,
      let run = metadata["STFCBuildRunID"] as? String else {
      throw ModUpdateFailure("The previous app is not an identified signed Release or Pre build.")
    }
    let release = ModUpdateReleaseIdentity(tag: tag, channel: channel, source: source,
      profilesRevision: try profilesRevision(app), buildRun: run)
    try validateContents(app, release: release, team: team)
    return release
  }

  static func observeInstalled(_ app: URL, game: URL) -> ModUpdateDiskObservation {
    var result = ModUpdateDiskObservation()
    do {
      _ = try ModUpdateFileIdentity(app)
      _ = try ModUpdateFileIdentity(game)
      result.sha256 = try bundleHash(app)
      result.state = "unrecognized"
      let team = try signedTeam(app)
      result.signedPublisher = true
      result.state = "signed"
      let release = try installedRelease(app, team: team)
      result.tag = release.tag; result.source = release.source
      result.details = "Installed: \(ModUpdateCandidate.displayTag(release.tag, channel: release.channel)). This launcher’s signature and contents have been checked."
    } catch { result.details = error.localizedDescription }
    result.restoreAvailable = (try? recovery(app, game: game)) != nil
    if result.restoreAvailable && !result.signedPublisher {
      result.details += " A signed backup is available to restore."
    } else if !result.restoreAvailable {
      result.details += " No usable local backup was found. You can reinstall a signed release."
    }
    return result
  }

  // Signature validation covers executable/resource seals; this deterministic digest also binds
  // the retained bundle bytes and link names to the exact successful transaction.
  static func bundleHash(_ app: URL) throws -> String {
    try safeTree(app)
    let root = app.standardizedFileURL.path + "/"
    let keys: Set<URLResourceKey> = [.isRegularFileKey, .isDirectoryKey, .isSymbolicLinkKey, .fileSizeKey]
    guard let iterator = FileManager.default.enumerator(at: app, includingPropertiesForKeys: Array(keys)) else {
      throw ModUpdateFailure("The retained app could not be hashed.")
    }
    let children = iterator.compactMap { $0 as? URL }.sorted { $0.path < $1.path }
    guard children.count <= 100_000 else { throw ModUpdateFailure("The retained app has too many entries.") }
    var hash = SHA256(); var bytes: Int64 = 0
    for child in children {
      guard child.path.hasPrefix(root) else { throw ModUpdateFailure("The retained bundle path escaped its root.") }
      let relative = String(child.path.dropFirst(root.count))
      let values = try child.resourceValues(forKeys: keys)
      if values.isSymbolicLink == true {
        let destination = try FileManager.default.destinationOfSymbolicLink(atPath: child.path)
        hash.update(data: Data(("L\0" + relative + "\0" + destination + "\0").utf8))
      } else if values.isDirectory == true {
        hash.update(data: Data(("D\0" + relative + "\0").utf8))
      } else if values.isRegularFile == true, let size = values.fileSize {
        bytes += Int64(size)
        guard bytes <= 2_147_483_648 else { throw ModUpdateFailure("The retained app exceeds its hashing limit.") }
        hash.update(data: Data(("F\0" + relative + "\0" + String(size) + "\0").utf8))
        let file = try FileHandle(forReadingFrom: child)
        defer { try? file.close() }
        var read: Int64 = 0
        while let data = try file.read(upToCount: 1_048_576), !data.isEmpty {
          read += Int64(data.count)
          guard read <= Int64(size) else { throw ModUpdateFailure("A retained file changed while hashing.") }
          hash.update(data: data)
        }
        guard read == Int64(size) else { throw ModUpdateFailure("A retained file changed while hashing.") }
      } else { throw ModUpdateFailure("The retained app contains an unsupported entry.") }
    }
    return hash.finalize().map { String(format: "%02x", $0) }.joined()
  }

  static func recoveryURL(_ app: URL) -> URL {
    app.deletingLastPathComponent().appendingPathComponent("." + app.lastPathComponent + ".mod-update-" + String(geteuid()) + ".json")
  }

  static func readRecoveryData(_ url: URL) throws -> Data {
    let descriptor = open(url.path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)
    guard descriptor >= 0 else { throw ModUpdateFailure("No previous verified version is recorded for this app.") }
    defer { close(descriptor) }
    var attributes = stat()
    guard fstat(descriptor, &attributes) == 0, attributes.st_mode & S_IFMT == S_IFREG,
      attributes.st_uid == geteuid(), attributes.st_nlink == 1,
      attributes.st_mode & (S_IWGRP | S_IWOTH) == 0,
      attributes.st_size > 0, attributes.st_size <= Int64(ModUpdateRecoveryRecord.maximumBytes) else {
      throw ModUpdateFailure("The previous-version record is not a bounded owned regular file.")
    }
    var bytes = [UInt8](repeating: 0, count: Int(attributes.st_size))
    var position = 0
    while position < bytes.count {
      let remaining = bytes.count - position
      let count = bytes.withUnsafeMutableBytes { buffer in
        Darwin.read(descriptor, buffer.baseAddress!.advanced(by: position), remaining)
      }
      if count < 0 && errno == EINTR { continue }
      guard count > 0 else { throw ModUpdateFailure("The previous-version record could not be read completely.") }
      position += count
    }
    var after = stat()
    guard fstat(descriptor, &after) == 0, after.st_size == attributes.st_size,
      after.st_mtimespec.tv_sec == attributes.st_mtimespec.tv_sec,
      after.st_mtimespec.tv_nsec == attributes.st_mtimespec.tv_nsec else {
      throw ModUpdateFailure("The previous-version record changed while reading.")
    }
    return Data(bytes)
  }

  static func publishRecovery(_ record: ModUpdateRecoveryRecord, app: URL, preservingExistingIn preservation: URL? = nil,
    baseline: ModUpdateStoredApp? = nil) throws {
    let target = recoveryURL(app)
    var existing = stat()
    var hadExisting = false
    var archive: Data?
    if lstat(target.path, &existing) == 0 {
      hadExisting = true
      let oldData = try readRecoveryData(target)
      if preservation != nil {
        // Only bounded, owned regular bytes reach this branch. Preserve their
        // contents without trusting stale metadata as installation authority.
        archive = oldData
      } else {
        let old = try JSONDecoder().decode(ModUpdateRecoveryRecord.self, from: oldData)
        try old.validate(appPath: app.path, gamePath: old.game.path)
        guard old.team == officialTeam else { throw ModUpdateFailure("An unrecognized recovery record was preserved.") }
      }
    } else if errno != ENOENT {
      throw ModUpdateFailure("The existing recovery record cannot be inspected safely.")
    } else if let preservation, let baseline {
      // First update or missing history. Record only the verified app that
      // actually moved into this folder. Older launchers could adopt siblings.
      let prior = ModUpdateRecoveryRecord(schema: 1, repository: record.repository, game: record.game,
        current: baseline, previous: nil, recoveryDirectory: preservation.lastPathComponent, team: record.team)
      try prior.validate(appPath: app.path, gamePath: record.game.path)
      archive = try JSONEncoder().encode(prior)
    }
    if let preservation, let archive {
      let saved = preservation.appendingPathComponent(archivedReceipt)
      try archive.write(to: saved, options: .withoutOverwriting)
      guard chmod(saved.path, S_IRUSR | S_IWUSR) == 0 else {
        throw ModUpdateFailure("The preserved recovery record could not be made private.")
      }
      guard try readRecoveryData(saved) == archive else {
        throw ModUpdateFailure("The previous recovery record could not be preserved exactly.")
      }
    }
    let data = try JSONEncoder().encode(record)
    _ = try ModUpdateRecoveryRecord.read(data, appPath: app.path, gamePath: record.game.path)
    let temporary = target.deletingLastPathComponent().appendingPathComponent(".stfc-mod-record-" + UUID().uuidString)
    let descriptor = open(temporary.path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR)
    guard descriptor >= 0 else { throw ModUpdateFailure("Could not create the new recovery record.") }
    defer {
      var held = stat(); var named = stat()
      if fstat(descriptor, &held) == 0, lstat(temporary.path, &named) == 0,
        held.st_dev == named.st_dev, held.st_ino == named.st_ino { unlink(temporary.path) }
      close(descriptor)
    }
    var position = 0
    while position < data.count {
      let count = data.withUnsafeBytes { buffer in
        Darwin.write(descriptor, buffer.baseAddress!.advanced(by: position), data.count - position)
      }
      if count < 0 && errno == EINTR { continue }
      guard count > 0 else { throw ModUpdateFailure("The new recovery record could not be written completely.") }
      position += count
    }
    // Acquire every fallible publication resource before replacing the record.
    // A reported failure must leave the prior receipt intact for app rollback.
    let parent = open(target.deletingLastPathComponent().path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)
    guard parent >= 0 else { throw ModUpdateFailure("The recovery record directory is unavailable.") }
    defer { close(parent) }
    var observed = stat()
    if hadExisting {
      guard lstat(target.path, &observed) == 0, observed.st_dev == existing.st_dev, observed.st_ino == existing.st_ino,
        observed.st_size == existing.st_size, observed.st_mtimespec.tv_sec == existing.st_mtimespec.tv_sec,
        observed.st_mtimespec.tv_nsec == existing.st_mtimespec.tv_nsec else {
        throw ModUpdateFailure("The recovery record changed during publication; it was preserved.")
      }
    } else if lstat(target.path, &observed) == 0 || errno != ENOENT {
      throw ModUpdateFailure("A recovery record appeared during publication; it was preserved.")
    }
    guard fsync(descriptor) == 0, rename(temporary.path, target.path) == 0 else {
      throw ModUpdateFailure("The new recovery record could not be published atomically.")
    }
    // Some Darwin filesystems do not implement directory fsync. The bounded file
    // is flushed before its atomic rename; power-loss durability is a separate check.
    _ = fsync(parent)
  }
  #endif

  static func retainedAppPaths(_ app: URL, excluding staging: ModUpdateOwnedDirectory? = nil) throws -> [URL] {
    let parent = app.deletingLastPathComponent()
    // URL enumeration can rewrite /var to /private/var on macOS. Keep the installed
    // app's parent spelling for the staging identity and symlink checks below.
    let names = try FileManager.default.contentsOfDirectory(atPath: parent.path)
    guard names.count <= (staging == nil ? 4096 : 4097) else {
      throw ModUpdateFailure("The launcher folder has too many entries to inspect safely.")
    }
    var entries = names.filter(ModUpdateRecoveryRecord.recoveryName).map {
      parent.appendingPathComponent($0, isDirectory: true)
    }
    // Before the swap our own staging copy has the selected backup's digest.
    // Exclude only that owned directory before counting and deduplicating backups.
    if let staging {
      guard let index = entries.firstIndex(where: { $0.path == staging.url.path }),
        try staging.identity.matches(entries[index]) else {
        throw ModUpdateFailure("The restore staging folder changed. Choose the saved version again.")
      }
      entries.remove(at: index)
    }
    var result: [(app: URL, created: Date)] = []
    for entry in entries {
      var attributes = stat()
      guard lstat(entry.path, &attributes) == 0, attributes.st_mode & S_IFMT == S_IFDIR,
        attributes.st_uid == geteuid(), attributes.st_mode & (S_IRWXG | S_IRWXO) == 0,
        entry.resolvingSymlinksInPath().path == entry.path else { continue }
      let retained = entry.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      var retainedAttributes = stat()
      guard lstat(retained.path, &retainedAttributes) == 0,
        retainedAttributes.st_mode & S_IFMT == S_IFDIR, retainedAttributes.st_uid == geteuid(),
        retained.resolvingSymlinksInPath().path == retained.path else { continue }
      // The swap creates a fresh folder. The app inside it can be much older.
      let created = try? entry.resourceValues(forKeys: [.creationDateKey]).creationDate
      result.append((retained, created ?? .distantPast))
      guard result.count <= 128 else { throw ModUpdateFailure("Too many retained apps were found. Preserve them and move older recovery folders aside before checking again.") }
    }
    return result.sorted { $0.created == $1.created ? $0.app.path < $1.app.path : $0.created > $1.created }.map(\.app)
  }

  #if os(macOS)
  private static let archivedReceipt = "previous-recovery-record.json"

  private static func recoveryRecord(at url: URL, current: ModUpdateStoredApp, app: URL,
    game: ModUpdateFileIdentity) throws -> ModUpdateRecoveryRecord {
    let record = try ModUpdateRecoveryRecord.read(readRecoveryData(url), appPath: app.path, gamePath: game.path)
    // The launcher can have moved into a recovery folder since this record was written.
    guard record.game == game, record.current.identity.device == current.identity.device,
      record.current.identity.inode == current.identity.inode, record.current.sha256 == current.sha256,
      record.current.release == current.release else {
      throw ModUpdateFailure("The saved recovery record belongs to another launcher or game.")
    }
    return record
  }

  // Recovery history is advisory. Discover the actual retained apps so lost,
  // stale or malformed records cannot make verified local bytes unreachable.
  static func recoveryChoices(_ app: URL, game: URL, excluding staging: ModUpdateOwnedDirectory? = nil) throws -> [ModUpdateRecoveryChoice] {
    try inspectBackups(app, game: game, excluding: staging).latest
  }

  // Keep physical copies separate until cleanup, including identical repairs.
  private static func inspectBackups(_ app: URL, game: URL, excluding staging: ModUpdateOwnedDirectory? = nil)
    throws -> (latest: [ModUpdateRecoveryChoice], predecessor: ModUpdateStoredApp?, owned: [ModUpdateStoredApp]) {
    try writableSelf(app)
    let team = try runningPublisher(app)
    let current = try ModUpdateFileIdentity(app)
    let currentDigest = try bundleHash(app)
    let target = try ModUpdateFileIdentity(game)
    var choices: [ModUpdateRecoveryChoice] = []
    let history = try? ModUpdateRecoveryRecord.read(readRecoveryData(recoveryURL(app)), appPath: app.path, gamePath: game.path)
    let recorded = history?.game == target && history?.current.identity == current && history?.current.sha256 == currentDigest
      ? history?.previous : nil
    // Legacy repairs could point to another launcher's backup. Only an
    // in-folder record matching the displaced app itself can prove ownership.
    var owned: [ModUpdateStoredApp] = []
    for retained in try retainedAppPaths(app, excluding: staging) {
      do {
        let identity = try ModUpdateFileIdentity(retained)
        guard identity.device == current.device else { continue }
        let release = try installedRelease(retained, team: team)
        let sha256 = try bundleHash(retained)
        try validateContents(retained, release: release, team: team)
        guard try identity.matches(retained) else { continue }
        let copy = ModUpdateStoredApp(identity: identity, release: release, sha256: sha256)
        let saved = retained.deletingLastPathComponent().appendingPathComponent(archivedReceipt)
        if (try? recoveryRecord(at: saved, current: copy, app: app, game: target)) != nil {
          owned.append(copy)
        } else if let data = try? readRecoveryData(saved),
          let other = try? JSONDecoder().decode(ModUpdateRecoveryRecord.self, from: data),
          other.current.identity.path != app.path || (other.game.path != game.path && copy != recorded) {
          // After moving the game, the current record can still identify the
          // exact app we just replaced. Its older receipt cannot authorize Trash.
          continue
        }
        choices.append(ModUpdateRecoveryChoice(current: current, currentSha256: currentDigest, game: target,
          backup: copy, team: team))
      } catch { continue } // An incomplete or invalid retained copy is preserved, never executed.
    }
    guard try current.matches(app), try target.matches(game), try bundleHash(app) == currentDigest else {
      throw ModUpdateFailure("The launcher or selected installation changed during local backup inspection.")
    }
    // Fallback discovery can offer an offline restore. Never adopt an unlinked
    // sibling as our own by publishing it on repair or moving it to the Trash.
    let latest = ModUpdateRecoveryChoice.ordered(choices, currentSha256: currentDigest, recorded: recorded)
    let predecessor = latest.first?.backup == recorded ? recorded : nil
    return (latest, predecessor, owned)
  }

  // Only a successful swap and publication can retire a backup. A UUID and a
  // signed bundle alone cannot distinguish two launchers sharing Applications.
  private static func retireBackups(_ copies: [ModUpdateStoredApp], app: URL, game: URL,
    record: ModUpdateRecoveryRecord, staging: ModUpdateOwnedDirectory, replaced: ModUpdateStoredApp) async throws {
    guard let keep = record.previous, !copies.isEmpty else { return }
    let files = FileManager.default
    let kept = URL(fileURLWithPath: keep.identity.path)
    let available = Set(try retainedAppPaths(app, excluding: staging).map(\.path))
    guard try replaced.identity.matches(staging.url.appendingPathComponent("STFC Community Mod.app")),
      try record.current.identity.matches(app), try record.game.matches(game),
      try recoveryRecord(at: recoveryURL(app), current: record.current, app: app, game: record.game) == record,
      try keep.identity.matches(kept), try bundleHash(kept) == keep.sha256 else { return }

    // Never move this transaction's staging directory. It can still be the
    // running launcher, even on a B-to-B repair that kept a distinct A.
    for copy in copies.reversed() where copy != keep && available.contains(copy.identity.path) {
      let url = URL(fileURLWithPath: copy.identity.path)
      let directory = url.deletingLastPathComponent()
      guard let owner = try? ModUpdateFileIdentity(directory), owner.path == directory.path,
        owner.device == record.current.identity.device, owner != staging.identity,
        let names = try? files.contentsOfDirectory(atPath: directory.path) else { continue }
      guard Set(names) == [url.lastPathComponent, archivedReceipt] else { continue }
      guard (try? copy.identity.matches(url)) == true,
        (try? installedRelease(url, team: record.team)) == copy.release,
        (try? bundleHash(url)) == copy.sha256,
        let lock = try? reserveModLauncher(forUpdate: true, executable: url.appendingPathComponent("Contents/MacOS/macOSLauncher"))
      else { continue }
      defer { try? lock.close() }
      let running = await MainActor.run {
        NSRunningApplication.runningApplications(withBundleIdentifier: bundleID).contains { peer in
          guard !peer.isTerminated, peer.processIdentifier != getpid() else { return false }
          // Launch Services may still report the public path after a swap.
          guard let path = peer.bundleURL?.resolvingSymlinksInPath().standardizedFileURL.path else { return true }
          return path == app.path || path == url.path
        }
      }
      if running { continue }
      let saved = directory.appendingPathComponent(archivedReceipt)
      guard (try? recoveryRecord(at: saved, current: copy, app: app, game: record.game)) != nil else { continue }
      guard try owner.matches(directory), try copy.identity.matches(url), try keep.identity.matches(kept),
        try record.current.identity.matches(app), try record.game.matches(game),
        Set(try files.contentsOfDirectory(atPath: directory.path)) == Set(names) else { continue }
      try files.trashItem(at: directory, resultingItemURL: nil)
    }
  }

  static func recovery(_ app: URL, game: URL, expected: ModUpdateRecoveryChoice? = nil,
    excluding staging: ModUpdateOwnedDirectory? = nil) throws -> ModUpdateRecoveryChoice {
    let choices = try recoveryChoices(app, game: game, excluding: staging)
    if let expected {
      guard choices.contains(expected) else {
        throw ModUpdateFailure("The launcher, selected game or saved version changed. Choose the saved version again before restoring.")
      }
      return expected
    }
    guard let choice = choices.first else { throw ModUpdateFailure("No usable local backup was found. You can reinstall a signed release.") }
    return choice
  }

  static func prepareRecovery(_ app: URL, game: URL, choice: ModUpdateRecoveryChoice) throws -> ModUpdatePrepared {
    let verified = try recovery(app, game: game, expected: choice)
    let previous = verified.backup
    let workspace = try ModUpdateOwnedDirectory(parent: FileManager.default.temporaryDirectory, prefix: "stfc-mod-restore-")
    var retained = false
    defer { if !retained { try? workspace.removeIfOwned() } }
    let copy = workspace.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    try FileManager.default.copyItem(at: URL(fileURLWithPath: previous.identity.path), to: copy)
    try validateContents(copy, release: previous.release, team: verified.team)
    guard try bundleHash(copy) == previous.sha256 else { throw ModUpdateFailure("The restore copy changed during preparation.") }
    retained = true
    return ModUpdatePrepared(workspace: workspace, app: copy, release: previous.release,
      team: verified.team, recoveryChoice: verified)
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
    var step = ModUpdateCheckFailure.Step.digest
    var workspace: ModUpdateOwnedDirectory?
    do {
      guard try hash(dmg) == candidate.sha256 else {
        throw ModUpdateFailure("The downloaded disk image failed its SHA-256 check.", reason: .mismatch)
      }
      step = .workspace
      let owned = try inspectionWorkspace()
      workspace = owned
      let root = owned.url
      let mount = root.appendingPathComponent("mounted", isDirectory: true)
      try FileManager.default.createDirectory(at: mount, withIntermediateDirectories: false)
      let mountIdentity = try ModUpdateFileIdentity(mount)
      let image = root.appendingPathComponent("installer.dmg")
      try FileManager.default.moveItem(at: dmg, to: image)
      outsideWorkspace = false
      let copied = root.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      try ModUpdateCheckFailure.withMountedImage(workspace: root) {
        // Let macOS assess the stapled DMG before checking notarization of the app inside it.
        try tool("/usr/sbin/spctl", ["--assess", "--type", "open", "--context", "context:primary-signature", image.path])
      } attach: {
        try tool("/usr/bin/hdiutil", ["attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", mount.path, image.path])
      } inspect: { step in
        let mountedApp = try mountedApplication(in: mount)
        step = .tree
        try safeTree(mountedApp)
        step = .mounted
        try validateContents(mountedApp, candidate: candidate, team: team)
        step = .copy
        try FileManager.default.copyItem(at: mountedApp, to: copied)
        step = .copied
        try validateContents(copied, candidate: candidate, team: team)
      } detach: {
        try tool("/usr/bin/hdiutil", ["detach", mount.path])
        guard try mountIdentity.matches(mount) else {
          throw ModUpdateFailure("The disk image could not be confirmed detached.", reason: .mountIdentity)
        }
      }
      return ModUpdatePrepared(workspace: owned, app: copied, release: candidate.release, team: team, recoveryChoice: nil)
    } catch {
      let failure = error as? ModUpdateCheckFailure ?? ModUpdateCheckFailure(step: step, cause: error)
      if failure.retainedAt == nil { try? workspace?.removeIfOwned() }
      throw failure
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
    originalBundleHash: String, game: URL, target: ModUpdateFileIdentity,
    explicitRepair: Bool = false,
    checkGameClosed: @Sendable () async throws -> Void) async throws -> ModUpdateInstallResult {
    #if PROFILES_PREVIEW
    let reservation = try InstallationReservation.acquire(gameDirectory: game.appendingPathComponent("Contents/MacOS", isDirectory: true), forUpdate: true)
    defer { reservation.release() }
    try writableSelf(app)
    let lockURL = app.deletingLastPathComponent().appendingPathComponent("." + app.lastPathComponent + ".mod-update.lock")
    let descriptor = open(lockURL.path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, S_IRUSR | S_IWUSR)
    guard descriptor >= 0 else { throw ModUpdateFailure("Could not reserve this launcher for replacement.") }
    defer { close(descriptor) }
    guard flock(descriptor, LOCK_EX | LOCK_NB) == 0 else { throw ModUpdateFailure("Another launcher update is active.") }
    let launcher = try reserveModLauncher(forUpdate: true)
    defer { try? launcher.close() }
    guard try original.matches(app), try target.matches(game),
      try baselinePublisher(app, explicitRepair: explicitRepair) == prepared.team,
      try bundleHash(app) == originalBundleHash else {
      throw ModUpdateFailure("The launcher or selected installation changed. Check for updates again.")
    }
    if let choice = prepared.recoveryChoice { _ = try recovery(app, game: game, expected: choice) }
    try await checkGameClosed()
    let oldRelease = try? installedRelease(app, team: prepared.team)
    let oldDigest = try bundleHash(app)
    // History is refreshed from verified bytes, including retained copies that
    // outlived a failed record publication. Never replace A with B as the only
    // offered backup when repairing B with the identical B payload.
    let backups = try? inspectBackups(app, game: game)
    let parent = app.deletingLastPathComponent()
    let staging = try ModUpdateOwnedDirectory(parent: parent, prefix: "STFC-Mod-recovery-")
    var retainRecovery = false
    defer { if !retainRecovery { try? staging.removeIfOwned() } }
    let staged = staging.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    try FileManager.default.copyItem(at: prepared.app, to: staged)
    try safeTree(staged)
    try validateContents(staged, release: prepared.release, team: prepared.team)
    // The public path will name this file during verification and any rollback.
    let replacement = try reserveModLauncher(forUpdate: true,
      executable: staged.appendingPathComponent("Contents/MacOS/macOSLauncher"))
    defer { try? replacement.close() }
    let stagedIdentity = try ModUpdateFileIdentity(staged)
    guard try original.matches(app), try target.matches(game),
      try bundleHash(app) == originalBundleHash,
      try baselinePublisher(app, explicitRepair: explicitRepair) == prepared.team else {
      throw ModUpdateFailure("The update target changed while staging.")
    }
    if let choice = prepared.recoveryChoice {
      _ = try recovery(app, game: game, expected: choice, excluding: staging)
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
      try validateContents(app, release: prepared.release, team: prepared.team)
      let previousDigest = try bundleHash(staged)
      guard previousDigest == oldDigest else { throw ModUpdateFailure("The retained previous app changed during installation.") }
      var previous: ModUpdateStoredApp?
      if let oldRelease {
        try validateContents(staged, release: oldRelease, team: prepared.team)
        previous = ModUpdateStoredApp(identity: try ModUpdateFileIdentity(staged), release: oldRelease, sha256: previousDigest)
      }
      let current = ModUpdateStoredApp(identity: try ModUpdateFileIdentity(app), release: prepared.release,
        sha256: try bundleHash(app))
      let immediatePrevious = previous
      let retainedDistinct = backups?.predecessor.flatMap { $0.sha256 == current.sha256 ? nil : $0 }
        ?? backups?.owned.first { $0.sha256 != current.sha256 }
      previous = ModUpdateRecoveryChoice.previousToRetain(currentSha256: current.sha256,
        replaced: previous, retained: retainedDistinct)
      var recoveryDirectory = staging.url.lastPathComponent
      var recoveryWarning = ""
      if let retainedPrevious = previous, retainedPrevious.identity.path != staged.path {
        let retainedURL = URL(fileURLWithPath: retainedPrevious.identity.path, isDirectory: true)
        do {
          try validateContents(retainedURL, release: retainedPrevious.release, team: prepared.team)
          guard try retainedPrevious.identity.matches(retainedURL), try bundleHash(retainedURL) == retainedPrevious.sha256 else {
            throw ModUpdateFailure("The distinct local backup changed during repair.")
          }
          recoveryDirectory = retainedURL.deletingLastPathComponent().lastPathComponent
        } catch {
          // A good replacement must not be rolled back solely because advisory
          // history or an older backup became unavailable after commit.
          recoveryWarning = "The older distinct backup was not recorded: \(error.localizedDescription)"
          previous = immediatePrevious
        }
      }
      let record = ModUpdateRecoveryRecord(schema: 1, repository: ModUpdateCandidate.repository,
        game: try ModUpdateFileIdentity(game), current: current, previous: previous,
        recoveryDirectory: recoveryDirectory, team: prepared.team)
      do {
        let baseline = immediatePrevious.map { ModUpdateStoredApp(identity: original, release: $0.release, sha256: $0.sha256) }
        try publishRecovery(record, app: app, preservingExistingIn: staging.url, baseline: baseline)
        if let backups, let immediatePrevious, recoveryWarning.isEmpty {
          do {
            try await retireBackups(backups.owned, app: app, game: game, record: record, staging: staging, replaced: immediatePrevious)
          } catch {
            recoveryWarning = "The launcher is installed. Some older backups could not be moved to the Trash: \(error.localizedDescription)"
          }
        }
      } catch {
        // The newly installed app and retained baseline were already observed
        // and verified above. Unusable history must not roll back a good install.
        if !recoveryWarning.isEmpty { recoveryWarning += "\n" }
        recoveryWarning += "The signed launcher is installed, but recovery history could not be refreshed: \(error.localizedDescription)"
      }
      // Unrecognized folders and failed cleanup can still exceed the scan bound.
      do { _ = try retainedAppPaths(app) }
      catch {
        if !recoveryWarning.isEmpty { recoveryWarning += "\n" }
        recoveryWarning += "The latest backup could not be checked. \(error.localizedDescription)"
      }
      return ModUpdateInstallResult(backup: staged, installedIdentity: current.identity, recoveryWarning: recoveryWarning)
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
  #endif
}

struct ModUpdateInstallChoice: Equatable, Sendable {
  let identity: UUID
  let tag: String
}

// Only completed preparations enter this queue. Failed mounts and retained
// installation backups never transfer ownership to the controller.
struct ModUpdatePreparationCleanup {
  private let pending = DispatchGroup()

  @discardableResult func discard(_ preparation: ModUpdatePrepared) -> Task<Void, Never> {
    pending.enter()
    return Task.detached { [pending] in
      defer { pending.leave() }
      try? preparation.workspace.removeIfOwned()
    }
  }

  func finishOnQuit(_ unused: ModUpdatePrepared?) {
    if let unused { discard(unused) }
    // Give filesystem-only workers time to finish without hanging Quit on a stalled volume.
    _ = pending.wait(timeout: .now() + .seconds(2))
  }
}

#if os(macOS)
@MainActor final class ModUpdateController: ObservableObject {
  @Published private(set) var subscription = ModUpdatePreferences.channel()
  @Published private(set) var busy = false
  @Published private(set) var canCancel = false
  @Published private(set) var feedback = ModUpdateFeedback(heading: "Check for updates",
    message: "Check for a newer mod launcher or choose a version yourself.")
  @Published private(set) var lastFailedCheck = ModUpdateCheckReport.load()
  var status: String { feedback.heading }
  var details: String {
    [feedback.message, feedback.technical ?? ""].filter { !$0.isEmpty }.joined(separator: "\n\n")
  }
  @Published private(set) var progress: Double?
  @Published private(set) var candidate: ModUpdateCandidate?
  @Published private(set) var inspected = false
  @Published private(set) var installed = false
  @Published private(set) var installedRelease: String?
  @Published private(set) var applyProblem = ""
  @Published private(set) var localBackups: [ModUpdateRecoveryChoice] = []
  @Published private(set) var recoveryProblem = "No backup is ready to restore yet."
  @Published private(set) var recoveryFailed = false
  @Published private(set) var releases: [ModUpdateReleaseChoice] = []
  @Published private(set) var includePrereleases = false
  @Published private(set) var historyProblem = "Recent releases have not been checked."
  @Published private(set) var explicitRepair = false
  @Published private(set) var checkSucceeded = false
  private var preparationIdentity = UUID()
  private var activeTransfer: ModUpdateTransfer?
  private var transferIdentity: UUID?
  private var cancelRequested = false
  private let cleanup = ModUpdatePreparationCleanup()
  private var prepared: ModUpdatePrepared? {
    didSet { preparationIdentity = UUID() }
  }
  private var target: ModUpdateFileIdentity?
  private let app = Bundle.main.bundleURL.standardizedFileURL
  private var completedInstall: ModUpdateInstallResult?
  private let relaunch = ModUpdateReopen()
  private var original: ModUpdateFileIdentity?
  private var originalBundleHash: String?
  let channel = (Bundle.main.object(forInfoDictionaryKey: "STFCBuildChannel") as? String).flatMap(ModUpdateChannel.init(rawValue:))
  let installedTag = Bundle.main.object(forInfoDictionaryKey: "STFCReleaseTag") as? String ?? ""
  var installedDisplay: String {
    ModUpdateCandidate.installedDisplay(tag: installedTag,
      buildChannel: Bundle.main.object(forInfoDictionaryKey: "STFCBuildChannel") as? String,
      fallback: LauncherBuildIdentity.displayVersion)
  }

  var canApply: Bool { inspected && !busy && !installed && applyProblem.isEmpty }
  var installChoice: ModUpdateInstallChoice? {
    guard canApply, let prepared else { return nil }
    return ModUpdateInstallChoice(identity: preparationIdentity, tag: prepared.release.tag)
  }
  var updateAvailable: Bool { candidate != nil && !installed }
  var checkedUpdate: ModUpdateReleaseChoice? {
    guard checkSucceeded, !explicitRepair, let candidate else { return nil }
    return ModUpdateReleaseChoice(tag: candidate.tag, publishedAt: "",
      recommended: ModUpdateMaintenanceChoice.canRecommend(tag: candidate.tag, channel: candidate.channel),
      channel: candidate.channel)
  }
  var canChangeSubscription: Bool { ModUpdatePreferences.channelSelectionEnabled && !busy && !installed && prepared == nil }
  var officialDownloadsURL: URL {
    ModUpdateCandidate.officialDownloadsURL
  }
  var rollbackSelected: Bool {
    guard let candidate, let channel, let installed = try? ModUpdateVersion(tag: installedTag, channel: channel) else { return false }
    return candidate.version < installed
  }

  private func report(_ status: String, _ details: String, choiceID: String? = nil) {
    feedback = ModUpdateFeedback(heading: status, message: details, choiceID: choiceID)
  }

  func cancel() {
    guard busy, canCancel, let activeTransfer else { return }
    cancelRequested = true; canCancel = false; progress = nil
    report("Cancelling…", "Stopping the transfer. The installed launcher is unchanged.")
    activeTransfer.cancel()
  }

  private func fetch(_ url: URL, limit: Int64, showProgress: Bool = false) async throws -> URL {
    let identity = UUID()
    let transfer = ModUpdateTransfer(limit: limit) { [weak self] value in
      guard showProgress else { return }
      Task { @MainActor in
        guard let self, self.transferIdentity == identity, self.canCancel else { return }
        self.progress = value
      }
    }
    transferIdentity = identity; activeTransfer = transfer; canCancel = true
    defer {
      if transferIdentity == identity {
        transferIdentity = nil; activeTransfer = nil; canCancel = false
      }
    }
    let file = try await transfer.fetch(url)
    if cancelRequested {
      try? FileManager.default.removeItem(at: file) // Successful fetch transferred this exact file to us.
      throw CancellationError()
    }
    return file
  }

  func setSubscription(_ value: ModUpdateChannel) {
    guard canChangeSubscription, subscription != value else { return }
    ModUpdatePreferences.save(value)
    subscription = value
    clearOffer()
    report("Not checked", "Check for updates on the selected channel.")
  }

  private func refreshSubscription() {
    // The game can change the shared preference while the launcher is open.
    subscription = ModUpdatePreferences.channelSelectionEnabled && UserDefaults.standard.synchronize()
      ? ModUpdatePreferences.channel() : .release
  }

  private func mayUsePreview(_ channel: ModUpdateChannel) -> Bool {
    guard channel == .pre, !explicitRepair else { return true }
    refreshSubscription()
    guard subscription != .pre else { return true }
    clearOffer()
    report("Prerelease updates are off", "Check again for a stable release, or enable Include pre-release.")
    return false
  }

  @discardableResult private func clearOffer() -> Task<Void, Never>? {
    let oldPreparation = prepared
    prepared = nil; candidate = nil; inspected = false; applyProblem = ""; explicitRepair = false
    original = nil; originalBundleHash = nil; target = nil; checkSucceeded = false
    guard let oldPreparation else { return nil }
    return cleanup.discard(oldPreparation)
  }

  func discardPreparedOnQuit() {
    guard !busy else { return }
    cleanup.finishOnQuit(prepared)
    prepared = nil
  }

  func selectedGameChanged() {
    guard !busy, !installed else { return }
    clearOffer()
    localBackups = []
    recoveryFailed = false
    recoveryProblem = "Open Mod to look for a backup for the selected game."
    report("Game selection changed", "Check for updates or prepare a signed reinstall for the selected game.")
  }

  func refreshRecovery(gameApp: URL?) async {
    guard !busy, !installed else { return }
    localBackups = []
    recoveryFailed = false
    guard let game = gameApp?.resolvingSymlinksInPath().standardizedFileURL else {
      recoveryFailed = true
      recoveryProblem = "Choose your installed game to look for a launcher backup."
      return
    }
    busy = true; defer { busy = false }
    let currentApp = app
    do {
      localBackups = try await Task.detached { try ModUpdateSystem.recoveryChoices(currentApp, game: game) }.value
      recoveryProblem = localBackups.isEmpty ? "No usable local backup was found. You can reinstall a signed release." : ""
    } catch {
      recoveryFailed = true
      recoveryProblem = error.localizedDescription
    }
  }

  func refreshHistory(includePrereleases requestedFilter: Bool? = nil) async {
    guard !busy, !installed else { return }
    busy = true; defer { busy = false }
    if let requestedFilter, requestedFilter != includePrereleases {
      includePrereleases = requestedFilter
      releases = []
      let cleanup = clearOffer()
      report("Release filter changed", "Choose and prepare a release before installing. Automatic update checks are unchanged.")
      await cleanup?.value
    }
    cancelRequested = false
    historyProblem = "Loading available releases…"
    var feed: Data?
    do {
      feed = try await metadata(
        URL(string: "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json")!, limit: 4096)
    } catch is CancellationError {
      historyProblem = "Release lookup cancelled. Refresh to try again."; return
    } catch { /* Explicit history selection remains available if the recommendation is offline. */ }
    do {
      var pages = ModUpdateReleaseHistory.Pages()
      var discoveryNote = ""
      while !pages.complete {
        try Task.checkCancellation()
        if cancelRequested { throw CancellationError() }
        guard pages.remainingBytes > 0 else {
          throw ModUpdateFailure("Release history exceeds its supported byte bound.")
        }
        let page: Data
        do {
          page = try await metadata(URL(string: "https://api.github.com/repos/Guffawaffle/stfc-mod/releases?per_page=100&page=\(pages.nextPage)")!,
            limit: Int64(pages.remainingBytes))
        } catch is CancellationError { throw CancellationError() }
        catch {
          guard feed != nil || pages.publishedCount > 0 else { throw error }
          discoveryNote = "Release history is incomplete: page \(pages.nextPage) could not be retrieved within the ten-page / 8 MiB search limit. Showing available release choices. \(error.localizedDescription)"
          break
        }
        try Task.checkCancellation()
        if cancelRequested { throw CancellationError() }
        try pages.append(page, recommendation: feed, includePrereleases: includePrereleases)
      }
      try Task.checkCancellation()
      if cancelRequested { throw CancellationError() }
      releases = try pages.select(recommendation: feed, includePrereleases: includePrereleases)
      historyProblem = discoveryNote.isEmpty ? pages.discoveryNote : discoveryNote
    } catch is CancellationError { historyProblem = "Release lookup cancelled. Refresh to try again." }
    catch { historyProblem = error.localizedDescription }
  }

  private func captureCurrentBinding(gameApp: URL?) async throws -> String {
    guard explicitRepair || (channel.flatMap { try? ModUpdateVersion(tag: installedTag, channel: $0) } != nil) else {
      throw ModUpdateFailure("This test launcher can show releases. Install a signed Release or Pre launcher to use normal updates.")
    }
    try ModUpdateSystem.writableSelf(app)
    original = try ModUpdateFileIdentity(app)
    originalBundleHash = try ModUpdateSystem.bundleHash(app)
    if !explicitRepair {
      let currentInfo = try ModUpdateSystem.info(app)
      for key in ["STFCReleaseTag", "STFCBuildChannel", "STFCSourceCommit", "STFCBuildRunID"] {
        guard let actual = currentInfo[key] as? String,
          actual == Bundle.main.object(forInfoDictionaryKey: key) as? String else {
          throw ModUpdateFailure("The installed launcher changed on disk. Reopen it before checking again.")
        }
      }
    }
    target = gameApp.flatMap { try? ModUpdateFileIdentity($0) }
    guard target != nil else { throw ModUpdateFailure("The configured game installation is unavailable. Select an installed game first.") }
    #if PROFILES_PREVIEW
    let repairing = explicitRepair
    let currentApp = app
    return try await Task.detached { try ModUpdateSystem.baselinePublisher(currentApp, explicitRepair: repairing) }.value
    #else
    throw ModUpdateFailure("This launcher can show releases, but it cannot install them. Install a signed Profiles-enabled launcher first.")
    #endif
  }

  func selectRelease(_ tag: String) async {
    guard !busy, !installed else { return }
    guard let selection = releases.first(where: { $0.tag == tag }) else {
      report("Select a release", "Refresh recent releases and choose one of the displayed signed release choices."); return
    }
    let choiceID = ModUpdateMaintenanceChoice.publishedID(tag: tag, channel: selection.channel)
    busy = true; defer { busy = false; progress = nil }
    cancelRequested = false
    await clearOffer()?.value
    explicitRepair = true
    report("Checking \(tag)…", "Preparing an explicitly selected release. No game or launcher files are being replaced.")
    do {
      let manifest = URL(string: "https://github.com/Guffawaffle/stfc-mod/releases/download/\(tag)/release-manifest.json")!
      candidate = try ModUpdateCandidate.read(await metadata(manifest), tag: tag, channel: selection.channel)
      let preview = selection.channel == .pre ? "This is a prerelease for testing. " : ""
      report("Version selected · \(ModUpdateCandidate.displayTag(tag, channel: selection.channel))",
        "\(preview)Download this version when you’re ready.", choiceID: choiceID)
    } catch is CancellationError { report("Selection cancelled", "The installed launcher is unchanged.", choiceID: choiceID) }
    catch { feedback = .failure(.check, target: tag, choiceID: choiceID, error: error) }
  }

  func check() async {
    guard !busy, !installed else { return }
    refreshSubscription()
    busy = true; defer { busy = false; progress = nil }
    cancelRequested = false
    await clearOffer()?.value
    report("Checking for updates…", "Looking for a newer version.")
    var checkedTag: String?
    do {
      let feedURL = URL(string: "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json")!
      let feed = try await metadata(feedURL, limit: 4096)
      let supported = try ModUpdateCandidate.selections(in: feed, subscription: subscription).filter {
        !ModUpdateMaintenanceChoice.usesOlderLauncher(tag: $0.tag, channel: $0.channel)
      }
      if supported.isEmpty {
        checkSucceeded = true
        report("Choose a version", "The release feed has no newer unified launcher to recommend yet. You can explicitly choose an older signed version below; it uses older launcher controls.")
        return
      }
      checkedTag = supported.first?.tag
      guard let selection = try await ModUpdateCandidate.selectUpdate(from: supported, installedTag: installedTag,
        installedChannel: channel, metadata: { try await self.metadata($0) }) else {
        checkSucceeded = true
        report("Up to date", "No newer version is available on this subscription. Installed: \(installedDisplay).")
        return
      }
      checkedTag = selection.tag
      let manifestURL = URL(string: "https://github.com/Guffawaffle/stfc-mod/releases/download/\(selection.tag)/release-manifest.json")!
      let update = try ModUpdateCandidate.read(await metadata(manifestURL), tag: selection.tag, channel: selection.channel)
      candidate = update
      let choiceID = ModUpdateMaintenanceChoice.publishedID(tag: update.tag, channel: update.channel)
      report("Update available · \(ModUpdateCandidate.displayTag(update.tag, channel: update.channel))",
        "Download to verify the complete launcher before installing.", choiceID: choiceID)
      checkSucceeded = true
    } catch is CancellationError { report("Check cancelled", "Choose Check to try again. The installed launcher is unchanged.") }
    catch { feedback = .failure(.check, target: checkedTag, error: error) }
  }

  private func metadata(_ url: URL, limit: Int64 = 131_072) async throws -> Data {
    let file = try await fetch(url, limit: limit)
    defer { try? FileManager.default.removeItem(at: file) }
    return try Data(contentsOf: file)
  }

  func download(gameApp: URL?) async {
    guard !busy, !installed, !inspected, let candidate else { return }
    guard mayUsePreview(candidate.channel) else { return }
    let choiceID = ModUpdateMaintenanceChoice.publishedID(tag: candidate.tag, channel: candidate.channel)
    busy = true; defer { busy = false; progress = nil }
    cancelRequested = false
    applyProblem = ""
    let team: String
    do {
      team = try await captureCurrentBinding(gameApp: gameApp)
    } catch {
      applyProblem = error.localizedDescription
      report("Couldn’t prepare this installation", applyProblem, choiceID: choiceID)
      return
    }
    report("Downloading \(candidate.tag)…", "You can keep playing while the download runs."); progress = 0
    var stage = ModUpdateFeedback.Stage.download
    do {
      let file = try await fetch(candidate.downloadURL, limit: 1_073_741_824, showProgress: true)
      stage = .verify
      report("Checking the download…", "Checking that the launcher is ready to install."); progress = nil
      prepared = try await Task.detached { try ModUpdateSystem.prepare(file, candidate: candidate, team: team) }.value
      inspected = true
      if explicitRepair && candidate.channel == .pre { includePrereleases = true }
      report("Ready to install \(candidate.tag)", "The download has been checked. You can install it when you’re ready.",
        choiceID: choiceID)
    } catch is CancellationError {
      report("Download cancelled", "Choose the update again when you’re ready.", choiceID: choiceID)
    } catch {
      feedback = .failure(stage, target: candidate.tag, choiceID: choiceID, error: error, runningTag: installedTag)
      if let check = feedback.verification {
        check.save()
        lastFailedCheck = check
      }
    }
  }

  static func gameCloseProblem(_ game: URL) -> String? {
    let gameID = Bundle(url: game)?.bundleIdentifier
    for running in NSWorkspace.shared.runningApplications {
      if modUpdateRequiresQuit(game: game, gameID: gameID, bundle: running.bundleURL,
        bundleID: running.bundleIdentifier, executable: running.executableURL) {
        return "Quit all copies of Star Trek Fleet Command before replacing the shared launcher."
      }
    }
    return nil
  }

  private func performInstall(_ prepared: ModUpdatePrepared, original: ModUpdateFileIdentity,
    originalBundleHash: String, target: ModUpdateFileIdentity,
    explicitRepair: Bool = false,
    resolveGame: @escaping @MainActor () throws -> URL) async throws -> ModUpdateInstallResult {
      let currentGame = try resolveGame().resolvingSymlinksInPath().standardizedFileURL
      guard try target.matches(currentGame) else { throw ModUpdateFailure("The configured game changed. Check for updates again.") }
      let closed: @Sendable () async throws -> Void = {
        try await MainActor.run {
          let selected = try resolveGame().resolvingSymlinksInPath().standardizedFileURL
          guard try target.matches(selected) else { throw ModUpdateFailure("The selected installation changed while updating.") }
          if let problem = Self.gameCloseProblem(selected) { throw ModUpdateFailure(problem) }
        }
      }
      let currentApp = app
      return try await Task.detached {
        try await ModUpdateSystem.install(prepared, app: currentApp, original: original, originalBundleHash: originalBundleHash,
          game: currentGame, target: target, explicitRepair: explicitRepair, checkGameClosed: closed)
      }.value
  }

  func apply(_ expected: ModUpdateInstallChoice, resolveGame: @escaping @MainActor () throws -> URL) async {
    guard !busy, !installed else { return }
    guard installChoice == expected else {
      report("Choose the update again", "The selected update changed. Choose the version you want, then install it.")
      return
    }
    guard canApply, let prepared, let original, let originalBundleHash, let target else { return }
    guard mayUsePreview(prepared.release.channel) else { return }
    busy = true; defer { busy = false }
    report("Installing…", "Installing the verified launcher.")
    do {
      let result = try await performInstall(prepared, original: original, originalBundleHash: originalBundleHash,
        target: target, explicitRepair: explicitRepair, resolveGame: resolveGame)
      finishInstall(prepared, result: result, restored: false)
      try? await Task.detached { try prepared.workspace.removeIfOwned() }.value
      self.prepared = nil
    } catch {
      feedback = .failure(.install, target: prepared.release.tag,
        choiceID: ModUpdateMaintenanceChoice.publishedID(tag: prepared.release.tag, channel: prepared.release.channel),
        error: error)
    }
  }

  func restore(_ selection: ModUpdateRecoveryChoice, resolveGame: @escaping @MainActor () throws -> URL) async {
    guard !busy, !installed else { return }
    busy = true; defer { busy = false }
    report("Checking restore…", "Revalidating \(ModUpdateCandidate.displayTag(selection.tag, channel: selection.backup.release.channel)) and this installation before restoring.")
    do {
      let game = try resolveGame().resolvingSymlinksInPath().standardizedFileURL
      let currentApp = app
      let copy = try await Task.detached { try ModUpdateSystem.prepareRecovery(currentApp, game: game, choice: selection) }.value
      defer { cleanup.discard(copy) }
      let original = selection.current
      let originalBundleHash = selection.currentSha256
      let target = selection.game
      report("Restoring…", "Restoring verified \(copy.release.tag).")
      let result = try await performInstall(copy, original: original, originalBundleHash: originalBundleHash,
        target: target, explicitRepair: true, resolveGame: resolveGame)
      finishInstall(copy, result: result, restored: true)
      // A different published download may still be waiting for installation.
      await clearOffer()?.value
    } catch {
      feedback = .failure(.restore, target: selection.tag, choiceID: ModUpdateMaintenanceChoice.saved(selection).id,
        error: error)
    }
  }

  private func finishInstall(_ copy: ModUpdatePrepared, result: ModUpdateInstallResult, restored: Bool) {
    let release = ModUpdateCandidate.displayTag(copy.release.tag, channel: copy.release.channel)
    lastFailedCheck = ModUpdateCheckReport.clearAfterInstall(lastFailedCheck)
    completedInstall = result
    installed = true
    installedRelease = release
    // Recovery choices were verified against the launcher we just replaced.
    localBackups = []
    recoveryProblem = ""
    recoveryFailed = false
    feedback = .completed(release: release, restored: restored, recoveryWarning: result.recoveryWarning)
  }

  func reopen() {
    guard installed, !busy, let completedInstall else { return }
    if let id = Bundle.main.bundleIdentifier,
      NSRunningApplication.runningApplications(withBundleIdentifier: id).contains(where: {
        $0.processIdentifier != getpid() && !$0.isTerminated && completedInstall.containsLauncher(at: $0.bundleURL)
      }) {
      report("Another launcher is open", "Quit the other copy of this launcher before choosing Reopen launcher.")
      return
    }
    do {
      try relaunch.request(app: app, installed: completedInstall.installedIdentity) { NSApplication.shared.terminate(nil) }
    } catch {
      feedback = .failure(.reopen, error: error)
    }
  }

  func reopenOnQuit() {
    do {
      try relaunch.willTerminate { installedApp in
        // The current process is exiting. Let Launch Services start the replacement
        // independently, without waiting for a callback into this launcher's run loop.
        let opener = Process()
        opener.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        opener.arguments = ["-n", installedApp.path]
        opener.standardInput = FileHandle.nullDevice
        opener.standardOutput = FileHandle.nullDevice
        opener.standardError = FileHandle.nullDevice
        try opener.run()
      }
    } catch {
      NSLog("Could not reopen the updated launcher. Open STFC Community Mod from Finder. Error %ld", (error as NSError).code)
    }
  }
}

enum ModUpdatePanelPresentation: Equatable { case sheet, embedded }

// AppKit can decline termination while a sheet is attached. Scope the request to
// its presenting window so dismissing another window's sheet cannot trigger it.
struct LauncherUpdateSheet<Panel: View>: ViewModifier {
  @Binding var isPresented: Bool
  let panel: (@escaping () -> Void) -> Panel
  @EnvironmentObject private var update: ModUpdateController
  @State private var reopenAfterDismiss = false

  func body(content: Content) -> some View {
    content.sheet(isPresented: $isPresented, onDismiss: {
      guard reopenAfterDismiss else { return }
      reopenAfterDismiss = false
      DispatchQueue.main.async {
        update.reopen()
        // A cancelled quit or another running copy leaves feedback in the panel.
        isPresented = true
      }
    }) {
      panel {
        reopenAfterDismiss = true
        isPresented = false
      }
    }
  }
}

@MainActor
struct ModUpdatePanel: View {
  @Environment(\.dismiss) private var dismiss
  @ObservedObject var update: ModUpdateController
  let gameApp: @MainActor () throws -> URL
  var closeWindow: (() -> Void)? = nil
  var presentation: ModUpdatePanelPresentation = .sheet
  var active = true
  var readingChanged: ((Bool) -> Void)? = nil
  var reopenLauncher: (() -> Void)? = nil
  private enum Page { case versions, notes, installation }
  private enum Control: Hashable { case notes, installation, back }
  @State private var page = Page.versions
  @FocusState private var focused: Control?
  @State private var confirmApply = false
  @State private var installSelection: ModUpdateInstallChoice?
  @State private var restoreSelection: ModUpdateRecoveryChoice?
  @State private var confirmationAction = "Install"
  @State private var moreOptions = false
  @State private var selectedHistoryID = ""
  @State private var gameNeedsQuit = false
  @State private var gameProblem = ""
  @State private var copiedDetails = false

  private var choices: [ModUpdateMaintenanceChoice] {
    var releases = update.releases
    // A command may have prepared an exact repair outside the history window.
    if update.inspected, update.explicitRepair, let candidate = update.candidate,
      !releases.contains(where: { $0.tag == candidate.tag && $0.channel == candidate.channel }) {
      releases.append(ModUpdateReleaseChoice(tag: candidate.tag, publishedAt: "", recommended: false,
        channel: candidate.channel))
    }
    return ModUpdateMaintenanceChoice.available(releases: releases, backups: update.localBackups,
      includePrereleases: update.includePrereleases, checkedUpdate: update.checkedUpdate)
  }
  private var selectedChoice: ModUpdateMaintenanceChoice? {
    ModUpdateMaintenanceChoice.selected(in: choices, historyID: selectedHistoryID, checkedUpdate: update.checkedUpdate)
  }
  private var feedback: ModUpdateFeedback {
    if update.busy || update.installed { return update.feedback }
    return update.feedback.forSelection(selectedChoice)
  }
  private var selectedDownloadReady: Bool {
    guard let choice = selectedChoice, case .published = choice, let candidate = update.candidate else { return false }
    return update.inspected && candidate.tag == choice.tag && candidate.channel == choice.channel
  }
  private var needsGameClosed: Bool {
    guard gameNeedsQuit, !update.installed, let choice = selectedChoice else { return false }
    if case .saved = choice { return true }
    return selectedDownloadReady && update.canApply
  }
  private var primaryLabel: String {
    if update.installed { return "Reopen launcher" }
    if update.busy { return "Working…" }
    guard let choice = selectedChoice else { return "Check for updates" }
    if needsGameClosed { return "Check again" }
    if case .saved = choice { return "Restore saved version" }
    if selectedDownloadReady {
      let action = choice.actionLabel(installedTag: update.installedTag, installedChannel: update.channel)
      return action == "Update" ? "Install update" : action
    }
    if feedback.target == choice.tag,
      feedback.stage == .download || feedback.stage == .verify { return "Download again" }
    return "Download version"
  }
  private var primaryEnabled: Bool {
    guard !update.busy else { return false }
    if update.installed { return true }
    if selectedChoice != nil && !gameProblem.isEmpty { return false }
    return !selectedDownloadReady || update.canApply
  }
  private var installationStatus: String {
    if update.installed { return "" }
    var paragraphs: [String] = []
    if !update.applyProblem.isEmpty && !update.inspected { paragraphs.append(update.applyProblem) }
    if !update.historyProblem.isEmpty { paragraphs.append(update.historyProblem) }
    if !update.recoveryProblem.isEmpty { paragraphs.append(update.recoveryProblem) }
    if update.channel == nil {
      paragraphs.append("This build can show signed releases. Choose a version to check whether it can be installed here.")
    }
    return paragraphs.joined(separator: "\n\n")
  }

  @discardableResult private func observeGame() -> URL? {
    do {
      let game = try gameApp().resolvingSymlinksInPath().standardizedFileURL
      gameProblem = ""
      gameNeedsQuit = ModUpdateController.gameCloseProblem(game) != nil
      return game
    } catch {
      gameProblem = error.localizedDescription
      gameNeedsQuit = false
      return nil
    }
  }

  private func checkForUpdates() {
    selectedHistoryID = ""
    Task { @MainActor in
      await update.check()
    }
  }

  var body: some View {
    Group {
      if presentation == .sheet { panel.interactiveDismissDisabled(update.busy) }
      else { panel }
    }
  }

  private var panel: some View {
    VStack(alignment: .leading, spacing: 0) {
      if page == .versions { versions }
      else { reader }
    }
    .onChange(of: page) { previous, current in
      readingChanged?(current != .versions)
      focused = current != .versions ? .back : (previous == .notes ? .notes : .installation)
    }
    .onChange(of: selectedChoice?.id) { _, _ in
      if page == .notes { page = .versions }
    }
    .padding(presentation == .sheet ? 24 : 0)
    .frame(width: presentation == .sheet ? 560 : nil, height: presentation == .sheet ? 620 : nil)
    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    .task(id: active) {
      guard active, !update.installed else { return }
      await update.refreshRecovery(gameApp: observeGame())
      if update.releases.isEmpty { await update.refreshHistory() }
    }
    .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.didTerminateApplicationNotification)
      .receive(on: RunLoop.main)) { _ in
      observeGame()
    }
    .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.didLaunchApplicationNotification)
      .receive(on: RunLoop.main)) { _ in
      observeGame()
    }
    .onChange(of: feedback) { _, _ in copiedDetails = false }
    .onChange(of: choices) { _, _ in reconcileSelection() }
    .onAppear { reconcileSelection() }
    .alert(restoreSelection.map { "Restore \(ModUpdateCandidate.displayTag($0.tag, channel: $0.backup.release.channel))?" }
      ?? installSelection.map { "\(confirmationAction) \(ModUpdateCandidate.displayTag($0.tag, channel: update.candidate?.channel))?" }
      ?? "Install the verified mod update?", isPresented: $confirmApply) {
      if let selection = restoreSelection {
        Button("Restore") { Task { await update.restore(selection, resolveGame: gameApp) } }
      } else if let selection = installSelection {
        Button(confirmationAction) { Task { await update.apply(selection, resolveGame: gameApp) } }
      }
      Button("Cancel", role: .cancel) {}
    } message: {
      if let restoreSelection {
        Text((restoreSelection.backup.release.channel == .pre ? "This is a prerelease for testing. " : "")
          + (ModUpdateMaintenanceChoice.usesOlderLauncher(tag: restoreSelection.tag,
            channel: restoreSelection.backup.release.channel) ? "This version uses older launcher controls. " : "")
          + "Quit all copies of STFC first. The saved signed launcher will be verified again and restored. Profile data and settings stay in place.")
      } else if update.rollbackSelected {
        Text((update.candidate?.channel == .pre ? "This is a prerelease for testing. " : "")
          + (confirmationUsesOlderLauncher ? "This version uses older launcher controls. " : "")
          + "This replaces \(update.installedDisplay) with the older \(ModUpdateCandidate.displayTag(installSelection?.tag ?? "selected release", channel: update.candidate?.channel)). Quit all copies of STFC first. The complete signed launcher is verified again, and your current app is retained. Profile data and TOML files are preserved.")
      } else {
        Text((update.candidate?.channel == .pre ? "This is a prerelease for testing. " : "")
          + (confirmationUsesOlderLauncher ? "This version uses older launcher controls. " : "")
          + "Quit all copies of STFC before installing. Leave this launcher open during installation, then reopen it when the update finishes.")
      }
    }
  }

  private var confirmationUsesOlderLauncher: Bool {
    guard let installSelection, let channel = update.candidate?.channel else { return false }
    return ModUpdateMaintenanceChoice.usesOlderLauncher(tag: installSelection.tag, channel: channel)
  }

  private func reconcileSelection() {
    if !selectedHistoryID.isEmpty, !choices.contains(where: { $0.id == selectedHistoryID }) {
      selectedHistoryID = ""; installSelection = nil; restoreSelection = nil; confirmApply = false
    }
    // Reuse an explicit CLI preparation, never guess a local backup or a version
    // from a numeric build label. Other openings start with Choose a version.
    if selectedHistoryID.isEmpty, update.explicitRepair, update.inspected, let candidate = update.candidate,
      let choice = choices.first(where: {
        if case .published = $0 { return $0.tag == candidate.tag && $0.channel == candidate.channel }
        return false
      }) { selectedHistoryID = choice.id }
  }

  private func performSelectedAction() {
    guard active, page == .versions, !update.busy else { return }
    if update.installed {
      if let reopenLauncher { reopenLauncher() } else { update.reopen() }
      return
    }
    guard let choice = selectedChoice else { checkForUpdates(); return }
    guard observeGame() != nil else { return }
    installSelection = nil; restoreSelection = nil
    confirmationAction = choice.actionLabel(installedTag: update.installedTag, installedChannel: update.channel)
    if case .saved(let backup) = choice {
      guard !gameNeedsQuit else { return }
      restoreSelection = backup
      confirmApply = true
      return
    }
    Task { @MainActor in
      if update.candidate?.tag != choice.tag || update.candidate?.channel != choice.channel
        || (!selectedHistoryID.isEmpty && !update.explicitRepair && !update.inspected) {
        await update.selectRelease(choice.tag)
      }
      guard selectedChoice?.id == choice.id, update.candidate?.tag == choice.tag,
        update.candidate?.channel == choice.channel else { return }
      if !update.inspected {
        await update.download(gameApp: try? gameApp())
        observeGame()
        return
      }
      observeGame()
      guard !gameNeedsQuit else { return }
      guard selectedChoice?.id == choice.id, update.candidate?.tag == choice.tag,
        update.candidate?.channel == choice.channel, let prepared = update.installChoice else { return }
      installSelection = prepared
      confirmApply = true
    }
  }

  private var versions: some View {
    VStack(alignment: .leading, spacing: 12) {
      HStack {
        Text("Mod version").font(.title2.bold())
        Spacer()
        Text("Installed  \(update.installedRelease ?? update.installedDisplay)")
          .foregroundStyle(.secondary).textSelection(.enabled)
      }
      ScrollView {
        VStack(alignment: .leading, spacing: 12) {
          if !update.installed {
            Text("Mod updates replace the launcher for all profiles. Game updates are separate.")
              .font(.caption).foregroundStyle(.secondary)
            if presentation == .sheet {
              DisclosureGroup("More options", isExpanded: $moreOptions) { versionPicker.padding(.top, 8) }
            } else {
              versionPicker
            }
            Divider()
          }
          status
          if !update.installed && ModUpdatePreferences.channelSelectionEnabled {
            DisclosureGroup("Automatic updates") {
              Picker("Update channel", selection: Binding(get: { update.subscription }, set: { update.setSubscription($0) })) {
                Text("Release").tag(ModUpdateChannel.release)
                Text("Pre-release").tag(ModUpdateChannel.pre)
              }.pickerStyle(.segmented).disabled(!update.canChangeSubscription).padding(.top, 6)
              Text(update.subscription == .pre ? "Includes stable releases and newer previews." : "Stable releases only.")
                .font(.caption).foregroundStyle(.secondary)
            }
          }
        }.frame(maxWidth: .infinity, alignment: .leading)
      }.scrollBounceBehavior(.basedOnSize)
      if let value = update.progress { ProgressView(value: value) }
      else if update.busy { ProgressView().controlSize(.small) }
      HStack {
        Button("Installation details") { page = .installation }
          .buttonStyle(.link).disabled(update.busy).focused($focused, equals: .installation)
        Spacer()
        if update.canCancel {
          Button("Cancel transfer") { update.cancel() }.keyboardShortcut(.cancelAction)
        }
        Button(primaryLabel, action: performSelectedAction)
          .disabled(!primaryEnabled).keyboardShortcut(.defaultAction)
        if presentation == .sheet {
          Button("Done") {
            guard !update.busy else { return }
            if let closeWindow { closeWindow() } else { dismiss() }
          }.disabled(update.busy).keyboardShortcut(.cancelAction)
        }
      }.frame(minHeight: 30)
    }
  }

  private var versionPicker: some View {
    VStack(alignment: .leading, spacing: 10) {
      HStack {
        Picker("Version", selection: Binding(get: { selectedChoice?.id ?? "" }, set: {
          selectedHistoryID = $0; installSelection = nil; restoreSelection = nil; confirmApply = false
        })) {
          Text(choices.isEmpty ? "Refresh to see versions" : "Choose a version").tag("")
          ForEach(choices) { choice in
            Text(choice.label + (choice.tag == update.installedTag && choice.channel == update.channel
              ? " · Installed version" : "")).tag(choice.id)
          }
        }
        .labelsHidden().disabled(choices.isEmpty)
        Button("Refresh") {
          Task {
            await update.refreshRecovery(gameApp: observeGame())
            await update.refreshHistory()
          }
        }.help("Refresh published releases and the latest backup on this Mac.")
      }.disabled(update.busy || update.installed)
      HStack {
        Toggle("Include prereleases in this list", isOn: Binding(get: { update.includePrereleases }, set: { value in
          selectedHistoryID = ""; installSelection = nil; restoreSelection = nil; confirmApply = false
          Task { await update.refreshHistory(includePrereleases: value) }
        })).disabled(update.busy || update.installed)
        .help("Include previews here without changing automatic updates.")
        Spacer()
        if selectedChoice?.publishedNotes != nil {
          Button("Release notes") { page = .notes }
            .buttonStyle(.link).disabled(update.busy).focused($focused, equals: .notes)
        }
      }
      if let choice = selectedChoice {
        if case .published = choice, choice.publishedNotes == nil {
          HStack {
            Text(ModUpdateReleaseHistory.missingReleaseNotes).foregroundStyle(.secondary)
            releaseLink(choice)
          }.font(.caption)
        }
        if choice.channel == .pre {
          Text("Pre-release for testing. Your automatic update channel won’t change.")
            .font(.caption).foregroundStyle(.secondary)
        }
      }
    }
  }

  @ViewBuilder private var status: some View {
    VStack(alignment: .leading, spacing: 5) {
      Text(needsGameClosed ? "Quit all copies of STFC" : feedback.heading)
        .font(.headline).accessibilityAddTraits(.updatesFrequently)
      Text(needsGameClosed
        ? "Every profile shares this launcher. Leave it open while you quit the games, then check again."
        : feedback.message)
        .font(.callout).foregroundStyle(.secondary)
      if !update.installed && !update.busy && !gameProblem.isEmpty {
        Text(gameProblem).font(.callout).foregroundStyle(.orange)
      } else if !update.installed, !update.busy, !update.historyProblem.isEmpty || update.recoveryFailed {
        Text(update.recoveryFailed ? "Couldn’t check the latest backup. See Installation details."
          : "Some versions may be missing. See Installation details.")
          .font(.callout).foregroundStyle(.orange)
      }
    }.fixedSize(horizontal: false, vertical: true)
    HStack {
      if let choice = selectedChoice, !update.installed {
        Text(ModUpdateCandidate.displayTag(choice.tag, channel: choice.channel) + " · " + choice.sourceText)
          .font(.caption).foregroundStyle(.secondary)
        Spacer()
        Button("Check for updates", action: checkForUpdates).disabled(update.busy)
      }
      if feedback.stage == .check || feedback.stage == .download || feedback.stage == .verify {
        Link("Official downloads", destination: update.officialDownloadsURL)
      }
    }
  }

  @ViewBuilder private func releaseLink(_ choice: ModUpdateMaintenanceChoice) -> some View {
    if let url = ModUpdateCandidate.releasePageURL(tag: choice.tag, channel: choice.channel) {
      Link("Open release page", destination: url)
    }
  }

  private var reader: some View {
    VStack(alignment: .leading, spacing: 14) {
      Button { page = .versions } label: { Label("Back to Mod", systemImage: "chevron.left") }
        .keyboardShortcut(.cancelAction).focused($focused, equals: .back)
      Text(page == .notes ? "Release notes" : "Installation details").font(.title2.bold())
      ScrollView {
        VStack(alignment: .leading, spacing: 12) {
          if page == .notes {
            if let choice = selectedChoice, let notes = choice.publishedNotes {
              Text(ModUpdateCandidate.displayTag(choice.tag, channel: choice.channel)).font(.headline)
              Text(choice.sourceText).foregroundStyle(.secondary)
              Text(verbatim: notes).textSelection(.enabled)
              releaseLink(choice)
            }
          } else {
            installationDetails
          }
        }.frame(maxWidth: .infinity, alignment: .leading)
      }
    }
  }

  @ViewBuilder private var installationDetails: some View {
    Text(update.installedRelease ?? update.installedDisplay).font(.headline)
    let previous = feedback.technical == nil ? update.lastFailedCheck : nil
    if let technical = feedback.technical {
      Text("Technical details").font(.headline)
      Text(verbatim: technical).textSelection(.enabled)
    } else if let previous {
      let heading = Text("Saved history · Last failed download check · \(previous.date.formatted())").font(.headline)
      Text("\(heading)\n\(previous.supportText)").textSelection(.enabled)
    }
    if let support = feedback.supportText(runningTag: update.installedTag) ?? previous?.savedSupportText {
      Button(copiedDetails ? "Details copied" : "Copy support details") {
        NSPasteboard.general.clearContents()
        copiedDetails = NSPasteboard.general.setString(support, forType: .string)
      }
    }
    if !installationStatus.isEmpty { Text(verbatim: installationStatus).textSelection(.enabled) }
    if !update.localBackups.isEmpty {
      Text("Latest backup").font(.headline)
      ForEach(update.localBackups) { backup in
        Text(ModUpdateMaintenanceChoice.saved(backup).label).textSelection(.enabled)
      }
      Text("Choose this backup in the Version menu to restore it. Your current launcher will be kept. Older verified backups move to the Trash after a successful install.")
      if !update.includePrereleases && update.localBackups.contains(where: { $0.backup.release.channel == .pre }) {
        Text("Turn on Include prereleases in this list to see this backup in the Version menu.")
          .foregroundStyle(.secondary)
      }
    }
    Text("If installation fails, use Official downloads to install a signed launcher. Your profiles are stored separately.")
      .foregroundStyle(.secondary)
    Link("Official downloads", destination: update.officialDownloadsURL)
  }
}
#endif
