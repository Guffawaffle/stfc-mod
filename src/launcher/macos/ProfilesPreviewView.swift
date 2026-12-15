// The optional Profiles panel invokes the bundled coordinator; the shared catalog remains its only source.

#if PROFILES_PREVIEW
import AppKit
import Foundation
import SwiftUI
import UniformTypeIdentifiers

struct LaunchProfile: Decodable, Identifiable, Sendable {
  let id: String
  let name: String
  let kind: String
  let directory: String
  let gameDirectory: String
  let configPath: String?
  let revision: String
  let state: String
  let activity: String?

  var modFiles: ModFiles? {
    guard directory.hasPrefix("/") else { return nil }
    let configURL: URL? = configPath.flatMap { path in
      path.hasPrefix("/") ? URL(fileURLWithPath: path, isDirectory: false) : nil
    }
    return ModFiles(directoryURL: URL(fileURLWithPath: directory, isDirectory: true), configURL: configURL)
  }
}

struct ProfileReply: Decodable, Sendable {
  struct ProcessDiagnostic: Decodable, Sendable {
    struct Observation: Decodable, Sendable {
      let result: Int
      let errno: Int
      let expectedBytes: Int?
    }
    let schemaVersion: Int
    let platform: String
    let stage: String
    let processId: Int
    let procPidinfo: Observation?
    let kill: Observation?
    let procPidpath: Observation?

    var text: String {
      var lines = ["Process inspection v\(schemaVersion) (\(platform))", "Step: \(stage)", "Process: \(processId)"]
      for (name, observation) in [("proc_pidinfo", procPidinfo), ("kill(pid, 0)", kill), ("proc_pidpath", procPidpath)] {
        guard let observation else { continue }
        var line = "\(name): result=\(observation.result), errno=\(observation.errno)"
        if let expected = observation.expectedBytes { line += ", expectedBytes=\(expected)" }
        lines.append(line)
      }
      return lines.joined(separator: "\n")
    }
  }
  struct Problem: Decodable, LocalizedError, Sendable {
    let id: String?
    let code: String?
    let message: String
    let diagnostics: ProcessDiagnostic?

    var errorDescription: String? { message }

    var processDetails: String {
      guard let diagnostics else { return "" }
      return "Code: \(code ?? "process_unobservable")\n\(diagnostics.text)"
    }
  }
  struct Session: Decodable, Sendable { let id: String }
  let ok: Bool
  let error: Problem?
  let issues: [Problem]?
  let profiles: [LaunchProfile]?
  let profile: LaunchProfile?
  let processId: Int?
  let readiness: String?
  let sessions: [Session]?
  let ordinaryActivity: String?
  let labelWarning: String?

  var ordinaryStatus: ProfileActivity {
    ordinaryActivity.flatMap(ProfileActivity.init(rawValue:)) ?? .unavailable
  }

  var catalogWarningText: String {
    issues?.map { issue in
      guard let id = issue.id, !id.isEmpty else { return issue.message }
      return "\(id): \(issue.message)"
    }.joined(separator: "\n") ?? ""
  }
}

enum ProfileActivity: String, Equatable, Sendable {
  case running, stopped, unavailable
}

struct ProfileLaunchFailure: Identifiable {
  let id = UUID()
  let message: String
  let details: String

  init(_ error: Error) {
    guard let problem = error as? ProfileReply.Problem else {
      message = error.localizedDescription
      details = ""
      return
    }
    switch problem.code {
    case "stale_revision":
      message = "This profile changed. Refresh Profiles and check its game before trying again."
    case "game_exited":
      message = "The game closed before the profile was ready. Try again."
    case "isolation_failed":
      message = "The game couldn’t start with this profile. Wait for it to close, then try again."
    case "process_unobservable" where problem.diagnostics?.stage.hasPrefix("launch.readiness.") == true:
      message = "The launcher couldn’t tell if the game finished starting. Check whether the game is open before trying again."
    case "readiness_timeout":
      message = "The game didn’t finish starting this profile. Check whether it’s open before trying again."
    default:
      message = problem.message
    }
    var support = problem.processDetails
    if support.isEmpty, let code = problem.code { support = "Code: \(code)" }
    if message != problem.message {
      support = [support, problem.message].filter { !$0.isEmpty }.joined(separator: "\n\n")
    }
    details = support
  }
}

