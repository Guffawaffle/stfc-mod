// Feed/manifest/version/path policy and owned temporary staging failures; no network, signing, game or app mutations.
// macOS: xcrun swiftc -parse-as-library src/launcher/macos/LauncherBuildIdentity.swift
//   src/launcher/macos/ModUpdate.swift tests/launcher_mod_update.swift -o /tmp/mod-update-tests && /tmp/mod-update-tests
// Linux Swift: swiftc -parse-as-library src/launcher/macos/ModUpdate.swift tests/launcher_mod_update.swift -o /tmp/mod-update-tests
import Foundation
#if os(macOS)
import Darwin
#endif

@main struct ModUpdateTests {
  static func require(_ value: Bool, _ message: String) throws {
    if !value { throw ModUpdateFailure(message) }
  }

  static func rejects(_ message: String, _ operation: () throws -> Void) throws {
    do { try operation() } catch { return }
    throw ModUpdateFailure("Accepted invalid input: " + message)
  }

  static func testVerification() throws {
    typealias Check = ModUpdateCheckFailure
    let root = URL(fileURLWithPath: "/Users/Example/private")
    let secret = "https://example.invalid/file?token=secret"
    let suite = "mod-check-" + UUID().uuidString
    let defaults = UserDefaults(suiteName: suite)!
    defer { defaults.removePersistentDomain(forName: suite) }
    let source = "v2.12.0-rc.3", target = "v2.12.0-rc.6"
    let cause = ModUpdateFailure(secret, reason: .signature, code: -67050)
    let error = Check(step: .mounted, cause: cause, retainedAt: root)
    let feedback = ModUpdateFeedback.failure(.verify, target: target, error: error, runningTag: source)
    guard let report = feedback.verification else { throw ModUpdateFailure("Missing diagnostic") }
    report.save(in: defaults)
    let secondSession = UserDefaults(suiteName: suite)!
    let previous = ModUpdateCheckReport.load(in: secondSession)
    let support = feedback.supportText(runningTag: target) ?? ""
    let history = previous?.savedSupportText ?? ""
    try require(previous == report && previous?.supportText == support && !support.contains("Saved history") && support.contains(source)
      && support.contains(target) && support.contains("Mounted application") && support.contains("-67050"),
      "Current verification details identify the failing check without a history label")
    try require(history.hasPrefix("Saved history") && history.contains(report.date.ISO8601Format())
      && history.contains("Running launcher at failure · \(source)") && history.contains("Target at failure · \(target)")
      && history.contains("Mounted application") && history.contains("-67050"),
      "Copied history dates the previous failure and names both versions at that time")
    let stored = String(decoding: try JSONEncoder().encode(report), as: UTF8.self)
    try require(feedback.technical?.contains(secret) == true && feedback.technical?.contains(root.path) == true
      && ![support, history, stored].contains { $0.contains("secret") || $0.contains("/Users") || $0.contains("Example") },
      "Local error text and temporary paths are absent from stored and copied reports")
    let native = NSError(domain: NSPOSIXErrorDomain, code: 13, userInfo: [NSLocalizedDescriptionKey: secret])
    let other = ModUpdateCheckReport(Check(step: .copy, cause: native), runningTag: secret, target: root.path)
    try require(other.runningTag == nil && other.target == nil && other.code == 13 && other.reason == .posix,
      "Unsafe version strings are discarded and system codes retained")
    other.save(in: secondSession)
    try require(ModUpdateCheckReport.clearAfterInstall(report, in: defaults) == other
      && ModUpdateCheckReport.clearAfterInstall(nil, in: defaults) == other
      && ModUpdateCheckReport.load(in: defaults) == other,
      "A successful installation preserves a newer failure saved by a different launcher")

    var steps: [Check.Step] = []
    try Check.withMountedImage(workspace: root) {
      steps.append(.assess)
    } attach: {
      steps.append(.attach)
    } inspect: { current in
      steps.append(current)
    } detach: {
      steps.append(.detach)
    }
    try require(steps == [.assess, .attach, .root, .detach], "Assess before mounting, inspect and eject once")
    try require(ModUpdateCheckReport.load(in: defaults) == other,
      "Checking a download successfully leaves the previous failure available")
    try require(ModUpdateCheckReport.clearAfterInstall(other, in: defaults) == nil
      && ModUpdateCheckReport.load(in: secondSession) == nil
      && ModUpdateCheckReport.clearAfterInstall(other, in: defaults) == nil,
      "An install or restore clears the observed failure across relaunch and repeated cleanup")
    func fail(_ step: Check.Step, _ reason: ModUpdateCheckReport.Reason,
      expectedDetaches: Int, retain: Bool, cleanupFails: Bool = false) throws {
      var attaches = 0, detaches = 0
      let problem = ModUpdateFailure("Injected failure", reason: reason)
      do {
        try Check.withMountedImage(workspace: root) {
          if step == .assess { throw problem }
        } attach: {
          attaches += 1
          if step == .attach { throw problem }
        } inspect: { current in
          if step != .detach { current = step; throw problem }
        } detach: {
          detaches += 1
          if step == .detach { throw problem }
          if cleanupFails { throw ModUpdateFailure("Eject failed") }
        }
        throw ModUpdateFailure("Missing verification failure")
      } catch let failure as Check {
        try require(failure.step == step && (failure.cause as? ModUpdateFailure)?.reason == reason
          && attaches == (step == .assess ? 0 : 1) && detaches == expectedDetaches && (failure.retainedAt != nil) == retain,
          "Preserve primary failure, ownership and detach count at \(step.rawValue)")
      }
    }
    try fail(.assess, .toolExit, expectedDetaches: 0, retain: false)
    try fail(.assess, .timeout, expectedDetaches: 0, retain: false)
    try fail(.assess, .stillRunning, expectedDetaches: 0, retain: true)
    try fail(.attach, .toolExit, expectedDetaches: 1, retain: true)
    try fail(.attach, .stillRunning, expectedDetaches: 0, retain: true)
    try fail(.mounted, .signature, expectedDetaches: 1, retain: false)
    try fail(.copied, .timeout, expectedDetaches: 1, retain: false)
    try fail(.copied, .stillRunning, expectedDetaches: 0, retain: true)
    try fail(.copy, .permission, expectedDetaches: 1, retain: true, cleanupFails: true)
    for reason: ModUpdateCheckReport.Reason in [.timeout, .stillRunning, .toolExit, .mountIdentity] {
      try fail(.detach, reason, expectedDetaches: 1, retain: true)
    }
  }

  static func testReopen() throws {
    let files = FileManager.default
    let root = files.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
    let app = root.appendingPathComponent("Test Launcher.app", isDirectory: true)
    try files.createDirectory(at: app, withIntermediateDirectories: true)
    defer { try? files.removeItem(at: root) }
    let installed = try ModUpdateFileIdentity(app)
    let backup = root.appendingPathComponent("Retained.app", isDirectory: true)
    let result = ModUpdateInstallResult(backup: backup, installedIdentity: installed, recoveryWarning: "")
    try require(result.containsLauncher(at: app) && result.containsLauncher(at: backup)
      && !result.containsLauncher(at: nil) && !result.containsLauncher(at: root.appendingPathComponent("Other.app")),
      "Another launcher can refer to this installation at either path after the exchange")
    let handoff = ModUpdateReopen()
    var opens: [String] = []
    var quits = 0
    func stopping() throws { try handoff.willTerminate { opens.append($0.path) } }

    try rejects("quit cancelled") {
      try handoff.request(app: app, installed: installed) { quits += 1 }
    }
    try stopping()
    try require(quits == 1 && opens.isEmpty, "A cancelled restart cannot leak into ordinary Quit")

    try handoff.request(app: app, installed: installed) {
      quits += 1
      try? handoff.request(app: app, installed: installed) { quits += 1 }
      try? stopping()
    }
    try stopping()
    try handoff.request(app: app, installed: installed) { quits += 1 }
    try require(quits == 2 && opens == [installed.path],
      "Only committed termination opens the installed app, once, even on reentry")

    let changed = ModUpdateReopen()
    var rejected = false
    try changed.request(app: app, installed: installed) {
      do {
        try files.moveItem(at: app, to: backup)
        try files.createDirectory(at: app, withIntermediateDirectories: false)
        try changed.willTerminate { opens.append($0.path) }
      } catch { rejected = true }
    }
    try require(rejected && opens.count == 1, "A different bundle cannot take the installed app's place during quit")
    try rejects("stale installation before quitting") {
      try ModUpdateReopen().request(app: app, installed: installed) { quits += 1 }
    }
    try require(quits == 2, "A changed installation is rejected before asking the launcher to quit")
  }

