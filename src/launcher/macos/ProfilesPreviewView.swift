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

  static func activity(for profileID: String) async -> ProfileActivity {
    // The helper validates the process identity and its admission or writer lock.
    guard let reply = try? await call(["launcher-state"]),
          let profile = reply.profiles?.first(where: { $0.id == profileID }) else { return .unavailable }
    switch profile.activity {
    case "running": return .running
    case "stopped": return .stopped
    default: return .unavailable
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

  static func isGameApp(_ app: URL) -> Bool {
    FileManager.default.isExecutableFile(atPath: app.appendingPathComponent("Contents/MacOS/Star Trek Fleet Command").path)
  }

  static func installedGameApp() -> URL? {
    guard let install = try? XsollaUpdater(gameName: "Star Trek Fleet Command").gamePath() else { return nil }
    let app = URL(fileURLWithPath: install)
      .appendingPathComponent("Star Trek Fleet Command.app", isDirectory: true)
      .resolvingSymlinksInPath().standardizedFileURL
    return isGameApp(app) ? app : nil
  }

  // Both launcher entry points use the same exact game selection, bundled runtime and isolation handshake.
  // The coordinator owns the installation reservation through the launched session; the UI does not acquire one.
  @MainActor static func launch(profile: LaunchProfile, gameApp: URL) async throws -> ProfileReply {
    let runtime = directory.appendingPathComponent("libstfc-community-mod.dylib")
    guard FileManager.default.fileExists(atPath: runtime.path),
      FileManager.default.isExecutableFile(atPath: directory.appendingPathComponent("stfc-profiles").path)
    else {
      throw failure("The profiles helper or runtime is missing. Reinstall the complete STFC Mod app.")
    }
    guard let browser = try ProfileBrowserPrompt.choice(for: profile) else { throw CancellationError() }
    try await prepareGame(gameApp)
    let gameDirectory = gameApp.appendingPathComponent("Contents/MacOS", isDirectory: true)
    let reply = try await call([
      "launcher-launch", "--profile", profile.id, "--game", gameDirectory.path, "--runtime", runtime.path,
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
  var startInMod = false
  var initialGameApp: URL? = nil
  var closeWindow: (() -> Void)? = nil
  private enum Pane: Hashable { case profiles, mod }
  @State private var pane: Pane = .profiles
  @State private var modPageLoaded = false
  @State private var profiles: [LaunchProfile] = []
  @State private var selectedID = ""
  @State private var newName = ""
  @State private var gameApp: URL?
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
  private var gameDirectory: URL? { gameApp?.appendingPathComponent("Contents/MacOS", isDirectory: true) }
  private var operationBusy: Bool { busy || modUpdate.busy }
  private var profileActionsDisabled: Bool { operationBusy || modUpdate.installed }
  private var paneSelection: Binding<Pane> {
    Binding(get: { pane }, set: { value in
      guard !operationBusy, !modUpdate.installed else { return }
      if value == .mod {
        let refreshRecovery = modPageLoaded
        modPageLoaded = true
        if refreshRecovery { Task { await modUpdate.refreshRecovery(gameApp: gameApp) } }
      }
      pane = value
    })
  }

  var body: some View {
    VStack(spacing: 16) {
      Picker("View", selection: paneSelection) {
        Text("Play").tag(Pane.profiles)
        Text("Mod").tag(Pane.mod)
      }
      .pickerStyle(.segmented)
      .disabled(operationBusy || modUpdate.installed)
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
          ModUpdatePanel(update: modUpdate, gameApp: modUpdateGameApp, presentation: .embedded)
            .disabled(pane != .mod || busy)
            .opacity(pane == .mod ? 1 : 0)
            .allowsHitTesting(pane == .mod)
            .accessibilityHidden(pane != .mod)
        }
      }
      .frame(maxWidth: .infinity, maxHeight: .infinity)
      VStack(spacing: 10) {
        HStack {
          Text("Game")
          Text(gameApp?.path ?? "Choose Star Trek Fleet Command.app")
            .lineLimit(1).truncationMode(.middle).textSelection(.enabled)
            .foregroundStyle(.secondary)
          Spacer(minLength: 0)
          Button("Choose Game…") { chooseGame() }.disabled(profileActionsDisabled)
        }
        .frame(height: 28)
        HStack {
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
    .padding(24)
    .frame(width: 590, height: 560)
    .interactiveDismissDisabled(operationBusy)
    .sheet(item: $launchFailure) { failure in ProfileLaunchFailureSheet(failure: failure) }
    .task {
      gameApp = initialGameApp ?? ProfileCoordinator.installedGameApp()
      await refresh()
      if startInMod || modUpdate.busy || modUpdate.installed { showModPage() }
    }
    .onChange(of: selectedID) { _ in refreshBrowserDescription() }
    .onChange(of: gameApp) { old, selected in
      guard let old, old.resolvingSymlinksInPath().standardizedFileURL
        != selected?.resolvingSymlinksInPath().standardizedFileURL else { return }
      // A queued refresh must inspect the current selection, not an earlier onChange value.
      if pane == .mod { Task { await modUpdate.refreshRecovery(gameApp: gameApp) } }
    }
    .onChange(of: modUpdate.busy) { _, value in if value { showModPage() } }
    .onChange(of: modUpdate.installed) { _, value in if value { showModPage() } }
  }

  private func showModPage() {
    modPageLoaded = true
    pane = .mod
  }

  private func modUpdateGameApp() throws -> URL {
    guard !busy else { throw ModUpdateFailure("Wait for the profile operation to finish first.") }
    guard let gameApp, ProfileCoordinator.isGameApp(gameApp) else {
      throw ModUpdateFailure("Choose an installed game before updating or repairing the mod.")
    }
    return gameApp.resolvingSymlinksInPath().standardizedFileURL
  }

  private var profileControls: some View {
    VStack(alignment: .leading, spacing: 16) {
      Text("Profiles").font(.title2)
      Text("Keep separate game logins and settings. Your existing login stays available in the launch menu.")
        .foregroundStyle(.secondary)
      HStack {
        TextField("New profile name", text: $newName)
          .onSubmit { if !newName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { createProfile() } }
        Button("Create") { createProfile() }
          .disabled(newName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
      }
      profileSelection
      if !showArchived {
        HStack {
          Text(browserDescription).font(.caption).foregroundStyle(.secondary)
          Spacer(minLength: 0)
          Button("Sign-in Browser…") { configureBrowser() }.disabled(selected == nil)
        }
      }
      HStack {
        Button("Launch Profile") { launchProfile() }
          .disabled(selected == nil || gameDirectory == nil || showArchived)
        Button("Open Profile Folder") { openProfileFolder() }.disabled(selected == nil)
        Button("Refresh") {
          busy = true
          Task { await refresh() }
        }
      }
      profileManagement
      if !showArchived {
        Text("New profiles start fresh. Sign-in uses your chosen Chrome or Edge with separate browser storage. Browser changes apply on the next launch.")
          .font(.caption).foregroundStyle(.secondary)
      }
      operationFeedback
    }
  }

  private var profileSelection: some View {
    Group {
      Picker("Show", selection: Binding(get: { showArchived }, set: { archived in
        showArchived = archived
        selectedID = ""
        busy = true
        Task { await refresh() }
      })) {
        Text("Active").tag(false)
        Text("Archived").tag(true)
      }
      .pickerStyle(.segmented)
      Picker("Profile", selection: $selectedID) {
        Text(profiles.isEmpty ? (showArchived ? "No archived profiles" : "Create a profile to begin") : "Choose a profile").tag("")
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
      if !profiles.contains(where: { $0.id == selectedID }) { selectedID = profiles.first?.id ?? "" }
      refreshBrowserDescription()
      catalogWarning = reply.catalogWarningText
    } catch { report(error) }
  }

  private func createProfile() {
    let name = newName.trimmingCharacters(in: .whitespacesAndNewlines)
    guard !name.isEmpty, !profileActionsDisabled else { return }
    busy = true
    status = ""
    problem = ""
    diagnostics = ""
    labelWarning = ""
    Task { @MainActor in
      do {
        let reply = try await ProfileCoordinator.call(["create", name])
        guard let created = reply.profile else { throw ProfileCoordinator.failure("The new profile was missing from the reply.") }
        selectedID = created.id
        showArchived = false
        newName = ""
        status = "Created \(created.name)."
        labelWarning = reply.labelWarning ?? ""
        await refresh()
      } catch {
        report(error)
        busy = false
      }
    }
  }

  private func chooseGame() {
    guard !profileActionsDisabled else { return }
    let panel = NSOpenPanel()
    panel.title = "Choose Star Trek Fleet Command.app"
    panel.canChooseFiles = true
    panel.canChooseDirectories = false
    panel.allowsMultipleSelection = false
    panel.allowedContentTypes = [.applicationBundle]
    guard panel.runModal() == .OK, let app = panel.url else { return }
    // The open panel runs a nested event loop, where shared maintenance can become busy.
    guard !profileActionsDisabled else { return }
    guard ProfileCoordinator.isGameApp(app) else {
      problem = "Choose Star Trek Fleet Command.app containing the game executable."
      return
    }
    if gameApp?.resolvingSymlinksInPath().standardizedFileURL
      != app.resolvingSymlinksInPath().standardizedFileURL {
      modUpdate.selectedGameChanged()
    }
    gameApp = app
    status = ""
    problem = ""
    diagnostics = ""
  }

  private func launchProfile() {
    guard let profile = selected, profile.state == "active", let app = gameApp, !profileActionsDisabled else { return }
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
        let reply = try await ProfileCoordinator.launch(profile: profile, gameApp: app)
        if let updated = reply.profile, let index = profiles.firstIndex(where: { $0.id == updated.id }) {
          profiles[index] = updated
        }
        labelWarning = reply.labelWarning ?? ""
        guard reply.processId != nil else {
          throw ProfileCoordinator.failure("The game did not return its process ID.")
        }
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