struct ProfileLaunchFailureSheet: View {
  @Environment(\.dismiss) private var dismiss
  let failure: ProfileLaunchFailure

  var body: some View {
    VStack(alignment: .leading, spacing: 14) {
      Text("Couldn’t start this profile").font(.headline)
      Text(failure.message).fixedSize(horizontal: false, vertical: true)
      if !failure.details.isEmpty {
        DisclosureGroup("Details for support") {
          ScrollView {
            Text(verbatim: failure.details).font(.caption.monospaced()).textSelection(.enabled)
              .frame(maxWidth: .infinity, alignment: .leading)
          }
          .frame(maxHeight: 150)
          .padding(.top, 6)
        }
      }
      HStack {
        Spacer()
        Button("OK") { dismiss() }.keyboardShortcut(.defaultAction)
      }
    }
    .padding(24)
    .frame(width: 420)
  }
}

enum ProfileCoordinator {
  static var directory: URL { Bundle.main.bundleURL.appendingPathComponent("Contents", isDirectory: true) }

  static func failure(_ message: String) -> NSError {
    NSError(domain: "STFCProfilesPreview", code: 1, userInfo: [NSLocalizedDescriptionKey: message])
  }

  // The coordinator returns structured failures on stdout. Reading that pipe while it runs also lets the
  // readiness wait finish without blocking the UI or filling a pipe that the game might inherit.
  private static func run(_ arguments: [String]) throws -> ProfileReply {
    let helper = directory.appendingPathComponent("stfc-profiles")
    guard FileManager.default.isExecutableFile(atPath: helper.path) else {
      throw failure("The profiles helper is missing. Reinstall the complete STFC Mod app.")
    }
    let process = Process()
    process.executableURL = helper
    process.arguments = arguments + ["--json"]
    process.environment = LauncherBuildIdentity.gameEnvironment().filter { !$0.key.hasPrefix("DYLD_") }
    process.standardInput = FileHandle.nullDevice
    process.standardError = FileHandle.nullDevice
    let output = Pipe()
    process.standardOutput = output
    try process.run()
    let data = output.fileHandleForReading.readDataToEndOfFile()
    process.waitUntilExit()
    guard let reply = try? JSONDecoder().decode(ProfileReply.self, from: data) else {
      throw failure("The profiles helper did not return a valid response. Check whether its game is still running before retrying.")
    }
    guard process.terminationReason == .exit, process.terminationStatus == 0, reply.ok else {
      if let error = reply.error { throw error }
      throw failure("The profile operation failed.")
    }
    return reply
  }

  static func call(_ arguments: [String]) async throws -> ProfileReply {
    try await withCheckedThrowingContinuation { continuation in
      DispatchQueue.global(qos: .userInitiated).async {
        do { continuation.resume(returning: try run(arguments)) }
        catch { continuation.resume(throwing: error) }
      }
    }
  }

  static func prepareGame(_ app: URL) async throws {
    try await withCheckedThrowingContinuation { (continuation: CheckedContinuation<Void, Error>) in
      DispatchQueue.global(qos: .userInitiated).async {
        do {
          try ensureGameHasLoaderEntitlements(gameApp: app, requireExactSelection: true)
          continuation.resume()
        } catch { continuation.resume(throwing: error) }
      }
    }
  }