  static func main() async throws {
    try testVerification()
    try testReopen()
    do {
      let files = FileManager.default
      let root = try ModUpdateOwnedDirectory(parent: files.temporaryDirectory, prefix: "cleanup-test-")
      defer { try? root.removeIfOwned() }
      func preparation() throws -> ModUpdatePrepared {
        let workspace = try ModUpdateOwnedDirectory(parent: root.url, prefix: "prepared-")
        let app = workspace.url.appendingPathComponent("STFC Community Mod.app")
        try files.createDirectory(at: app, withIntermediateDirectories: false)
        try Data().write(to: workspace.url.appendingPathComponent("installer.dmg"))
        let release = ModUpdateReleaseIdentity(tag: "v2.12.0", channel: .release,
          source: String(repeating: "a", count: 40), profilesRevision: String(repeating: "b", count: 40), buildRun: "1")
        return ModUpdatePrepared(workspace: workspace, app: app, release: release,
          team: ModUpdateSystem.officialTeam, recoveryChoice: nil)
      }
      let cleanup = ModUpdatePreparationCleanup()
      let earlier = try preparation(), unused = try preparation(), replaced = try preparation()
      let retained = root.url.appendingPathComponent("retained")
      try files.moveItem(at: replaced.workspace.url, to: retained)
      try files.createDirectory(at: replaced.workspace.url, withIntermediateDirectories: false)
      cleanup.discard(earlier)
      cleanup.discard(replaced)
      cleanup.finishOnQuit(unused)
      try require(!files.fileExists(atPath: earlier.workspace.url.path) && !files.fileExists(atPath: unused.workspace.url.path),
        "Quit finishes queued cleanup and discards an unused verified download")
      try require(files.fileExists(atPath: replaced.workspace.url.path) && files.fileExists(atPath: retained.path),
        "Cleanup leaves redirected workspace names and retained files alone")
    }
    do {
      let first = try reserveModLauncher(forUpdate: false)
      let other = try reserveModLauncher(forUpdate: false)
      try rejects("replacing a launcher during game startup") { _ = try reserveModLauncher(forUpdate: true) }
      try first.close()
      try other.close()
      let update = try reserveModLauncher(forUpdate: true)
      try rejects("game launch during replacement") { _ = try reserveModLauncher(forUpdate: false) }
      try update.close()
      let files = FileManager.default
      let folder = files.temporaryDirectory.appendingPathComponent(UUID().uuidString)
      try files.createDirectory(at: folder, withIntermediateDirectories: false)
      defer { try? files.removeItem(at: folder) }
      let app = folder.appendingPathComponent("launcher")
      let staged = folder.appendingPathComponent("staged")
      let saved = folder.appendingPathComponent("saved")
      try Data().write(to: app)
      try Data().write(to: staged)
      let current = try reserveModLauncher(forUpdate: true, executable: app)
      let replacement = try reserveModLauncher(forUpdate: true, executable: staged)
      defer { try? current.close(); try? replacement.close() }
      try files.moveItem(at: app, to: saved)
      try files.moveItem(at: staged, to: app)
      try rejects("launch during post-install verification") { _ = try reserveModLauncher(forUpdate: false, executable: app) }
      try files.moveItem(at: app, to: staged)
      try files.moveItem(at: saved, to: app)
      try rejects("launch during rollback") { _ = try reserveModLauncher(forUpdate: false, executable: app) }
    }
    #if os(macOS)
    if CommandLine.arguments.count == 5, CommandLine.arguments[1] == "--exchange-child" {
      if CommandLine.arguments[2] == "before" { _exit(71) }
      try ModUpdateExchange(URL(fileURLWithPath: CommandLine.arguments[3]), URL(fileURLWithPath: CommandLine.arguments[4]))
      _exit(72) // Deliberate abrupt exit: no Swift/Foundation cleanup after activation.
    }
    // Cancellation stays sticky across registration and repeated requests.
    let cancelled = ModUpdateTransfer(limit: 4096)
    cancelled.cancel(); cancelled.cancel()
    for _ in 0..<2 {
      do {
        _ = try await cancelled.fetch(URL(string: "https://github.com/Guffawaffle/stfc-mod/releases")!)
        throw ModUpdateFailure("A cancelled transfer resumed successfully")
      } catch is CancellationError { }
      cancelled.cancel()
    }
    #endif
    let game = URL(fileURLWithPath: "/Applications/Managed.app")
    let alternate = URL(fileURLWithPath: "/Applications/Alternate.APP")
    func blocksInstall(_ bundle: URL?, _ id: String?, _ executable: URL? = nil) -> Bool {
      modUpdateRequiresQuit(game: game, gameID: "test.stfc", bundle: bundle, bundleID: id, executable: executable)
    }
    try require(blocksInstall(game, nil) && blocksInstall(nil, "test.stfc"),
      "The selected game or a game with missing bundle location was ignored")
    try require(blocksInstall(alternate, "test.stfc")
      && blocksInstall(alternate, nil, alternate.appendingPathComponent("Contents/MacOS/Star Trek Fleet Command")),
      "A second game copy was allowed to keep running during launcher replacement")
    try require(!blocksInstall(alternate, "test.launcher", alternate.appendingPathComponent("Contents/MacOS/Launcher")),
      "An unrelated app prevented launcher replacement")
    func historyRow(_ tag: String, _ date: String, draft: Bool = false, prerelease: Bool = false,
      body: Any? = nil) -> [String: Any] {
      var row: [String: Any] = ["tag_name": tag, "published_at": date, "draft": draft, "prerelease": prerelease]
      if let body { row["body"] = body }
      return row
    }
    let patchNotes = "# Fixes\n- Keep your saved settings when restoring.\nhttps://example.invalid/notes"
    let history = try JSONSerialization.data(withJSONObject: [
      historyRow("v2.7.0", "2026-12-04T04:58:20Z"), historyRow("v2.8.0", "2026-12-06T12:00:00Z", body: patchNotes),
      historyRow("v2.7.1", "2026-12-05T12:00:00Z"), historyRow("v2.6.2", "2026-12-03T16:28:13Z"),
      historyRow("v2.6.1", "2026-12-02T12:00:00Z"), historyRow("v2.6.0", "2026-12-01T12:00:00Z"),
      historyRow("v9.0.0", "2026-12-07T12:00:00Z", draft: true),
      historyRow("v2.9.0-rc.1", "2026-12-07T12:00:00Z", prerelease: true, body: "Preview test notes")
    ])
    let historyFeed = Data(#"{"schema":1,"channels":{"release":"v2.6.2"},"currentChannels":{"release":"v2.6.0"}}"#.utf8)
    let recent = try ModUpdateReleaseHistory.select(history, recommendation: historyFeed)
    try require(recent.map(\.tag) == ["v2.8.0", "v2.7.1", "v2.7.0", "v2.6.2", "v2.6.1", "v2.6.0"],
      "Five latest publications plus older recommendation, without previews or drafts")
    try require(!recent.contains(where: { $0.recommended }), "An older feed choice is selectable without a recommendation")
    try require(recent.first?.releaseNotes == patchNotes, "Fetched release body remains plain display text")
    try require(recent.last.map { ModUpdateMaintenanceChoice.published($0).publishedNotes == nil } == true,
      "A missing body has no release notes to open")
    var notesPages = ModUpdateReleaseHistory.Pages()
    try notesPages.append(history, recommendation: historyFeed)
    try require(try notesPages.select(recommendation: historyFeed).first?.releaseNotes == patchNotes,
      "Existing paginated discovery retains notes without a separate request")
    let malformedBodies: [Any] = [NSNull(), 17, ["unexpected": true]]
    for body in malformedBodies {
      let rows = try JSONSerialization.data(withJSONObject: [historyRow("v2.8.0", "2026-12-06T12:00:00Z", body: body)])
      let choices = try ModUpdateReleaseHistory.select(rows)
      try require(choices.first?.tag == "v2.8.0" && choices.first?.releaseNotes == "",
        "Malformed optional notes cannot alter release eligibility")
    }
    try require(ModUpdateReleaseHistory.boundedReleaseNotes(" \r\nFix\0 notes\t\rNext\r\n ") == "Fix notes\t\nNext",
      "Notes normalize line endings and remove non-display control characters")
    let boundedNotes = ModUpdateReleaseHistory.boundedReleaseNotes(
      String(repeating: "a", count: ModUpdateReleaseHistory.maximumReleaseNotesBytes - 1) + "é")
    try require(boundedNotes.utf8.count == ModUpdateReleaseHistory.maximumReleaseNotesBytes - 1
      && !boundedNotes.contains("�"), "Notes are UTF-8 bounded without a partial final character")
    let previewChoices = try ModUpdateReleaseHistory.select(history, recommendation: historyFeed, includePrereleases: true)
    try require(previewChoices.first?.tag == "v2.9.0-rc.1" && previewChoices.first?.channel == .pre,
      "Explicit preview discovery preserves the package's actual channel")
    try require(previewChoices.first?.releaseNotes == "Preview test notes", "Pre-release notes remain attached to their selected version")
    try require(previewChoices.last?.tag == "v2.6.0" && previewChoices.last?.recommended == false
      && previewChoices.last?.channel == .release, "Preview discovery keeps the stable recommendation")
    let mismatchedHistory = try JSONSerialization.data(withJSONObject: [
      historyRow("v2.9.0-rc.1", "2026-12-07T12:00:00Z"),
      historyRow("v2.9.0", "2026-12-07T12:00:00Z", prerelease: true),
      historyRow("v2.9.0-dev.1", "2026-12-07T12:00:00Z", prerelease: true),
      historyRow("v2.9.0-rc.2", "2026-12-07T12:00:00Z", draft: true, prerelease: true)])
    try require(try ModUpdateReleaseHistory.select(mismatchedHistory, recommendation: historyFeed,
      includePrereleases: true).map(\.tag) == ["v2.6.0"], "Preview opt-in rejects drafts, DEV and channel/tag mismatches")
    try require(try ModUpdateReleaseHistory.select(history).count == 5, "Explicit history choices work without recommendation feed")
    try require(try ModUpdateReleaseHistory.select(Data("[]".utf8), recommendation: historyFeed).first?.tag == "v2.6.0",
      "Feed recommendation remains selectable if history lookup is unavailable")
    try require(ModUpdateReleaseHistory.publishedTimestamp("2024-02-29T23:59:59Z"), "Valid leap-day publication")
    for invalidDate in ["2026-02-29T12:00:00Z", "2026-12-04T24:00:00Z", "2026-13-04T12:00:00Z", "2026-12-04"] {
      try require(!ModUpdateReleaseHistory.publishedTimestamp(invalidDate), "Invalid publication date rejected")
    }
    try rejects("conflicting history publication") {
      _ = try ModUpdateReleaseHistory.select(JSONSerialization.data(withJSONObject: [
        historyRow("v2.8.0", "2026-12-05T12:00:00Z"), historyRow("v2.8.0", "2026-12-06T12:00:00Z")]))
    }
    try rejects("recommendation is draft") {
      _ = try ModUpdateReleaseHistory.select(JSONSerialization.data(withJSONObject: [
        historyRow("v2.6.0", "2026-12-01T12:00:00Z", draft: true)]), recommendation: historyFeed)
    }
    let previewRows = (1...ModUpdateReleaseHistory.pageSize).map {
      historyRow("v3.0.0-rc.\($0)", "2026-12-07T12:00:00Z", prerelease: true)
    }
    let previewPage = try JSONSerialization.data(withJSONObject: previewRows)
    var pages = ModUpdateReleaseHistory.Pages()
    try pages.append(previewPage, recommendation: historyFeed)
    try require(!pages.complete && pages.nextPage == 2 && pages.byteCount == previewPage.count,
      "A full preview-only page continues without counting an undated recommendation")
    try rejects("intermediate preview-only history is not a complete final selection") { _ = try pages.select() }
    try pages.append(history, recommendation: historyFeed)
    try require(pages.complete && pages.pageCount == 2 && (try pages.select(recommendation: historyFeed)) == recent,
      "A second page supplies five stable choices and preserves the older recommendation")
    var noFeedPages = ModUpdateReleaseHistory.Pages()
    try noFeedPages.append(previewPage)
    try require(!noFeedPages.complete && noFeedPages.publishedCount == 0,
      "A full preview-only first page also continues without a recommendation feed")
    try noFeedPages.append(history)
    try require(try noFeedPages.select().map(\.tag) == Array(recent.prefix(5)).map(\.tag),
      "Stable choices on page two remain available when the recommendation feed is offline")
    try rejects("no pages after completion") { try pages.append(previewPage) }
    try rejects("empty final history") { _ = try ModUpdateReleaseHistory.select(Data("[]".utf8)) }
    try require(try ModUpdateReleaseHistory.Pages().select(recommendation: historyFeed).first?.tag == "v2.6.0",
      "A transport failure before page one retains recommendation fallback")
    for invalidPage in [Data("{}".utf8), Data("[17]".utf8), Data("[{}]".utf8),
      try JSONSerialization.data(withJSONObject: previewRows + [previewRows[0]])] {
      try rejects("release page must contain at most one hundred objects with valid metadata") {
        var invalid = ModUpdateReleaseHistory.Pages()
        try invalid.append(invalidPage)
      }
    }
    let firstStable = historyRow("v2.8.0", "2026-12-06T12:00:00Z")
    var repeatedPages = ModUpdateReleaseHistory.Pages()
    try repeatedPages.append(JSONSerialization.data(withJSONObject:
      Array(repeating: firstStable, count: ModUpdateReleaseHistory.pageSize)))
    try require(!repeatedPages.complete && (try repeatedPages.select()).count == 1,
      "One hundred equal duplicates count as one stable publication")
    let mixedPage = try JSONSerialization.data(withJSONObject: [firstStable] + Array(previewRows.dropFirst()))
    var duplicates = ModUpdateReleaseHistory.Pages()
    try duplicates.append(mixedPage)
    try require(!duplicates.complete, "A full page with one stable release continues")
    let duplicatePage = try JSONSerialization.data(withJSONObject: [firstStable,
      historyRow("v2.7.1", "2026-12-05T12:00:00Z"), historyRow("v2.7.0", "2026-12-04T12:00:00Z"),
      historyRow("v2.6.2", "2026-12-03T12:00:00Z"), historyRow("v2.6.1", "2026-12-02T12:00:00Z")])
    try duplicates.append(duplicatePage)
    try require(try duplicates.select().map(\.tag) == ["v2.8.0", "v2.7.1", "v2.7.0", "v2.6.2", "v2.6.1"],
      "Equal publication duplicates across pages count once")
    let fiveStableRows = [firstStable,
      historyRow("v2.7.1", "2026-12-05T12:00:00Z"), historyRow("v2.7.0", "2026-12-04T12:00:00Z"),
      historyRow("v2.6.2", "2026-12-03T12:00:00Z"), historyRow("v2.6.1", "2026-12-02T12:00:00Z")]
    var publicationOrder = ModUpdateReleaseHistory.Pages()
    try publicationOrder.append(JSONSerialization.data(withJSONObject: fiveStableRows + Array(previewRows.dropFirst(5))))
    try require(!publicationOrder.complete && publicationOrder.publishedCount == 5,
      "Finding five stable releases on a full page does not establish the newest publications")
    try publicationOrder.append(JSONSerialization.data(withJSONObject: [historyRow("v2.9.0", "2026-12-08T12:00:00Z")]))
    try require(try publicationOrder.select().map(\.tag) == ["v2.9.0", "v2.8.0", "v2.7.1", "v2.7.0", "v2.6.2"],
      "A newer publication on page two displaces the oldest of five choices from page one")
    var conflictingPages = ModUpdateReleaseHistory.Pages()
    try conflictingPages.append(mixedPage)
    try rejects("conflicting publication across pages") {
      try conflictingPages.append(JSONSerialization.data(withJSONObject: [historyRow("v2.8.0", "2026-12-05T12:00:00Z")]))
    }
    try require(conflictingPages.pageCount == 1, "An invalid page does not mutate the accumulated history")
    var recommendedPages = ModUpdateReleaseHistory.Pages()
    try recommendedPages.append(previewPage, recommendation: historyFeed)
    try rejects("a later page cannot publish the recommendation as a preview") {
      try recommendedPages.append(JSONSerialization.data(withJSONObject: [
        historyRow("v2.6.0", "2026-12-01T12:00:00Z", prerelease: true)]), recommendation: historyFeed)
    }
    var boundedPages = ModUpdateReleaseHistory.Pages()
    for _ in 0..<ModUpdateReleaseHistory.maximumPages { try boundedPages.append(previewPage) }
    try require(boundedPages.complete && boundedPages.pageCount == 10 && !boundedPages.discoveryNote.isEmpty,
      "Discovery stops with a visible partial-result note after ten full pages")
    try rejects("eleventh release page") { try boundedPages.append(previewPage) }
    var emptyBudgetProblem = ""
    do { _ = try boundedPages.select() } catch { emptyBudgetProblem = error.localizedDescription }
    try require(emptyBudgetProblem.contains(boundedPages.discoveryNote)
      && emptyBudgetProblem.contains("No published stable releases"),
      "No-feed final failure retains the discovery-budget note when all bounded pages are previews")
    var exhaustedHistory = ModUpdateReleaseHistory.Pages()
    for _ in 1..<ModUpdateReleaseHistory.maximumPages { try exhaustedHistory.append(previewPage) }
    try exhaustedHistory.append(JSONSerialization.data(withJSONObject: [firstStable]))
    try require(exhaustedHistory.complete && exhaustedHistory.pageCount == 10 && exhaustedHistory.discoveryNote.isEmpty,
      "A short tenth page exhausts known history without a truncation note")
    try require(try ModUpdateReleaseHistory.select(JSONSerialization.data(withJSONObject:
      Array(repeating: firstStable, count: ModUpdateReleaseHistory.maximumPublications))).count == 1,
      "An aggregate at the one thousand publication bound remains valid")
    try rejects("aggregate exceeds one thousand publications") {
      _ = try ModUpdateReleaseHistory.select(JSONSerialization.data(withJSONObject:
        Array(repeating: firstStable, count: ModUpdateReleaseHistory.maximumPublications + 1)))
    }
    var paddedRows = previewRows
    paddedRows[0]["padding"] = String(repeating: "x", count: ModUpdateReleaseHistory.maximumBytes / 2)
    let paddedPage = try JSONSerialization.data(withJSONObject: paddedRows)
    var byteBoundedPages = ModUpdateReleaseHistory.Pages()
    try byteBoundedPages.append(paddedPage)
    try rejects("release pages share one eight MiB input budget") { try byteBoundedPages.append(paddedPage) }
    try require(byteBoundedPages.pageCount == 1 && byteBoundedPages.byteCount == paddedPage.count,
      "An oversized combined response leaves the accepted page intact")
    var exactBudgetRows = [firstStable] + Array(previewRows.dropFirst())
    exactBudgetRows[0]["padding"] = ""
    let paddingOverhead = try JSONSerialization.data(withJSONObject: exactBudgetRows).count
    exactBudgetRows[0]["padding"] = String(repeating: "x", count: ModUpdateReleaseHistory.maximumBytes - paddingOverhead)
    let exactBudgetPage = try JSONSerialization.data(withJSONObject: exactBudgetRows)
    var exhaustedPages = ModUpdateReleaseHistory.Pages()
    try exhaustedPages.append(exactBudgetPage)
    try require(exhaustedPages.complete && exhaustedPages.remainingBytes == 0
      && !exhaustedPages.discoveryNote.isEmpty && (try exhaustedPages.select()).count == 1,
      "The eight MiB boundary retains valid choices and explains the incomplete search")
    try rejects("single oversized release page") {
      var oversized = ModUpdateReleaseHistory.Pages()
      try oversized.append(Data(repeating: 32, count: ModUpdateReleaseHistory.maximumBytes + 1))
    }
    let command = try ModMaintenanceCommand.parse(["--mod-maintenance", "--reinstall", "v2.6.2", "--game", "/Applications/Star Trek Fleet Command.app", "--json"])
    try require(command.action == .reinstall && command.tag == "v2.6.2" && command.json, "CLI binds explicit release and game")
    let preCommand = try ModMaintenanceCommand.parse(["--mod-maintenance", "--reinstall", "v2.9.0-rc.1",
      "--game", "/Applications/Game.app", "--json"])
    try require(preCommand.includePrereleases && preCommand.tag == "v2.9.0-rc.1", "Explicit RC reinstall opts only its own request into previews")
    let preList = try ModMaintenanceCommand.parse(["--mod-maintenance", "--releases", "--include-prereleases",
      "--game", "/Applications/Game.app"])
    try require(preList.action == .releases && preList.includePrereleases, "CLI can explicitly list previews")
    try require(ModUpdateCandidate.displayTag("v2.9.0-rc.1", channel: .pre) == "v2.9.0-rc.1 · Pre-release",
      "Canonical online, retained and confirmation RC labels identify Pre-release")
    try require(ModUpdateCandidate.displayTag("v2.9.0", channel: .pre) == "v2.9.0"
      && ModUpdateCandidate.displayTag("v2.9.0-rc.1", channel: .release) == "v2.9.0-rc.1",
      "Presentation does not invent a Pre identity from a base version or mismatched channel")
    try require(ModUpdateCandidate.installedDisplay(tag: "v2.9.0-rc.1", buildChannel: "pre", fallback: "2.9.0 · Pre")
      == "v2.9.0-rc.1 · Pre-release", "Installed canonical RC uses the exact declared tag")
    try require(ModUpdateCandidate.installedDisplay(tag: "", buildChannel: "study", fallback: "2.9.0")
      == "2.9.0 · Local test build", "Explicit local provenance is distinct from a canonical RC")
    try require(ModUpdateCandidate.installedDisplay(tag: "", buildChannel: "pre", fallback: "2.9.0 · Pre b12.1")
      == "2.9.0 · Pre b12.1 · Pre-release test build", "Unnamed Pre test remains distinct from a canonical RC")
    for badCommand in [
      ["--mod-maintenance", "--update"],
      ["--mod-maintenance", "--status", "--check", "--game", "/Applications/Game.app"],
      ["--mod-maintenance", "--update", "--include-prereleases", "--game", "/Applications/Game.app"],
      ["--mod-maintenance", "--reinstall", "v2.8.0/../x", "--game", "/Applications/Game.app"],
      ["--mod-maintenance", "--status", "--game", "relative/Game.app"],
      ["--mod-maintenance", "--status", "--game", "/Applications/../Game.app"],
      ["--mod-maintenance", "--status", "--game", "/Applications/Game.app", "--json", "--json"]
    ] { try rejects("invalid maintenance command") { _ = try ModMaintenanceCommand.parse(badCommand) } }
    let release = try ModUpdateVersion(tag: "v2.5.0", channel: .release)
    try require(try ModUpdateVersion(tag: "v2.4.99", channel: .release) < release, "Numeric release ordering")
    try require(try ModUpdateVersion(tag: "v2.5.0-rc.2", channel: .pre) < release, "RC precedes final release")
    try require(try ModUpdateVersion(tag: "v1.1.9.5-guffa.13", channel: .release) < release, "Compatibility Release precedes independent versions")
    try require(try ModUpdateVersion(tag: "v1.1.9.5-guffa.12", channel: .pre) < ModUpdateVersion(tag: "v2.2.0-rc.1", channel: .pre), "Compatibility Pre upgrade")
    for tag in ["v2.5.0/../other", "v02.5.0", "v2.5", "v2.5.0-dev.1", "v2.5.0-rc.0", "v2.5.0-rc.01"] {
      try rejects(tag) { _ = try ModUpdateVersion(tag: tag, channel: .pre) }
    }
    try rejects("RC on Release") { _ = try ModUpdateVersion(tag: "v2.5.0-rc.1", channel: .release) }
    try rejects("final on Pre") { _ = try ModUpdateVersion(tag: "v2.5.0", channel: .pre) }
    let index = Data(#"{"schema":1,"channels":{"release":"v2.5.0","pre":"v2.5.0-rc.1"}}"#.utf8)
    try require(try ModUpdateCandidate.select(in: index, subscription: .release).tag == "v2.5.0", "Release selects stable only")
    let stableOverPre = try ModUpdateCandidate.select(in: index, subscription: .pre)
    try require(stableOverPre.tag == "v2.5.0" && stableOverPre.channel == .release,
      "Pre subscription selects stable when it overtakes its previous release candidate")
    try require(try stableOverPre.version > ModUpdateVersion(tag: "v2.5.0-rc.1", channel: .pre),
      "Stable follows an older Pre build of the same base version")
    try require(try stableOverPre.version == ModUpdateVersion(tag: "v2.5.0", channel: .release),
      "Equal installed stable is current on Pre subscription")
    try require(try stableOverPre.version < ModUpdateVersion(tag: "v2.6.0-rc.1", channel: .pre),
      "Switching to Release cannot downgrade a newer installed Pre")
    func feed(_ release: String, _ pre: Any? = nil) throws -> Data {
      var channels: [String: Any] = ["release": release]
      if let pre { channels["pre"] = pre }
      return try JSONSerialization.data(withJSONObject: ["schema": 1, "channels": channels])
    }
    func currentFeed(_ current: Any) throws -> Data {
      try JSONSerialization.data(withJSONObject: ["schema": 1,
        "channels": ["release": "v2.6.2"], "currentChannels": current])
    }
    let bridgedRelease = try ModUpdateCandidate.select(in: currentFeed(["release": "v2.7.0"]), subscription: .release)
    for malformedLegacy in [nil, NSNull(), 17, [Any]()] as [Any?] {
      var malformed: [String: Any] = ["schema": 1, "currentChannels": ["release": "v2.7.0"]]
      if let malformedLegacy { malformed["channels"] = malformedLegacy }
      try rejects("current channels still require the compatibility table object") {
        _ = try ModUpdateCandidate.select(in: JSONSerialization.data(withJSONObject: malformed), subscription: .release)
      }
    }
    try require(try bridgedRelease.tag == "v2.7.0" && bridgedRelease.version > ModUpdateVersion(tag: "v2.6.2", channel: .release),
      "Current channels advance an automatic bridge to the current release")
    try require(try bridgedRelease.version < ModUpdateVersion(tag: "v2.8.0", channel: .release),
      "Current channels cannot downgrade a newer installed release")
    let bridgedPre = try ModUpdateCandidate.select(in: currentFeed(["release": "v2.7.0", "pre": "v2.8.0-rc.1"]), subscription: .pre)
    try require(bridgedPre.tag == "v2.8.0-rc.1" && bridgedPre.channel == .pre,
      "Current channels retain preview subscription selection")
    try require(try ModUpdateCandidate.select(in: currentFeed(["release": "v2.7.0"]), subscription: .pre).tag == "v2.7.0",
      "Missing current preview uses the current stable release")
    try require(try ModUpdateCandidate.select(in: currentFeed(["release": "v2.7.0", "pre": 17]), subscription: .release).tag == "v2.7.0",
      "Current Release ignores malformed unsubscribed Pre metadata")
    let malformedCurrent: [Any] = [NSNull(), 17, [Any](), [String: Any](),
      ["pre": "v2.8.0-rc.1"], ["release": 17], ["release": "invalid"]]
    for malformed in malformedCurrent {
      try rejects("invalid current channels cannot fall back to the compatibility bridge") {
        _ = try ModUpdateCandidate.select(in: currentFeed(malformed), subscription: .release)
      }
    }
    try rejects("malformed subscribed current Pre") {
      _ = try ModUpdateCandidate.select(in: currentFeed(["release": "v2.7.0", "pre": 17]), subscription: .pre)
    }
    let newerPre = try ModUpdateCandidate.select(in: feed("v2.5.0", "v2.6.0-rc.2"), subscription: .pre)
    try require(newerPre.tag == "v2.6.0-rc.2" && newerPre.channel == .pre,
      "Pre selects a newer preview while retaining the package's actual channel")
    try require(try newerPre.version > ModUpdateVersion(tag: "v2.5.0", channel: .release),
      "Stable install can move forward to an opted-in preview")
    try require(try newerPre.version < ModUpdateVersion(tag: "v2.6.0", channel: .release),
      "Pre subscription cannot downgrade a newer installed stable")
    let equalLegacy = try ModUpdateCandidate.select(in: feed("v1.1.9.5-guffa.13", "v1.1.9.5-guffa.13"), subscription: .pre)
    try require(equalLegacy.channel == .release, "Stable wins equal feed versions")
    for absent in [nil, ""] as [String?] {
      try require(try ModUpdateCandidate.select(in: feed("v2.5.0", absent), subscription: .pre).channel == .release,
        "Missing or empty Pre falls back to stable")
    }
    try require(try ModUpdateCandidate.select(in: feed("v2.5.0", 17), subscription: .release).tag == "v2.5.0",
      "Release ignores malformed unsubscribed Pre metadata")
    for malformed in ["v2.5.0-dev.1", "v2.5.0", "../foreign", 17] as [Any] {
      try rejects("malformed subscribed Pre") { _ = try ModUpdateCandidate.select(in: feed("v2.5.0", malformed), subscription: .pre) }
    }
    try rejects("Pre requires valid stable") { _ = try ModUpdateCandidate.select(in: feed("invalid", "v2.6.0-rc.1"), subscription: .pre) }
    try rejects("wrong index schema") {
      _ = try ModUpdateCandidate.select(in: Data(#"{"schema":2,"channels":{"release":"v2.5.0"}}"#.utf8), subscription: .release)
    }
    let installedTag = "v2.5.0", stableTag = "v2.6.0", previewTag = "v2.7.0-rc.1"
    let installedDate = "2026-12-04T14:00:00Z", olderDate = "2026-12-04T13:59:59Z"
    let candidates = try ModUpdateCandidate.selections(in: feed(stableTag, previewTag), subscription: .pre)
    var dates = try [installedTag: JSONSerialization.data(withJSONObject: historyRow(installedTag, installedDate)),
      stableTag: JSONSerialization.data(withJSONObject: historyRow(stableTag, installedDate)),
      previewTag: JSONSerialization.data(withJSONObject: historyRow(previewTag, olderDate, prerelease: true))]
    var publicationRequests: [String] = []
    func publication(_ url: URL) async throws -> Data {
      let tag = url.lastPathComponent
      try require(url.absoluteString == "https://api.github.com/repos/Guffawaffle/stfc-mod/releases/tags/\(tag)",
        "Publication lookup uses the exact GitHub tag endpoint")
      publicationRequests.append(tag)
      guard let data = dates[tag] else { throw ModUpdateFailure("Publication is unavailable") }
      return data
    }
    func selectPublished(_ choices: [ModUpdateCandidate.Selection] = candidates, installed: String = installedTag,
      channel: ModUpdateChannel? = .release) async throws -> ModUpdateCandidate.Selection? {
      try await ModUpdateCandidate.selectUpdate(from: choices, installedTag: installed, installedChannel: channel,
        metadata: publication)
    }
    try require(try await selectPublished()?.tag == stableTag,
      "A logically newer but earlier-published preview falls back to stable at the same publication second")
    try require(publicationRequests == [installedTag, previewTag, stableTag], "Lookups use the installed tag and ranked candidates")
    publicationRequests.removeAll()
    dates[previewTag] = try JSONSerialization.data(withJSONObject: historyRow(previewTag, installedDate, prerelease: true))
    try require(try await selectPublished()?.tag == previewTag, "A logically newer preview can share the installed version's publication second")
    try require(publicationRequests == [installedTag, previewTag], "A qualifying preview needs no duplicate stable lookup")
    let stableOnly = try ModUpdateCandidate.selections(in: feed(stableTag, previewTag), subscription: .release)
    publicationRequests.removeAll()
    try require(try await selectPublished(stableOnly)?.tag == stableTag, "Stable subscription never offers a preview")
    try require(publicationRequests == [installedTag, stableTag], "A stable subscription never queries preview metadata")
    publicationRequests.removeAll()
    try require(try await selectPublished(installed: previewTag, channel: .pre) == nil, "Lower and equal versions offer no update")
    try require(publicationRequests.isEmpty, "Lower and equal versions trigger no publication lookups")
    do {
      _ = try await ModUpdateCandidate.selectUpdate(from: candidates, installedTag: installedTag, installedChannel: .release) { url in
        if url.lastPathComponent == previewTag { throw CancellationError() }
        return try await publication(url)
      }
      throw ModUpdateFailure("A cancelled lookup continued selecting updates")
    } catch is CancellationError {
      try require(publicationRequests == [installedTag], "Cancellation ends the check instead of looking up stable")
    }
    for invalid in [historyRow(previewTag, installedDate, draft: true, prerelease: true),
      historyRow(previewTag, installedDate), historyRow(stableTag, installedDate, prerelease: true),
      historyRow(previewTag, "2026-02-29T14:00:00Z", prerelease: true),
      ["tag_name": previewTag, "draft": false, "prerelease": true, "published_at": NSNull()]] {
      dates[previewTag] = try JSONSerialization.data(withJSONObject: invalid)
      try require(try await selectPublished()?.tag == stableTag, "Invalid preview metadata falls back to verified stable")
    }
    dates.removeValue(forKey: previewTag)
    try require(try await selectPublished()?.tag == stableTag, "Unavailable preview metadata falls back to verified stable")
    dates[previewTag] = try JSONSerialization.data(withJSONObject: historyRow(previewTag, olderDate, prerelease: true))
    dates[stableTag] = try JSONSerialization.data(withJSONObject: historyRow(stableTag, olderDate))
    try require(try await selectPublished() == nil, "Older publication dates disqualify both channels")
    dates.removeValue(forKey: previewTag)
    dates.removeValue(forKey: stableTag)
    do {
      _ = try await selectPublished()
      throw ModUpdateFailure("Accepted an update check without any verified candidate publication")
    } catch let error as ModUpdateFailure {
      try require(error.message == "Publication is unavailable", "Report unavailable candidate publication")
    }
    dates.removeValue(forKey: installedTag)
    publicationRequests.removeAll()
    do {
      _ = try await selectPublished()
      throw ModUpdateFailure("Accepted an update check without the installed publication")
    } catch let error as ModUpdateFailure {
      try require(error.message == "Publication is unavailable", "Report unavailable installed publication")
    }
    try require(publicationRequests == [installedTag], "Unverified installed publication prevents candidate lookups")

    let preferenceDomain = "mod-update-channel-tests-" + UUID().uuidString
    guard let preferences = UserDefaults(suiteName: preferenceDomain) else { throw ModUpdateFailure("Create isolated update preferences") }
    defer { preferences.removePersistentDomain(forName: preferenceDomain) }
    try require(ModUpdatePreferences.channel(in: preferences) == .release, "Every new subscription defaults to stable Release")
    ModUpdatePreferences.save(.pre, in: preferences)
    try require(ModUpdatePreferences.channel(in: UserDefaults(suiteName: preferenceDomain)!) == (ModUpdatePreferences.channelSelectionEnabled ? .pre : .release),
      "Preview opt-in follows the feature flag")
    preferences.set("pre", forKey: ModUpdatePreferences.channelKey)
    try require(ModUpdatePreferences.channel(in: UserDefaults(suiteName: preferenceDomain)!) == (ModUpdatePreferences.channelSelectionEnabled ? .pre : .release),
      "A prior preference follows the policy")
    try require(preferences.string(forKey: ModUpdatePreferences.channelKey) == "pre",
      "Reading leaves the stored value")
    ModUpdatePreferences.save(.release, in: preferences)
    try require(ModUpdatePreferences.channel(in: preferences) == .release, "The effective subscription returns to Release")
    try require(preferences.string(forKey: ModUpdatePreferences.channelKey) == (ModUpdatePreferences.channelSelectionEnabled ? "release" : "pre"),
      "Disabled saving leaves the old value")
    preferences.set("dev", forKey: ModUpdatePreferences.channelKey)
    try require(ModUpdatePreferences.channel(in: preferences) == .release, "Unknown subscriptions default to stable")
    let fixture: [String: Any] = [
      "repository": "Guffawaffle/stfc-mod", "tag": "v2.5.0", "sourceBranch": "main",
      "sourceCommit": String(repeating: "a", count: 40), "profilesRevision": String(repeating: "b", count: 40),
      "buildRun": "46568755389", "prerelease": false,
      "featureSelection": ["profiles": true, "aai": false, "uiLab": false],
      "payloadSha256": [ModUpdateCandidate.asset: String(repeating: "c", count: 64)],
    ]
    func parse(_ object: [String: Any]) throws -> ModUpdateCandidate {
      try ModUpdateCandidate.read(JSONSerialization.data(withJSONObject: object), tag: "v2.5.0", channel: .release)
    }
    let candidate = try parse(fixture)
    var changedProfiles = fixture
    changedProfiles["profilesRevision"] = String(repeating: "e", count: 40)
    try require(try parse(changedProfiles).release.profilesRevision == String(repeating: "e", count: 40),
      "An official candidate carries its own Profiles source identity")
    var preManifest = fixture
    preManifest["tag"] = newerPre.tag; preManifest["sourceBranch"] = "play"; preManifest["prerelease"] = true
    let previewCandidate = try ModUpdateCandidate.read(JSONSerialization.data(withJSONObject: preManifest), tag: newerPre.tag, channel: newerPre.channel)
    try require(previewCandidate.channel == .pre && previewCandidate.version == newerPre.version,
      "Preview manifest retains its actual release identity after subscription selection")
    try rejects("Pre manifest under stable identity") {
      _ = try ModUpdateCandidate.read(JSONSerialization.data(withJSONObject: preManifest), tag: newerPre.tag, channel: .release)
    }
    try require(candidate.downloadURL.absoluteString == "https://github.com/Guffawaffle/stfc-mod/releases/download/v2.5.0/stfc-community-mod-installer.dmg", "Fixed repository/asset URL")
    let releasesURL = "https://github.com/Guffawaffle/stfc-mod/releases"
    try require(ModUpdateCandidate.officialDownloadsURL.absoluteString == releasesURL, "Official downloads opens the release list")
    try require(ModUpdateCandidate.releasePageURL(tag: "v2.6.0-rc.1", channel: .pre)?.absoluteString == releasesURL + "/tag/v2.6.0-rc.1", "Canonical Pre release page")
    for unsafe in ["https://example.invalid/", "../../foreign", "v2.5.0?redirect=foreign", "v2.5.0\r\nheader", "v2.6.0-rc.1", "v1.1.9.5-guffa.13"] {
      try require(ModUpdateCandidate.releasePageURL(tag: unsafe, channel: .release) == nil, "Only validated tags open version pages")
    }
    let transferError = NSError(domain: NSURLErrorDomain, code: -1005, userInfo: [
      NSLocalizedDescriptionKey: "Lost connection to https://example.invalid/file?token=secret at /Users/Example/game.dmg"
    ])
    let interrupted = ModUpdateFeedback.failure(.download, target: candidate.tag, error: transferError)
    let verified = ModUpdateFeedback.failure(.verify, target: candidate.tag, error: ModUpdateFailure("Hash mismatch"))
    try require(interrupted.heading == "Couldn’t download 2.5.0" && verified.stage == .verify
      && verified.heading == "Couldn’t check the download for 2.5.0", "Each failure names its own phase and target")
    let copied = interrupted.supportText(runningTag: "v2.4.0") ?? ""
    try require(copied.contains("v2.4.0") && copied.contains("v2.5.0") && copied.contains("-1005")
      && !copied.contains("/Users") && !copied.contains("token=") && !copied.contains("example.invalid"),
      "Copied details include versions and safe codes without local paths or signed URLs")
    for (key, value) in [("repository", "Other/fork"), ("tag", "v2.4.0"), ("sourceCommit", "../unsafe"), ("profilesRevision", ""), ("sourceBranch", "play"), ("buildRun", "0")] {
      var invalid = fixture; invalid[key] = value
      try rejects(key) { _ = try parse(invalid) }
    }
    var invalid = fixture; invalid["payloadSha256"] = [ModUpdateCandidate.asset: String(repeating: "0", count: 64)]
    try rejects("invalid hash") { _ = try parse(invalid) }
    invalid = fixture; invalid["featureSelection"] = ["profiles": true, "aai": true, "uiLab": false]
    try rejects("development extras") { _ = try parse(invalid) }
    try require(ModUpdateCandidate.supportedInstalledPath("/Applications/STFC Community Mod.app"), "Ordinary app path")
    for path in ["/Volumes/Installer/STFC Community Mod.app", "/private/var/folders/test/AppTranslocation/ID/d/STFC Community Mod.app", "/Applications/Outer.app/Contents/Inner.app", "relative.app", "/Applications/not-an-app"] {
      try require(!ModUpdateCandidate.supportedInstalledPath(path), "Unsafe self path: " + path)
    }
    let appPath = "/Applications/STFC Community Mod.app"
    let gamePath = "/Applications/Star Trek Fleet Command.app"
    let recoveryName = "STFC-Mod-recovery-9B027C1D-1211-473A-981A-E72E2DD4C224"
    let oldRelease = candidate.release
    let newRelease = ModUpdateReleaseIdentity(tag: "v2.6.0", channel: .release, source: String(repeating: "d", count: 40),
      profilesRevision: String(repeating: "e", count: 40), buildRun: "46568755390")
    let recovery = ModUpdateRecoveryRecord(schema: 1, repository: ModUpdateCandidate.repository,
      game: ModUpdateFileIdentity(path: gamePath, device: 7, inode: 88),
      current: ModUpdateStoredApp(identity: ModUpdateFileIdentity(path: appPath, device: 7, inode: 101),
        release: newRelease, sha256: String(repeating: "a", count: 64)),
      previous: ModUpdateStoredApp(identity: ModUpdateFileIdentity(path: "/Applications/" + recoveryName + "/STFC Community Mod.app", device: 7, inode: 102),
        release: oldRelease, sha256: String(repeating: "b", count: 64)),
      recoveryDirectory: recoveryName, team: "TQ48U9ZBBH")
    let encodedRecovery = try JSONEncoder().encode(recovery)
    try require(try ModUpdateRecoveryRecord.read(encodedRecovery, appPath: appPath, gamePath: gamePath) == recovery,
      "Recovery metadata preserves each verified release across a Profiles revision change")
    let backupA = recovery.previous!
    let backupB = recovery.current
    try require(ModUpdateRecoveryChoice.previousToRetain(currentSha256: backupB.sha256,
      replaced: backupB, retained: backupA) == backupA,
      "B-to-B repair preserves the last distinct verified A backup")
    try require(ModUpdateRecoveryChoice.previousToRetain(currentSha256: String(repeating: "c", count: 64),
      replaced: backupB, retained: backupA) == backupB,
      "B-to-C update retains the immediately replaced verified B")
    try require(ModUpdateRecoveryChoice.previousToRetain(currentSha256: backupB.sha256,
      replaced: nil, retained: backupA) == backupA,
      "Damaged baseline repair retains a separately verified local backup")
    try require(ModUpdateRecoveryChoice.previousToRetain(currentSha256: backupB.sha256,
      replaced: backupB, retained: nil) == backupB,
      "An identical signed local copy remains available when there is no distinct backup")
    let localA = ModUpdateRecoveryChoice(current: recovery.current.identity, currentSha256: backupB.sha256,
      game: recovery.game, backup: backupA, team: recovery.team)
    let localB = ModUpdateRecoveryChoice(current: recovery.current.identity, currentSha256: backupB.sha256,
      game: recovery.game, backup: backupB, team: recovery.team)
    let publishedA = ModUpdateMaintenanceChoice.published(ModUpdateReleaseChoice(tag: localA.tag,
      publishedAt: "", recommended: false, channel: localA.backup.release.channel))
    let publishedB = ModUpdateMaintenanceChoice.published(ModUpdateReleaseChoice(tag: localB.tag,
      publishedAt: "", recommended: false, channel: localB.backup.release.channel))
    let readyA = ModUpdateFeedback(heading: "Ready to install A", message: "Choose Install", choiceID: publishedA.id)
    let filterChanged = ModUpdateFeedback(heading: "Release filter changed", message: "Choose a version")
    try require(filterChanged.forSelection(publishedA).heading == "Version selected"
      && filterChanged.forSelection(.saved(localA)).heading == "Saved version selected",
      "A new selection must replace the previous filter hint")
    try require(readyA.forSelection(publishedB).heading == "Version selected"
      && readyA.forSelection(.saved(localA)).heading == "Saved version selected"
      && readyA.forSelection(nil).heading == "Choose a version" && readyA.forSelection(publishedA) == readyA,
      "A verified download is only shown for its exact published choice, even when a saved version has the same tag")
    let problemA = ModUpdateFeedback.failure(.download, target: localA.tag, choiceID: publishedA.id, error: transferError)
    try require(problemA.forSelection(publishedB).technical == nil && problemA.forSelection(publishedA) == problemA,
      "A download failure and its details stay with the attempted version")
    try require(ModUpdateRecoveryChoice.ordered([localB, localA], currentSha256: backupB.sha256, recorded: backupB) == [localA],
      "A recorded identical reinstall cannot hide the only distinct verified rollback")
    let thirdDigest = String(repeating: "c", count: 64)
    try require(ModUpdateRecoveryChoice.ordered([localA, localB], currentSha256: thirdDigest) == [localA],
      "Without a record only the newest verified transaction is offered, even after a downgrade")
    try require(ModUpdateRecoveryChoice.ordered([localA, localB], currentSha256: thirdDigest, recorded: backupB) == [localB],
      "A verified recorded predecessor wins over a newer sibling")
    try require(ModUpdateRecoveryChoice.ordered([localA], currentSha256: thirdDigest, recorded: backupB) == [localA],
      "An absent recorded predecessor cannot suppress a verified fallback")
    let changedTarget = ModUpdateRecoveryChoice(current: recovery.current.identity,
      currentSha256: String(repeating: "c", count: 64), game: recovery.game, backup: backupA, team: recovery.team)
    try require(localA != changedTarget, "Local restore confirmation binds the observed target bytes")
    let changedGame = ModUpdateRecoveryChoice(current: recovery.current.identity, currentSha256: backupB.sha256,
      game: ModUpdateFileIdentity(path: gamePath, device: 7, inode: 89), backup: backupA, team: recovery.team)
    try require(localA != changedGame, "Local restore confirmation binds the physical game installation")
    let priorPre = ModUpdateReleaseIdentity(tag: "v2.6.0-rc.2", channel: .pre, source: oldRelease.source,
      profilesRevision: oldRelease.profilesRevision, buildRun: oldRelease.buildRun)
    let preBackupIdentity = ModUpdateFileIdentity(
      path: "/Applications/STFC-Mod-recovery-9B027C1D-1211-473A-981A-E72E2DD4C225/STFC Community Mod.app",
      device: 7, inode: 103)
    let localPre = ModUpdateRecoveryChoice(current: localA.current, currentSha256: localA.currentSha256,
      game: localA.game, backup: ModUpdateStoredApp(identity: preBackupIdentity, release: priorPre,
        sha256: String(repeating: "f", count: 64)), team: localA.team)
    let publishedSame = ModUpdateReleaseChoice(tag: oldRelease.tag, publishedAt: "", recommended: true,
      channel: oldRelease.channel, releaseNotes: "Published release notes")
    let publishedPre = ModUpdateReleaseChoice(tag: priorPre.tag, publishedAt: "", recommended: false,
      channel: .pre, releaseNotes: "Preview release notes")
    let stableMenu = ModUpdateMaintenanceChoice.available(releases: [publishedSame, publishedPre],
      backups: [localA, localPre], includePrereleases: false)
    try require(stableMenu.count == 2 && stableMenu.allSatisfy { $0.channel == .release },
      "One picker hides both published and saved prereleases unless explicitly included")
    try require(ModUpdateMaintenanceChoice.available(releases: [], backups: [localPre], includePrereleases: false).isEmpty
      && ModUpdateMaintenanceChoice.available(releases: [], backups: [localPre], includePrereleases: true) == [.saved(localPre)],
      "A single saved preview is selectable only with the list filter enabled")
    let warning = ModUpdateFeedback.completed(release: "2.10.0", restored: true, recoveryWarning: "history unavailable")
    let success = ModUpdateFeedback.completed(release: "2.10.0", restored: false, recoveryWarning: "")
    try require(warning.message.contains("Installation details") && warning.technical == "history unavailable"
      && success.message.contains("Reopen") && success.technical == nil, "A successful swap surfaces any backup warning")
    let checkedPre = ModUpdateReleaseChoice(tag: "v2.11.0-rc.1", publishedAt: "", recommended: false, channel: .pre)
    let checkedMenu = ModUpdateMaintenanceChoice.available(releases: [publishedSame, publishedPre],
      backups: [localA, localPre], includePrereleases: false, checkedUpdate: checkedPre)
    try require(checkedMenu.filter { $0.channel == .pre } == [.published(checkedPre)],
      "The checked prerelease can be selected while unrelated published and saved previews stay hidden")
    let checkedWithNotes = ModUpdateMaintenanceChoice.available(releases: [publishedPre], backups: [localPre],
      includePrereleases: false, checkedUpdate: publishedPre)
    try require(checkedWithNotes == [.published(publishedPre)],
      "A checked preview already in history keeps one published choice and its release notes")
    let previewID = ModUpdateMaintenanceChoice.publishedID(tag: publishedPre.tag, channel: .pre)
    try require(ModUpdateMaintenanceChoice.selected(in: checkedWithNotes, historyID: "", checkedUpdate: publishedPre)
      == .published(publishedPre), "A checked preview supplies the primary action independently of history selection")
    try require(ModUpdateMaintenanceChoice.selected(in: checkedWithNotes, historyID: "", checkedUpdate: nil) == nil
      && ModUpdateMaintenanceChoice.selected(in: checkedWithNotes, historyID: previewID, checkedUpdate: nil)
        == .published(publishedPre), "Clearing the preview offer returns to Check and leaves deliberate selection available")
    let previewMenu = ModUpdateMaintenanceChoice.available(releases: [publishedSame, publishedPre],
      backups: [localA, localPre], includePrereleases: true)
    try require(previewMenu.count == 4 && Set(previewMenu.map(\.id)).count == 4,
      "Published and saved copies of the same tag retain distinct operation identities")
    try require(previewMenu[0].publishedNotes == "Published release notes"
      && previewMenu[1].publishedNotes == "Preview release notes"
      && previewMenu[2].publishedNotes == nil && previewMenu[3].publishedNotes == nil,
      "Only the selected publication can open notes, even with same-tag backups")
    try require(ModUpdateMaintenanceChoice.published(ModUpdateReleaseChoice(tag: oldRelease.tag,
      publishedAt: "", recommended: false)).publishedNotes == nil,
      "A publication with no body cannot open another release’s notes")
    try require(previewMenu[3].label.contains("Pre-release") && previewMenu[3].label.contains("Saved on this Mac"),
      "Saved RC choices retain explicit prerelease and local-source labels")
    try require(ModUpdateMaintenanceChoice.saved(localA).actionLabel(installedTag: oldRelease.tag,
      installedChannel: oldRelease.channel) == "Restore from this Mac",
      "A saved package always restores, even when a published release shares its version")
    let onlineChoice = ModUpdateMaintenanceChoice.published(publishedSame)
    try require(onlineChoice.actionLabel(installedTag: oldRelease.tag, installedChannel: oldRelease.channel) == "Reinstall",
      "The exact installed canonical version offers reinstall")
    try require(onlineChoice.actionLabel(installedTag: "v2.4.0", installedChannel: .release) == "Update"
      && onlineChoice.actionLabel(installedTag: "v2.9.0", installedChannel: .release) == "Install older version",
      "Online action copy follows canonical version ordering")
    try require(onlineChoice.actionLabel(installedTag: "2.9.0", installedChannel: nil) == "Install"
      && onlineChoice.actionLabel(installedTag: "v2.9.0-rc.1", installedChannel: .release) == "Install",
      "Unknown or mismatched installed identity never guesses an update or rollback")
    try require(ModUpdateMaintenanceChoice.published(publishedPre).actionLabel(installedTag: "v2.6.0",
      installedChannel: .release) == "Install older version",
      "A preview of the installed final version is explicitly an older version")
    let belowFloor = try ModUpdateReleaseHistory.select(history, recommendation: historyFeed)
    try require(!belowFloor.contains(where: { $0.recommended }) && belowFloor.last?.tag == "v2.6.0",
      "An older pinned version stays selectable even outside the recent history limit")
    let pinnedOnly = try ModUpdateReleaseHistory.select(Data("[]".utf8), recommendation: try feed("v2.8.9"))
    try require(pinnedOnly.map(\.tag) == ["v2.8.9"] && pinnedOnly.first?.recommended == false,
      "A valid older pinned version remains an explicit choice when history is empty")
    let unifiedRows = try JSONSerialization.data(withJSONObject: [
      historyRow("v2.9.0", "2026-12-08T12:00:00Z"), historyRow("v2.8.9", "2026-12-07T12:00:00Z")])
    let atFloor = try ModUpdateReleaseHistory.select(unifiedRows, recommendation: try feed("v2.9.0"))
    try require(atFloor.filter { $0.recommended }.map(\.tag) == ["v2.9.0"],
      "The first unified stable release can be recommended when published")
    try rejects("unified recommendation filtering does not repair invalid feeds") {
      _ = try ModUpdateReleaseHistory.select(unifiedRows,
        recommendation: Data(#"{"schema":2,"channels":{"release":"v2.9.0"}}"#.utf8))
    }
    try require(!stableMenu[0].label.contains("Recommended")
      && !ModUpdateMaintenanceChoice.canRecommend(tag: "v2.9.0-rc.1", channel: .pre),
      "Older stable choices and previews never become unified launcher defaults")
    try require(ModUpdateMaintenanceChoice.usesOlderLauncher(tag: "v2.8.0", channel: .release)
      && !ModUpdateMaintenanceChoice.usesOlderLauncher(tag: "v2.9.0", channel: .release)
      && !ModUpdateMaintenanceChoice.usesOlderLauncher(tag: "v2.9.0-rc.1", channel: .pre),
      "The older-controls warning follows the launcher base, including unified release candidates")
    let nextPreview = ModUpdateMaintenanceChoice.published(ModUpdateReleaseChoice(tag: "v2.9.0-rc.2",
      publishedAt: "", recommended: false, channel: .pre))
    try require(nextPreview.actionLabel(installedTag: "v2.9.0-rc.1", installedChannel: .pre) == "Update"
      && ModUpdateMaintenanceChoice.published(ModUpdateReleaseChoice(tag: "v2.9.0-rc.1",
        publishedAt: "", recommended: false, channel: .pre))
        .actionLabel(installedTag: "v2.9.0-rc.2", installedChannel: .pre) == "Install older version",
      "Successive same-base RCs preserve forward and rollback action labels")
    let crossChannel = ModUpdateRecoveryRecord(schema: recovery.schema, repository: recovery.repository,
      game: recovery.game, current: recovery.current,
      previous: ModUpdateStoredApp(identity: recovery.previous!.identity, release: priorPre, sha256: recovery.previous!.sha256),
      recoveryDirectory: recovery.recoveryDirectory, team: recovery.team)
    try require(try ModUpdateRecoveryRecord.read(JSONEncoder().encode(crossChannel), appPath: appPath, gamePath: gamePath) == crossChannel,
      "Previous verified Pre remains restorable after moving to stable with a different Profiles revision")
    let currentPre = ModUpdateReleaseIdentity(tag: "v2.7.0-rc.1", channel: .pre, source: newRelease.source,
      profilesRevision: newRelease.profilesRevision, buildRun: newRelease.buildRun)
    let previewRecovery = ModUpdateRecoveryRecord(schema: recovery.schema, repository: recovery.repository,
      game: recovery.game,
      current: ModUpdateStoredApp(identity: recovery.current.identity, release: currentPre, sha256: recovery.current.sha256),
      previous: recovery.previous, recoveryDirectory: recovery.recoveryDirectory, team: recovery.team)
    try require(try ModUpdateRecoveryRecord.read(JSONEncoder().encode(previewRecovery), appPath: appPath, gamePath: gamePath) == previewRecovery,
      "Previous verified stable remains restorable after moving to Pre with a different Profiles revision")
    let recoveryObject = try JSONSerialization.jsonObject(with: encodedRecovery) as! [String: Any]
    for mutation in 0..<8 {
      var invalid = recoveryObject
      switch mutation {
      case 0: invalid["schema"] = 2
      case 1: invalid["repository"] = "Other/fork"
      case 2: invalid["recoveryDirectory"] = "../foreign"
      case 3:
        var current = invalid["current"] as! [String: Any]
        current["sha256"] = "not-a-hash"; invalid["current"] = current
      case 4:
        var previous = invalid["previous"] as! [String: Any]
        var identity = previous["identity"] as! [String: Any]
        identity["path"] = "/Applications/Foreign.app"; previous["identity"] = identity; invalid["previous"] = previous
      case 5:
        var previous = invalid["previous"] as! [String: Any]
        var release = previous["release"] as! [String: Any]
        release["profilesRevision"] = "not-a-source-revision"; previous["release"] = release; invalid["previous"] = previous
      case 6:
        var previous = invalid["previous"] as! [String: Any]
        var release = previous["release"] as! [String: Any]
        release["channel"] = "ci"; previous["release"] = release; invalid["previous"] = previous
      default:
        var game = invalid["game"] as! [String: Any]
        game["path"] = "/Applications/Another Game.app"; invalid["game"] = game
      }
      try rejects("recovery mutation \(mutation)") {
        _ = try ModUpdateRecoveryRecord.read(JSONSerialization.data(withJSONObject: invalid), appPath: appPath, gamePath: gamePath)
      }
    }
    try rejects("oversized recovery record") {
      _ = try ModUpdateRecoveryRecord.read(Data(repeating: 32, count: ModUpdateRecoveryRecord.maximumBytes + 1), appPath: appPath, gamePath: gamePath)
    }
    let files = FileManager.default
    let parent = files.temporaryDirectory.resolvingSymlinksInPath().appendingPathComponent("mod-update-failure-test-" + UUID().uuidString)
    try files.createDirectory(at: parent, withIntermediateDirectories: false)
    defer { try? files.removeItem(at: parent) }
    do {
      let actual = parent.appendingPathComponent("real-temp", isDirectory: true)
      let alias = parent.appendingPathComponent("aliased-temp", isDirectory: true)
      try files.createDirectory(at: actual, withIntermediateDirectories: false)
      try files.createSymbolicLink(at: alias, withDestinationURL: actual)
      let workspace = try ModUpdateSystem.inspectionWorkspace(in: alias)
      let mount = workspace.url.appendingPathComponent("mounted", isDirectory: true)
      let app = mount.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      try files.createDirectory(at: app, withIntermediateDirectories: true)
      try require(try ModUpdateSystem.mountedApplication(in: mount) == app,
        "An aliased system temporary parent does not invalidate a real mounted app")
      let other = mount.appendingPathComponent("other.app", isDirectory: true)
      try files.moveItem(at: app, to: other)
      do {
        _ = try ModUpdateSystem.mountedApplication(in: mount)
        throw ModUpdateFailure("Accepted a missing mounted bundle")
      } catch let error as ModUpdateFailure where error.reason == .posix && error.code == Int(ENOENT) {}
      let file = actual.appendingPathComponent("regular-file")
      try Data().write(to: file)
      do {
        _ = try ModUpdateSystem.inspectionWorkspace(in: file)
        throw ModUpdateFailure("Created a workspace under a regular file")
      } catch let error as ModUpdateFailure where error.reason == .posix && error.code == Int(ENOTDIR) {}
      try files.createSymbolicLink(at: app, withDestinationURL: other)
      try rejects("redirected mounted bundle") { _ = try ModUpdateSystem.mountedApplication(in: mount) }
      try workspace.removeIfOwned()
    }
    var partialRoot: URL?
    do {
      let staging = try ModUpdateOwnedDirectory(parent: parent, prefix: "staged-")
      partialRoot = staging.url
      // The production staging scope establishes this ownership guard before starting copyItem.
      defer { try? staging.removeIfOwned() }
      let partialApp = staging.url.appendingPathComponent("STFC Community Mod.app")
      try files.createDirectory(at: partialApp, withIntermediateDirectories: false)
      try Data("partial copy".utf8).write(to: partialApp.appendingPathComponent("partial"))
      throw ModUpdateFailure("Injected disk-full/copy failure after creating part of the app")
    } catch {}
    try require(partialRoot != nil && !files.fileExists(atPath: partialRoot!.path), "A failed partial copy must leave no hidden staging parent")
    let replaced = try ModUpdateOwnedDirectory(parent: parent, prefix: "identity-")
    try files.moveItem(at: replaced.url, to: parent.appendingPathComponent("original-owned-folder"))
    try files.createDirectory(at: replaced.url, withIntermediateDirectories: false)
    let foreign = replaced.url.appendingPathComponent("foreign-sentinel")
    try Data("keep".utf8).write(to: foreign)
    try replaced.removeIfOwned()
    try require(files.fileExists(atPath: foreign.path), "Cleanup must not remove a concurrent replacement of its owned folder")
    let testApp = parent.appendingPathComponent("Installed.app", isDirectory: true)
    let testGame = parent.appendingPathComponent("Game.app", isDirectory: true)
    let testRecovery = try ModUpdateOwnedDirectory(parent: parent, prefix: "STFC-Mod-recovery-")
    let previousApp = testRecovery.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    for directory in [testApp, testGame, previousApp] { try files.createDirectory(at: directory, withIntermediateDirectories: false) }
    // Keep the temp root here. On macOS a /var parent can enumerate as /private/var.
    // Discovery must keep the original path even without a published receipt.
    try require(try ModUpdateSystem.retainedAppPaths(testApp) == [previousApp],
      "Retained app discovery survives missing initial recovery history")
    do {
      let root = try ModUpdateOwnedDirectory(parent: parent, prefix: "restore-test-")
      let installed = root.url.appendingPathComponent("Installed.app", isDirectory: true)
      try files.createDirectory(at: installed, withIntermediateDirectories: false)
      func savedCopy() throws -> ModUpdateOwnedDirectory {
        let directory = try ModUpdateOwnedDirectory(parent: root.url, prefix: "STFC-Mod-recovery-")
        try files.createDirectory(at: directory.url.appendingPathComponent("STFC Community Mod.app"),
          withIntermediateDirectories: false)
        return directory
      }
      let first = try savedCopy(), second = try savedCopy()
      // Reverse the roles to cover both UUID sort orders with identical contents.
      for (selected, staged) in [(first, second), (second, first)] {
        let original = selected.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
        try require(try ModUpdateSystem.retainedAppPaths(installed, excluding: staged) == [original],
          "Staging cannot hide a selected backup with the same digest")
      }
      let missing = root.url.appendingPathComponent("away")
      try files.moveItem(at: first.url, to: missing)
      try require(try ModUpdateSystem.retainedAppPaths(installed, excluding: second).isEmpty,
        "The staged copy cannot substitute for a missing selected backup")
      try files.moveItem(at: missing, to: first.url)
      for _ in 0..<127 { _ = try savedCopy() }
      try require(try ModUpdateSystem.retainedAppPaths(installed, excluding: second).count == 128,
        "Restoring with 128 retained apps leaves room for the staging copy")
      try rejects("129 retained apps without an active restore") {
        _ = try ModUpdateSystem.retainedAppPaths(installed)
      }
      try files.moveItem(at: second.url, to: root.url.appendingPathComponent("original-staging"))
      try files.createDirectory(at: second.url, withIntermediateDirectories: false)
      try rejects("a replacement at the staging path cannot be excluded") {
        _ = try ModUpdateSystem.retainedAppPaths(installed, excluding: second)
      }
    }
    #if os(macOS)
    try Data("interrupted record publication".utf8).write(to: ModUpdateSystem.recoveryURL(testApp))
    try require(try ModUpdateSystem.retainedAppPaths(testApp) == [previousApp],
      "Malformed active history cannot hide intact retained app paths")
    try files.removeItem(at: ModUpdateSystem.recoveryURL(testApp))
    let linkedRecovery = parent.appendingPathComponent("STFC-Mod-recovery-" + UUID().uuidString, isDirectory: true)
    try files.createSymbolicLink(at: linkedRecovery, withDestinationURL: testRecovery.url)
    try require(try ModUpdateSystem.retainedAppPaths(testApp) == [previousApp],
      "Recovery directory links are not admitted as local backups")
    try files.removeItem(at: linkedRecovery)
    let publicRecovery = try ModUpdateOwnedDirectory(parent: parent, prefix: "STFC-Mod-recovery-")
    let publicApp = publicRecovery.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
    try files.createDirectory(at: publicApp, withIntermediateDirectories: false)
    try require(chmod(publicRecovery.url.path, S_IRWXU | S_IRGRP | S_IXGRP) == 0, "Make an insecure retained directory fixture")
    try require(try ModUpdateSystem.retainedAppPaths(testApp) == [previousApp],
      "Retained directories with public access are not admitted")
    try rejects("unsigned retained copy") { _ = try ModUpdateSystem.installedRelease(previousApp, team: ModUpdateSystem.officialTeam) }
    let profilesReceipt = testApp.appendingPathComponent("Contents/Resources/notices/profiles/source.txt")
    try files.createDirectory(at: profilesReceipt.deletingLastPathComponent(), withIntermediateDirectories: true)
    try Data("Guffawaffle/stfc-profiles\n\(newRelease.profilesRevision)\n".utf8).write(to: profilesReceipt)
    try require(try ModUpdateSystem.profilesRevision(testApp) == newRelease.profilesRevision, "Read bounded Profiles source identity")
    try Data(repeating: 32, count: 1025).write(to: profilesReceipt)
    try rejects("oversized Profiles source identity") { _ = try ModUpdateSystem.profilesRevision(testApp) }
    let stored = ModUpdateRecoveryRecord(schema: 1, repository: ModUpdateCandidate.repository,
      game: try ModUpdateFileIdentity(testGame),
      current: ModUpdateStoredApp(identity: try ModUpdateFileIdentity(testApp), release: newRelease, sha256: String(repeating: "a", count: 64)),
      previous: ModUpdateStoredApp(identity: try ModUpdateFileIdentity(previousApp), release: oldRelease, sha256: String(repeating: "b", count: 64)),
      recoveryDirectory: testRecovery.url.lastPathComponent, team: "TQ48U9ZBBH")
    let originalApp = ModUpdateStoredApp(identity: ModUpdateFileIdentity(path: testApp.path,
      device: stored.previous!.identity.device, inode: stored.previous!.identity.inode),
      release: oldRelease, sha256: stored.previous!.sha256)
    try ModUpdateSystem.publishRecovery(stored, app: testApp, preservingExistingIn: testRecovery.url, baseline: originalApp)
    let firstArchive = try ModUpdateRecoveryRecord.read(
      ModUpdateSystem.readRecoveryData(testRecovery.url.appendingPathComponent("previous-recovery-record.json")),
      appPath: testApp.path, gamePath: testGame.path)
    try require(firstArchive.current == originalApp && firstArchive.game == stored.game && firstArchive.previous == nil,
      "The first recovery folder proves which launcher moved without adopting a sibling backup")
    let recordURL = ModUpdateSystem.recoveryURL(testApp)
    let restoredRecord = try ModUpdateRecoveryRecord.read(ModUpdateSystem.readRecoveryData(recordURL), appPath: testApp.path, gamePath: testGame.path)
    try require(restoredRecord == stored, "Atomically published receipt is readable after reopening")
    let priorReceipt = try ModUpdateSystem.readRecoveryData(recordURL)
    let replacement = ModUpdateRecoveryRecord(schema: stored.schema, repository: stored.repository, game: stored.game,
      current: ModUpdateStoredApp(identity: stored.current.identity, release: stored.current.release, sha256: String(repeating: "d", count: 64)),
      previous: stored.previous, recoveryDirectory: stored.recoveryDirectory, team: stored.team)
    // Warm Foundation's codecs before exhausting file descriptors in this standalone fixture.
    _ = try ModUpdateRecoveryRecord.read(JSONEncoder().encode(replacement), appPath: testApp.path, gamePath: testGame.path)
    func publishWithOneFreeDescriptor() throws -> String? {
      var saved = rlimit()
      try require(getrlimit(RLIMIT_NOFILE, &saved) == 0, "Read descriptor limit")
      var limited = saved
      limited.rlim_cur = min(saved.rlim_cur, rlim_t(64))
      try require(setrlimit(RLIMIT_NOFILE, &limited) == 0, "Bound descriptor exhaustion fixture")
      var held: [Int32] = []
      defer {
        for descriptor in held { close(descriptor) }
        _ = setrlimit(RLIMIT_NOFILE, &saved)
      }
      while true {
        let descriptor = open("/dev/null", O_RDONLY | O_CLOEXEC)
        if descriptor < 0 { break }
        held.append(descriptor)
      }
      try require(errno == EMFILE && !held.isEmpty, "Reach per-process descriptor exhaustion")
      close(held.removeLast()) // Existing receipt inspection releases this slot; the temporary record then retains it.
      do {
        try ModUpdateSystem.publishRecovery(replacement, app: testApp)
        return nil
      } catch { return error.localizedDescription }
    }
    let publicationFailure = try publishWithOneFreeDescriptor()
    try require(publicationFailure == "The recovery record directory is unavailable.", "Reach parent acquisition before receipt commit")
    try require(try ModUpdateSystem.readRecoveryData(recordURL) == priorReceipt, "A failed publication preserves exact prior recovery history")
    let malformedReceipt = Data("broken previous recovery metadata".utf8)
    try malformedReceipt.write(to: recordURL)
    let receiptPreservation = try ModUpdateOwnedDirectory(parent: parent, prefix: "record-evidence-")
    try ModUpdateSystem.publishRecovery(replacement, app: testApp, preservingExistingIn: receiptPreservation.url)
    try require(try ModUpdateSystem.readRecoveryData(receiptPreservation.url.appendingPathComponent("previous-recovery-record.json")) == malformedReceipt,
      "Malformed owned history is retained exactly without blocking fresh recovery publication")
    try require(try ModUpdateRecoveryRecord.read(ModUpdateSystem.readRecoveryData(recordURL), appPath: testApp.path,
      gamePath: testGame.path) == replacement, "Fresh observed recovery state replaces malformed history")
    let linkCopy = parent.appendingPathComponent("held-record")
    try files.linkItem(at: recordURL, to: linkCopy)
    try rejects("hardlinked receipt") { _ = try ModUpdateSystem.readRecoveryData(recordURL) }
    try files.removeItem(at: recordURL)
    let foreignRecord = parent.appendingPathComponent("foreign-record")
    try Data("foreign sentinel".utf8).write(to: foreignRecord)
    try files.createSymbolicLink(at: recordURL, withDestinationURL: foreignRecord)
    try rejects("symlinked receipt") { _ = try ModUpdateSystem.readRecoveryData(recordURL) }
    try rejects("foreign receipt replacement") { try ModUpdateSystem.publishRecovery(stored, app: testApp) }
    try require(try String(contentsOf: foreignRecord, encoding: .utf8) == "foreign sentinel", "Foreign receipt content is preserved")
    for point in ["before", "after"] {
      let recovery = try ModUpdateOwnedDirectory(parent: parent, prefix: "STFC-Mod-recovery-")
      let staged = recovery.url.appendingPathComponent("STFC Community Mod.app", isDirectory: true)
      let installed = parent.appendingPathComponent("Installed-\(point).app", isDirectory: true)
      try files.createDirectory(at: staged, withIntermediateDirectories: false)
      try files.createDirectory(at: installed, withIntermediateDirectories: false)
      try Data("new".utf8).write(to: staged.appendingPathComponent("payload"))
      try Data("old".utf8).write(to: installed.appendingPathComponent("payload"))
      let child = Process()
      child.executableURL = URL(fileURLWithPath: CommandLine.arguments[0])
      child.arguments = ["--exchange-child", point, staged.path, installed.path]
      try child.run(); child.waitUntilExit()
      try require(child.terminationStatus == (point == "before" ? 71 : 72), "Controlled interruption reached its boundary")
      let expected = point == "before" ? "old" : "new"
      try require(try String(contentsOf: installed.appendingPathComponent("payload"), encoding: .utf8) == expected,
        "Normal app path survives interruption at \(point)")
      if point == "after" {
        try require(try String(contentsOf: staged.appendingPathComponent("payload"), encoding: .utf8) == "old", "Recovery keeps prior bytes")
        try require(try ModUpdateSystem.retainedAppPaths(installed).contains(staged),
          "Interrupted exchange leaves the prior app discoverable without publishing recovery history")
        try ModUpdateExchange(staged, installed)
        try require(try String(contentsOf: installed.appendingPathComponent("payload"), encoding: .utf8) == "old", "Atomic rollback restores old app")
      }
    }
    #endif
    print("PASS: mod update feed, manifest, version policy, verification diagnostics, cleanup and restore discovery")
  }
}