  static func installedGameApp() -> URL? {
    guard let install = try? XsollaUpdater(gameName: "Star Trek Fleet Command").gamePath() else { return nil }
    return URL(fileURLWithPath: install)
      .appendingPathComponent("Star Trek Fleet Command.app", isDirectory: true)
      .resolvingSymlinksInPath().standardizedFileURL
  }

  static func game(for profile: LaunchProfile?, installed: @autoclosure () -> URL? = installedGameApp()) -> LauncherGame? {
    if let profile { return .named(directory: profile.gameDirectory, installed: installed()) }
    return .ordinary(installed: installed())
  }

  // All ordinary copies share one login. Named sessions are isolated by the helper.
  static func launchState() async throws -> ProfileReply {
    try await call(["launcher-state", "--all-games"])
  }

  static func reserveOrdinary() throws -> FileHandle {
    guard let directory = ModFiles.ordinary?.directoryURL else {
      throw failure("Couldn’t find the settings folder for the ordinary game.")
    }
    guard let access = try LauncherGame.reserveOrdinary(in: directory) else {
      throw failure("The ordinary game is starting or running. Quit it before trying again.")
    }
    return access
  }

  // Both launcher entry points use the same exact game selection, bundled runtime and isolation handshake.
  // The coordinator owns the installation reservation through the launched session; the UI does not acquire one.
  @MainActor static func launch(profile: LaunchProfile, game: LauncherGame) async throws -> ProfileReply {
    let runtime = directory.appendingPathComponent("libstfc-community-mod.dylib")
    guard FileManager.default.fileExists(atPath: runtime.path),
      FileManager.default.isExecutableFile(atPath: directory.appendingPathComponent("stfc-profiles").path)
    else {
      throw failure("The profiles helper or runtime is missing. Reinstall the complete STFC Mod app.")
    }
    guard let browser = try ProfileBrowserPrompt.choice(for: profile) else { throw CancellationError() }
    let launcher = try reserveModLauncher(forUpdate: false)
    defer { try? launcher.close() }
    // Check before changing entitlements. The helper checks this revision again
    // under its catalog lock so --game cannot override a concurrent edit.
    let state = try await call(["launcher-state"])
    guard let current = state.profiles?.first(where: { $0.id == profile.id }),
      current.revision == profile.revision, Self.game(for: current) == game else {
      throw failure("This profile or its game changed. Refresh Profiles and try again.")
    }
    try await prepareGame(game.app)
    guard Self.game(for: current) == game else {
      throw failure("The game changed during setup. Refresh Profiles and try again.")
    }
    let reply = try await call([
      "launcher-launch", "--profile", profile.id, "--expected-revision", profile.revision,
      "--game", game.directory.path, "--runtime", runtime.path,
    ] + browser.arguments)
    guard reply.readiness == "ready", let pid = reply.processId, pid > 0, reply.profile?.id == profile.id else {
      throw failure("The game did not confirm profile isolation. Check whether it is still running before retrying.")
    }
    return reply
  }
}

@MainActor
struct ProfilesPreviewView: View {
  @Environment(\.dismiss) private var dismiss
  @EnvironmentObject private var modUpdate: ModUpdateController
  @Binding var launchProfileID: String?
  var startInMod = false
  var initialGameApp: URL? = nil
  var closeWindow: (() -> Void)? = nil
  private enum Pane: Hashable { case profiles, mod }
  @State private var pane: Pane = .profiles
  @State private var modPageLoaded = false
  @State private var readingMod = false
  @State private var profiles: [LaunchProfile] = []
  @State private var selectedID = ""
  @State private var newName = ""
  @State private var game: LauncherGame?
  @State private var creating = false
  @State private var newGame: LauncherGame?
  @AppStorage("launcher.ordinaryGameName") private var ordinaryName = ""
  @AppStorage(LauncherGame.ordinaryKey) private var ordinaryPath: String?
  @State private var busy = true
  @State private var status = ""
  @State private var problem = ""
  @State private var diagnostics = ""
  @State private var launchFailure: ProfileLaunchFailure?
  @State private var catalogWarning = ""
  @State private var labelWarning = ""
  @State private var browserDescription = ""
  @State private var showArchived = false

  private var selected: LaunchProfile? { profiles.first { $0.id == selectedID } }
  private var ordinaryLabel: String { ordinaryName.isEmpty ? "Default" : ordinaryName }
  private var isOrdinary: Bool { !showArchived && selectedID.isEmpty && initialGameApp == nil }
  private var gameApp: URL? { game?.app }
  private var operationBusy: Bool { busy || modUpdate.busy }
  private var profileActionsDisabled: Bool { operationBusy || modUpdate.installed }
  private var paneSelection: Binding<Pane> {
    Binding(get: { pane }, set: { value in
      guard !operationBusy, !modUpdate.installed else { return }
      if value == .mod { modPageLoaded = true }
      pane = value
    })
  }

  var body: some View {
    VStack(spacing: 16) {
      if initialGameApp == nil && !readingMod {
        Picker("View", selection: paneSelection) {
          Text("Play").tag(Pane.profiles)
          Text("Mod").tag(Pane.mod)
        }
        .pickerStyle(.segmented)
        .disabled(operationBusy || modUpdate.installed || creating || showArchived)
      }
      ZStack {
        ScrollView {
          profileControls
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .disabled(profileActionsDisabled || pane != .profiles)
        .opacity(pane == .profiles ? 1 : 0)
        .allowsHitTesting(pane == .profiles)
        .accessibilityHidden(pane != .profiles)
        if modPageLoaded {
          ModUpdatePanel(update: modUpdate, gameApp: modUpdateGameApp, presentation: .embedded, active: pane == .mod,
            readingChanged: { readingMod = $0 })
            .disabled(pane != .mod || busy)
            .opacity(pane == .mod ? 1 : 0)
            .allowsHitTesting(pane == .mod)
            .accessibilityHidden(pane != .mod)
        }
      }
      .frame(maxWidth: .infinity, maxHeight: .infinity)
      if !readingMod { gameFooter }
    }
    .padding(24)
    .frame(width: 590, height: 560)
    .interactiveDismissDisabled(operationBusy || readingMod)
    .sheet(item: $launchFailure) { failure in ProfileLaunchFailureSheet(failure: failure) }
    .task {
      if let initialGameApp {
        // Explicit --game applies to this maintenance command alone.
        game = LauncherGame(initialGameApp)
        busy = false
        showModPage()
        return
      }
      selectedID = launchProfileID ?? ""
      if isOrdinary { game = ProfileCoordinator.game(for: nil) }
      await refresh()
      if startInMod || modUpdate.installed { showModPage() }
    }
    .onChange(of: selectedID) { _, _ in
      refreshBrowserDescription()
      if !busy { selectGame() }
    }
    .onChange(of: modUpdate.installed) { _, value in if value { showModPage() } }
  }

  private var gameFooter: some View {
    VStack(spacing: 10) {
      if !creating && !showArchived {
        HStack {
          Text(initialGameApp == nil ? selected?.name ?? ordinaryLabel : "Game").lineLimit(1)
            .frame(maxWidth: 150, alignment: .leading)
          Text(gamePath)
            .lineLimit(1).truncationMode(.middle).textSelection(.enabled)
            .foregroundStyle(.secondary).help(gamePath)
          Spacer(minLength: 0)
          if pane == .profiles && isOrdinary {
            Button("Choose Game…") {
              if let chosen = chooseGame() { changeOrdinaryGame(to: chosen) }
            }.disabled(profileActionsDisabled)
          }
        }
        .frame(height: 28)
      }
      HStack {
        if pane == .profiles, isOrdinary, !creating, ordinaryPath != nil {
          Button("Use Xsolla Game") { changeOrdinaryGame(to: nil) }.disabled(profileActionsDisabled)
        }
        if pane == .mod && !problem.isEmpty {
          Text(problem).font(.caption).foregroundStyle(.red).lineLimit(2).help(problem)
        }
        Spacer()
        Button("Done") {
          guard !operationBusy else { return }
          if let closeWindow { closeWindow() } else { dismiss() }
        }
          .disabled(operationBusy).keyboardShortcut(.cancelAction)
      }
      .frame(height: 28)
    }
  }

  private func showModPage() {
    modPageLoaded = true
    pane = .mod
  }

  private var gamePath: String {
    if let gameApp { return gameApp.path }
    let missing = initialGameApp?.path ?? selected?.gameDirectory ?? ordinaryPath ?? ""
    return missing.isEmpty ? "Game unavailable" : "Missing game · \(missing)"
  }

  private var missingGameHelp: String {
    if initialGameApp != nil { return "Run the command again with an installed STFC app." }
    if isOrdinary { return "In Play, select \(ordinaryLabel) and choose an installed game." }
    return "Restore this profile’s game and refresh Play, or select a profile with a working game in Play."
  }

  private func modUpdateGameApp() throws -> URL {
    guard !busy else { throw ModUpdateFailure("Wait for the profile operation to finish first.") }
    let current: LauncherGame?
    if let initialGameApp { current = LauncherGame(initialGameApp) }
    else { current = ProfileCoordinator.game(for: selected) }
    guard let game, game == current else { throw ModUpdateFailure(missingGameHelp) }
    return game.app
  }

  private var profileControls: some View {
    VStack(alignment: .leading, spacing: 16) {
      Text(creating ? "New Profile" : "Profiles").font(.title2)
      if creating {
        TextField("New profile name", text: $newName).onSubmit { createProfile() }
        HStack {
          Text(newGame?.app.path ?? "Choose a game for this profile")
            .lineLimit(1).truncationMode(.middle).help(newGame?.app.path ?? "")
          Spacer()
          Button("Choose Game…") {
            if let chosen = chooseGame() { newGame = chosen; problem = "" }
          }
        }
        Text("Keep the game in a permanent folder. You can’t change its path here after creating the profile. Each profile has its own login, settings and browser storage.")
          .font(.caption).foregroundStyle(.secondary)
        HStack {
          Button("Create") { createProfile() }
            .disabled(newGame == nil || newName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
          Button("Cancel") { creating = false; newName = ""; newGame = nil; problem = ""; diagnostics = "" }
        }
      } else {
        existingProfiles
      }
      operationFeedback
    }
  }

  @ViewBuilder private var existingProfiles: some View {
    profileSelection
    if isOrdinary {
      Text("Choose Game changes the app for your existing login. Select Done to return to Quick Launch.")
        .foregroundStyle(.secondary)
    } else if !showArchived {
      if game == nil {
        Text("Restore the game at its saved location, then choose Refresh.").foregroundStyle(.orange)
      } else {
        Text("Done selects this profile for Quick Launch. Its game was set when you created it.")
          .font(.caption).foregroundStyle(.secondary)
      }
      HStack {
        Text(browserDescription).font(.caption).foregroundStyle(.secondary)
        Spacer(minLength: 0)
        Button("Sign-in Browser…") { configureBrowser() }.disabled(selected == nil)
      }
    }
    HStack {
      if selected != nil {
        Button("Launch Profile") { launchProfile() }.disabled(game == nil || showArchived)
        Button("Open Profile Folder") { openProfileFolder() }
      }
      Button("Refresh") {
        busy = true
        Task { await refresh() }
      }
    }
    if selected != nil { profileManagement }
    if !showArchived {
      Divider()
      Button("New Profile…") {
        status = ""
        problem = ""
        diagnostics = ""
        newGame = ProfileCoordinator.game(for: nil)
        creating = true
      }
    }
  }

  private var profileSelection: some View {
    Group {
      Picker("Show", selection: Binding(get: { showArchived }, set: { archived in
        showArchived = archived
        selectedID = archived ? "" : launchProfileID ?? ""
        busy = true
        Task { await refresh() }
      })) {
        Text("Active").tag(false)
        Text("Archived").tag(true)
      }
      .pickerStyle(.segmented)
      Picker("Profile", selection: Binding(get: { selectedID }, set: { id in
        status = ""
        problem = ""
        diagnostics = ""
        selectedID = id
      })) {
        Text(showArchived ? "Choose an archived profile" : "\(ordinaryLabel) · Ordinary game").tag("")
        ForEach(profiles) { profile in Text(profile.name).tag(profile.id) }
      }
    }
  }

  private var profileManagement: some View {
    Group {
      HStack {
        if showArchived {
          Button("Restore Profile") { changeProfile(.restore) }.disabled(selected == nil)
          Button("Delete Permanently…", role: .destructive) { changeProfile(.delete) }.disabled(selected == nil)
        } else {
          Button("Archive Profile…") { changeProfile(.archive) }.disabled(selected == nil)
        }
      }
      Text(showArchived
        ? "Archived profiles keep their login, settings and files. Restore one to launch it, or delete it permanently."
        : "Archive removes a profile from quick launch while keeping its login, settings and files. You can restore it later.")
        .font(.caption).foregroundStyle(.secondary)
    }
  }

  private var operationFeedback: some View {
    Group {
      if busy { ProgressView().controlSize(.small) }
      if !status.isEmpty { Text(status).textSelection(.enabled) }
      if !problem.isEmpty { Text(problem).foregroundStyle(.red).textSelection(.enabled) }
      if !diagnostics.isEmpty {
        DisclosureGroup("Diagnostic details") {
          Text(diagnostics).font(.caption.monospaced()).textSelection(.enabled)
          Button("Copy details") {
            NSPasteboard.general.clearContents()
            NSPasteboard.general.setString("\(problem)\n\n\(diagnostics)", forType: .string)
          }
        }
      }
      if !labelWarning.isEmpty { Text(labelWarning).font(.caption).foregroundStyle(.orange).textSelection(.enabled) }
      if !catalogWarning.isEmpty {
        VStack(alignment: .leading, spacing: 4) {
          Label("Some profiles need attention", systemImage: "exclamationmark.triangle")
          Text(catalogWarning).font(.caption).textSelection(.enabled)
        }
        .foregroundStyle(.orange)
      }
    }
  }

  @MainActor private func refresh() async {
    busy = true
    problem = ""
    diagnostics = ""
    catalogWarning = ""
    defer { busy = false }
    do {
      let reply = try await ProfileCoordinator.call(["launcher-state"] + (showArchived ? ["--archived"] : []))
      guard let listed = reply.profiles else { throw ProfileCoordinator.failure("The profiles list was missing.") }
      profiles = listed.filter { $0.kind == "isolated" }
      if !profiles.contains(where: { $0.id == selectedID }) {
        selectedID = showArchived ? profiles.first?.id ?? "" : ""
      }
      selectGame()
      refreshBrowserDescription()
      catalogWarning = reply.catalogWarningText
    } catch { report(error) }
  }

  private func createProfile() {
    let name = newName.trimmingCharacters(in: .whitespacesAndNewlines)
    guard !name.isEmpty, !profileActionsDisabled, let newGame else { return }
    guard newGame.isAvailable else {
      problem = "Choose an available game for this profile."
      return
    }
    busy = true
    status = ""
    problem = ""
    diagnostics = ""
    labelWarning = ""
    Task { @MainActor in
      do {
        let reply = try await ProfileCoordinator.call(newGame.createArguments(name: name))
        guard let created = reply.profile else { throw ProfileCoordinator.failure("The new profile was missing from the reply.") }
        profiles.append(created)
        selectedID = created.id
        selectGame()
        showArchived = false
        newName = ""
        creating = false
        self.newGame = nil
        status = "Created \(created.name)."
        labelWarning = reply.labelWarning ?? ""
        await refresh()
      } catch {
        report(error)
        busy = false
      }
    }
  }

  private func selectGame() {
    guard initialGameApp == nil, !showArchived else { return }
    let next = ProfileCoordinator.game(for: selected)
    if game != next && (game != nil || launchProfileID != selected?.id) {
      modUpdate.selectedGameChanged()
    }
    game = next
    launchProfileID = selected?.id
  }

  private func chooseGame() -> LauncherGame? {
    guard !profileActionsDisabled else { return nil }
    let panel = NSOpenPanel()
    panel.title = "Choose a Star Trek Fleet Command app"
    panel.canChooseFiles = true
    panel.canChooseDirectories = false
    panel.allowsMultipleSelection = false
    panel.allowedContentTypes = [.applicationBundle]
    guard panel.runModal() == .OK, let app = panel.url else { return nil }
    // The open panel runs a nested event loop, where shared maintenance can become busy.
    guard !profileActionsDisabled else { return nil }
    guard let chosen = LauncherGame(app.resolvingSymlinksInPath()) else {
      problem = "Choose an installed Star Trek Fleet Command app containing the game executable."
      return nil
    }
    return chosen
  }

  private func changeOrdinaryGame(to chosen: LauncherGame?) {
    guard isOrdinary, !profileActionsDisabled, !creating else { return }
    busy = true
    Task { @MainActor in
      defer { busy = false }
      do {
        // Ordinary sessions share one login. Changing the app must not make
        // an already running session disappear from the activity check.
        let access = try ProfileCoordinator.reserveOrdinary()
        defer { try? access.close() }
        let previous = ordinaryPath
        let state = try await ProfileCoordinator.launchState()
        guard state.ordinaryStatus == .stopped else {
          throw ProfileCoordinator.failure(state.ordinaryStatus == .running
            ? "Quit the ordinary game before changing its app."
            : "Couldn’t check whether the ordinary game is open. Check running games and try again.")
        }
        guard ordinaryPath == previous else {
          throw ProfileCoordinator.failure("The game selection changed. Choose the game again.")
        }
        guard let next = LauncherGame.setOrdinary(chosen, installed: ProfileCoordinator.installedGameApp()) else {
          throw ProfileCoordinator.failure(chosen == nil
            ? "Couldn’t find a working Xsolla game. Your saved app hasn’t changed."
            : "This game is unavailable. Choose another app.")
        }
        if game != next { modUpdate.selectedGameChanged() }
        game = next
        status = "Saved \(next.app.lastPathComponent) for \(ordinaryLabel)."
        problem = ""
        diagnostics = ""
      } catch { report(error) }
    }
  }

  private func launchProfile() {
    guard let profile = selected, profile.state == "active", let game, !profileActionsDisabled else { return }
    busy = true
    problem = ""
    diagnostics = ""
    status = "Waiting for \(profile.name) to start…"
    Task { @MainActor in
      defer {
        busy = false
        refreshBrowserDescription()
      }
      do {
        let reply = try await ProfileCoordinator.launch(profile: profile, game: game)
        if let updated = reply.profile, let index = profiles.firstIndex(where: { $0.id == updated.id }) {
          profiles[index] = updated
        }
        labelWarning = reply.labelWarning ?? ""
        status = "\(profile.name) is running."
      } catch is CancellationError {
        status = ""
      } catch {
        status = ""
        launchFailure = ProfileLaunchFailure(error)
      }
    }
  }

  private func openProfileFolder() {
    guard let profile = selected, let directoryURL = profile.modFiles?.directoryURL, !profileActionsDisabled else {
      problem = "Could not locate the profile folder."
      return
    }
    busy = true
    problem = ""
    diagnostics = ""
    labelWarning = ""
    Task { @MainActor in
      defer { busy = false }
      do {
        let reply = try await ProfileCoordinator.call([
          "label", "--profile", profile.id, "--expected-revision", profile.revision,
        ] + (profile.state == "archived" ? ["--archived"] : []))
        labelWarning = reply.labelWarning ?? ""
        if !NSWorkspace.shared.open(directoryURL) { problem = "Could not open the profile folder in Finder." }
      } catch { report(error, profile: profile) }
    }
  }

  private enum LifecycleAction: Equatable { case archive, restore, delete }

  private func changeProfile(_ action: LifecycleAction) {
    guard let profile = selected, !profileActionsDisabled else { return }
    let archived = profile.state == "archived"
    guard (action == .archive && !archived) || (action != .archive && archived) else { return }
    if action != .restore {
      let alert = NSAlert()
      alert.alertStyle = .warning
      alert.messageText = action == .delete ? "Permanently delete \(profile.name)?" : "Archive \(profile.name)?"
      alert.informativeText = action == .delete
        ? "This permanently removes this profile's local saved login, settings, logs and separate sign-in browser data. Type the profile name to confirm. This cannot be undone."
        : "This removes the profile from quick launch and keeps its saved login, settings, logs and separate sign-in browser data. Restore it from Archived profiles whenever you need it."
      alert.informativeText += "\n\nProfile ID: \(profile.id)"
      alert.addButton(withTitle: action == .delete ? "Delete Permanently" : "Archive Profile")
      alert.addButton(withTitle: "Cancel")
      alert.buttons[0].keyEquivalent = ""
      alert.buttons[1].keyEquivalent = "\r"
      let name = NSTextField(frame: NSRect(x: 0, y: 0, width: 360, height: 24))
      if action == .delete {
        name.placeholderString = profile.name
        name.setAccessibilityLabel("Profile name to confirm permanent deletion")
        alert.accessoryView = name
        alert.window.initialFirstResponder = name
      }
      guard alert.runModal() == .alertFirstButtonReturn else { return }
      if action == .delete && name.stringValue != profile.name {
        problem = "The name did not match. The profile was not deleted."
        return
      }
    }
    busy = true
    problem = ""
    diagnostics = ""
    labelWarning = ""
    status = ""
    Task { @MainActor in
      defer { busy = false }
      let operation = action == .archive ? "archive" : (action == .restore ? "restore" : "delete")
      do {
        let reply = try await ProfileCoordinator.call([
          operation, "--profile", profile.id, "--expected-revision", profile.revision,
        ] + (action == .delete ? ["--archived", "--permanent"] : []))
        if action == .delete { ProfileBrowserPrompt.forget(profileID: profile.id) }
        labelWarning = reply.labelWarning ?? ""
        showArchived = action == .archive || action == .delete
        selectedID = action == .delete ? "" : profile.id
        await refresh()
        status = action == .archive ? "Archived \(profile.name)." : (action == .restore ? "Restored \(profile.name)." : "Deleted \(profile.name).")
      } catch { report(error, profile: profile) }
    }
  }

  private func report(_ error: Error, profile: LaunchProfile? = nil) {
    problem = error.localizedDescription
    let detail = (error as? ProfileReply.Problem)?.processDetails ?? ""
    diagnostics = detail.isEmpty ? "" : (profile.map { "Profile: \($0.name)\nProfile ID: \($0.id)\n" } ?? "") + detail
  }

  private func refreshBrowserDescription() {
    browserDescription = selected.map { ProfileBrowserPrompt.summary(for: $0.id) } ?? ""
  }

  private func configureBrowser() {
    guard let profile = selected, profile.state == "active", !profileActionsDisabled else { return }
    do {
      _ = try ProfileBrowserPrompt.choice(for: profile, configure: true)
      refreshBrowserDescription()
    } catch { problem = error.localizedDescription }
  }
}
#endif
