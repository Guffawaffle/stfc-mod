// Launch controls use the existing loader, updater and optional profile coordinator.

import AppKit
import SwiftUI
import os

private let logger = Logger(subsystem: "com.stfcmod.startrekpatch", category: "launcher")

struct ActionView: View {
  @AppStorage("launcher.ordinaryGameName") private var ordinaryGameName = ""
  @State private var ordinaryGameNameDraft = ""
  @State private var showingOrdinaryGameRename = false
  #if PROFILES_PREVIEW
  @Environment(\.scenePhase) private var scenePhase
  @Binding var showingProfiles: Bool
  @Binding var selectedProfileID: String?
  let openModMaintenance: () -> Void
  @State private var profiles: [LaunchProfile] = []
  @State private var selectedGame: LauncherGame?
  @State private var managedGame = false
  @State private var profileLaunching = false
  @State private var profileLaunchFailure: ProfileLaunchFailure?
  @State private var profileActivity: ProfileActivity?
  @State private var ordinaryActivity: ProfileActivity?
  @State private var ordinaryLaunching = false
  @State private var profileListProblem = ""
  @State private var profileListWarning = ""
  #endif
  private let gameUpdater = XsollaUpdater(gameName: "Star Trek Fleet Command")
  @State private var gameVersion = 0
  @State private var gameUpdateAvailable = false
  @State private var gameUpToDate = false
  @State private var updateRequestID = UUID()
  @State private var updating = false
  @State private var updateAction = ""
  @State private var updateSubAction = ""
  @State private var gameInstalled = false
  @State private var gameRunning = false
  @State private var showErrorAlert = false
  @State private var errorMessage = ""
  @State private var launchStatus = ""
  @State private var showsKeyboardFocus = false
  @State private var focusMonitor: Any?
  @EnvironmentObject private var modUpdate: ModUpdateController
  #if !PROFILES_PREVIEW
  @State private var showingModUpdate = false
  #endif

  var body: some View {
    VStack(spacing: 0) {
      HStack {
        Text("QUICK LAUNCH").font(.system(size: 11, weight: .semibold)).tracking(1)
          .foregroundStyle(.secondary)
        Spacer()
        HStack(spacing: 5) {
          Circle().frame(width: 5, height: 5)
          Text(LauncherBuildIdentity.channelLabel).font(.system(size: 11, weight: .semibold))
        }
        .foregroundStyle(LauncherPalette.channel)
        .padding(.horizontal, 8).padding(.vertical, 6)
        .background(LauncherPalette.channel.opacity(0.12), in: RoundedRectangle(cornerRadius: 6))
      }
      .padding(.horizontal, 24).padding(.top, 16)

      ViewThatFits(in: .vertical) {
        launchContent(compact: false).fixedSize(horizontal: false, vertical: true)
        launchContent(compact: true).fixedSize(horizontal: false, vertical: true)
        ScrollView(.vertical) {
          launchContent(compact: true)
        }
        .scrollBounceBehavior(.basedOnSize)
      }
      .frame(maxWidth: .infinity, maxHeight: .infinity)
      Divider()
      HStack(spacing: 20) {
        VStack(alignment: .leading, spacing: 4) {
          Text(LauncherBuildIdentity.displayVersion).textSelection(.enabled)
            .fixedSize(horizontal: false, vertical: true)
          #if PROFILES_PREVIEW
          if !managedGame {
            Text(selectedGame?.app.lastPathComponent
              ?? (selectedProfileID == nil ? "Choose a game in Profiles" : "Profile game unavailable")).lineLimit(1)
              .truncationMode(.middle).help(selectedGame?.app.path ?? "")
          } else {
            Text(gameInstalled ? "Game build \(gameVersion)" : "Game build unknown")
          }
          #else
          Text(gameInstalled ? "Game build \(gameVersion)" : "Game not installed")
          #endif
        }
        .font(.system(size: 11)).foregroundStyle(.secondary)
        Spacer(minLength: 0)
        Button("About & credits") { LauncherBuildIdentity.showAbout() }
          .buttonStyle(.link).font(.system(size: 11)).fixedSize()
      }
      .padding(.horizontal, 24).padding(.vertical, 14)
      .background(LauncherPalette.surface)
    }
    .background(LauncherPalette.background)
    .focusEffectDisabled(!showsKeyboardFocus)
    .onAppear(perform: startMonitoringFocusInput)
    .onDisappear(perform: stopMonitoringFocusInput)
    .focusedSceneValue(\.modFolderAction, openConfigFolder)
    #if !PROFILES_PREVIEW
    .sheet(isPresented: $showingModUpdate) {
      ModUpdatePanel(update: modUpdate, gameApp: modUpdateGameApp)
    }
    #endif
    .task {
      // Check installed data and available updates once a minute, never on redraw.
      repeat {
        await refreshGameAvailability()
        try? await Task.sleep(for: .seconds(60))
      } while !Task.isCancelled
    }
    #if PROFILES_PREVIEW
    .task { await refreshProfiles() }
    .sheet(item: $profileLaunchFailure) { failure in ProfileLaunchFailureSheet(failure: failure) }
    .task(id: monitoredLaunchTarget) {
      guard let target = monitoredLaunchTarget else { return }
      await monitorLaunchActivity(target)
    }
    .onChange(of: showingProfiles) { _, presented in
      if presented {
        selectedGame = nil
        managedGame = false
        ordinaryActivity = nil
        profileActivity = nil
      } else { Task { await refreshProfiles() } }
    }
    #endif
    .alert("Error", isPresented: $showErrorAlert) {
      Button("OK", role: .cancel) {}
    } message: { Text(errorMessage) }
    .alert("Rename ordinary game", isPresented: $showingOrdinaryGameRename) {
      TextField("Default", text: $ordinaryGameNameDraft)
      Button("Save") {
        ordinaryGameName = ordinaryGameNameDraft.trimmingCharacters(in: .whitespacesAndNewlines)
      }
      Button("Cancel", role: .cancel) {}
    } message: {
      Text("Choose a launcher name for your existing login and settings. Leave it blank to use Default.")
    }
  }

  private func launchContent(compact: Bool) -> some View {
    VStack(spacing: 0) {
      Image(nsImage: NSApplication.shared.applicationIconImage)
        .resizable().interpolation(.high).scaledToFit().frame(width: 72, height: 72)
        .accessibilityLabel("STFC Mod")
      Text("STFC Mod").font(.system(size: 23, weight: .bold)).padding(.top, 6)
      Text(launchDescription).font(.system(size: 13)).foregroundStyle(.secondary)
        .multilineTextAlignment(.center).lineLimit(2).help(launchDescription)
        .frame(maxWidth: 410, minHeight: compact ? 22 : 28).padding(.top, 6)
      launchButton.padding(.top, 10)
      utilityButtons.padding(.top, compact ? 10 : 16)

      if !launchStatus.isEmpty {
        Text(launchStatus).font(.caption).foregroundStyle(.secondary).textSelection(.enabled)
          .fixedSize(horizontal: false, vertical: true).help(launchStatus).padding(.top, 16)
          .accessibilityAddTraits(.updatesFrequently)
      }
    }
    .padding(.horizontal, 24).padding(.vertical, compact ? 8 : 16)
    .frame(maxWidth: .infinity)
  }

  private func startMonitoringFocusInput() {
    guard focusMonitor == nil else { return }
    let events: NSEvent.EventTypeMask = [.keyDown, .leftMouseDown, .rightMouseDown, .otherMouseDown]
    // Keep the normal focus and event handling. Only the focus decoration follows the last input method.
    focusMonitor = NSEvent.addLocalMonitorForEvents(matching: events) { event in
      let keyboard = event.type == .keyDown
      // AppKit calls local event monitors on the main thread.
      MainActor.assumeIsolated {
        if showsKeyboardFocus != keyboard { showsKeyboardFocus = keyboard }
      }
      return event
    }
    if focusMonitor == nil { showsKeyboardFocus = true }
  }

  private func stopMonitoringFocusInput() {
    if let focusMonitor { NSEvent.removeMonitor(focusMonitor) }
    focusMonitor = nil
    showsKeyboardFocus = false
  }

  private var ordinaryLaunchName: String {
    ordinaryGameName.isEmpty ? "Default" : ordinaryGameName
  }

  private func renameOrdinaryGame() {
    ordinaryGameNameDraft = ordinaryGameName
    showingOrdinaryGameRename = true
  }

  private var launchDescription: String {
    #if PROFILES_PREVIEW
    if let profile = selectedProfile { return "\(profile.name) · Separate login and settings." }
    #endif
    return "\(ordinaryLaunchName) · Your existing login and normal settings."
  }

  private var launchTitle: String {
    #if PROFILES_PREVIEW
    if profileLaunching, let profile = selectedProfile { return "Launching \(profile.name)…" }
    if ordinaryLaunching { return "Launching \(ordinaryLaunchName)…" }
    if let profile = selectedProfile {
      if profileActivity == nil { return "Checking \(profile.name)…" }
      if selectedGame == nil { return "Game unavailable" }
      if profileActivity == .running { return "\(profile.name) running" }
      return "Launch \(profile.name)"
    }
    if !gameRunning {
      if ordinaryActivity == nil { return "Checking \(ordinaryLaunchName)…" }
      if selectedGame == nil { return "Game unavailable" }
      if ordinaryActivity == .unavailable { return "Game status unavailable" }
    }
    #endif
    if ordinaryIsRunning { return "\(ordinaryLaunchName) running" }
    return "Launch \(ordinaryLaunchName)"
  }

  private var launchDisabled: Bool {
    if updating || modUpdate.busy || modUpdate.installed { return true }
    #if PROFILES_PREVIEW
    if showingProfiles || selectedGame == nil { return true }
    if profileLaunching || ordinaryLaunching { return true }
    if selectedProfileID != nil {
      return selectedProfile == nil || profileActivity == nil || profileActivity == .running
    }
    if ordinaryActivity != .stopped { return true }
    #else
    if !gameInstalled { return true }
    #endif
    return gameRunning
  }

  private var launchHelp: String {
    #if PROFILES_PREVIEW
    if selectedGame == nil && (profileActivity == .unavailable || ordinaryActivity == .unavailable) {
      return selectedProfileID == nil ? "Open Profiles and choose a game for \(ordinaryLaunchName)."
        : "Open Profiles to see where to restore this profile’s game."
    }
    if selectedProfile != nil && profileActivity == .unavailable {
      return "Profile status is unavailable. The launcher checks again before starting."
    }
    if selectedProfile == nil && ordinaryActivity == .unavailable {
      return "Game status could not be verified. The launcher checks the configured installation again automatically."
    }
    #endif
    return launchDescription
  }

  private var ordinaryIsRunning: Bool {
    #if PROFILES_PREVIEW
    return gameRunning || ordinaryActivity == .running
    #else
    return gameRunning
    #endif
  }

  private var launchButton: some View {
    HStack(spacing: 0) {
      Button(action: launchSelected) {
        Label(launchTitle, systemImage: "play")
          .font(.system(size: 14, weight: .semibold)).lineLimit(1).truncationMode(.middle)
          .frame(maxWidth: .infinity, minHeight: 48).contentShape(Rectangle())
      }
      .buttonStyle(.plain).disabled(launchDisabled)
      .help(launchHelp)
      #if PROFILES_PREVIEW
      Rectangle().fill(Color.black.opacity(0.25)).frame(width: 1, height: 48)
      Menu {
        Button { selectProfile(nil) } label: {
          if selectedProfileID == nil { Label(ordinaryLaunchName, systemImage: "checkmark") }
          else { Text(ordinaryLaunchName) }
        }
        ForEach(profiles) { profile in
          Button { selectProfile(profile.id) } label: {
            if selectedProfileID == profile.id { Label(profile.name, systemImage: "checkmark") }
            else { Text(profile.name) }
          }
        }
        if !profileListProblem.isEmpty {
          Divider()
          Text("Profiles unavailable").disabled(true)
          Button("Retry loading profiles") { Task { await refreshProfiles() } }
        }
        if !profileListWarning.isEmpty {
          Divider()
          Button("Some profiles need attention…") { showingProfiles = true }
        }
        Divider()
        Button("Rename ordinary game…", action: renameOrdinaryGame)
        Button("Manage profiles…") { showingProfiles = true }
      } label: {
        Image(systemName: "chevron.down").font(.system(size: 14, weight: .bold))
          .foregroundStyle(Color.black)
          .frame(width: 44, height: 48).contentShape(Rectangle())
          .background(Color.black.opacity(0.08))
      }
      .menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
      .foregroundStyle(Color.black).tint(.black)
      .accessibilityLabel("Choose launch target")
      .help("Choose Default or a named profile. Selection does not launch the game.")
      .disabled(updating || modUpdate.busy || modUpdate.installed || profileLaunching || ordinaryLaunching)
      #endif
    }
    .foregroundStyle(LauncherPalette.onAccent)
    .background(LauncherPalette.accent, in: RoundedRectangle(cornerRadius: 9))
    .frame(maxWidth: 330)
  }

  private var utilityButtons: some View {
    ViewThatFits(in: .horizontal) {
      HStack(spacing: 10) { utilityControls }.fixedSize(horizontal: true, vertical: false)
      VStack(spacing: 10) { utilityControls }
    }
    .font(.system(size: 12)).buttonStyle(.bordered).controlSize(.large)
  }

  @ViewBuilder private var utilityControls: some View {
    #if PROFILES_PREVIEW
    Button { showingProfiles = true } label: { Label("Profiles", systemImage: "square.3.layers.3d") }
      .disabled(updating || modUpdate.busy || modUpdate.installed || profileLaunching || ordinaryLaunching)
    #endif
    Menu {
      Button("Open web configuration", action: openConfigSite)
      Button("Open TOML", action: openConfigFile)
      Button("Open Config Folder", action: openConfigFolder)
      Divider()
      Button("Rename ordinary game…", action: renameOrdinaryGame)
    } label: { Label("Mod settings", systemImage: "slider.horizontal.3") }
    .help("Open configuration files for the selected launch target.")
    Button {
      guard !modUpdateDisabled else { return }
      #if PROFILES_PREVIEW
      openModMaintenance()
      #else
      showingModUpdate = true
      #endif
    } label: {
      Label {
        ZStack {
          Text("Mod update").hidden().accessibilityHidden(true)
          Text("Update mod").hidden().accessibilityHidden(true)
          Text(modUpdate.updateAvailable ? "Update mod" : "Mod update")
        }
      } icon: {
        Image(systemName: modUpdate.updateAvailable ? "arrow.down.circle" : "arrow.triangle.2.circlepath")
      }
    }
      .disabled(modUpdateDisabled)
      .accessibilityValue(modUpdate.updateAvailable ? modUpdate.status : "")
      .help(modUpdate.updateAvailable ? modUpdate.status : "Check manually for a complete mod launcher update.")
    let showsUpdateCheckmark = !updating && canUpdateGame && gameUpToDate && !gameUpdateAvailable
    let updateStatus = if updating {
      updateSubAction.isEmpty ? updateAction : "\(updateAction) · \(updateSubAction)"
    } else {
      showsUpdateCheckmark ? "Up to date" : ""
    }
    let updateHelp = showsUpdateCheckmark ? "Game is up to date. Click to check again." : "Check for a game update."
    Button(action: requestUpdate) {
      Label {
        ZStack {
          // Size the button for both titles so an availability change can't reflow the utility controls.
          Text("Game update").hidden().accessibilityHidden(true)
          Text("Update game").hidden().accessibilityHidden(true)
          Text(canUpdateGame && gameUpdateAvailable ? "Update game" : "Game update")
        }
      } icon: {
        Group {
          if updating {
            ProgressView().progressViewStyle(.circular).controlSize(.small)
          } else {
            Image(systemName: showsUpdateCheckmark ? "checkmark" : "arrow.down.to.line")
              .foregroundStyle(showsUpdateCheckmark ? Color.green : Color.primary)
          }
        }
        .frame(width: 16, height: 16)
        .accessibilityHidden(true)
      }
    }
    .disabled(updateDisabled)
    .accessibilityValue(updateStatus)
    .help(updating ? updateStatus : (canUpdateGame ? updateHelp : "Game updates require the Xsolla installation."))
  }

  @MainActor
  private func refreshGameAvailability() async {
    guard !updating else { return }
    let requestID = updateRequestID
    let installedVersion = gameUpdater.installedVersion()
    if installedVersion != gameVersion { gameUpToDate = false }
    gameVersion = installedVersion
    gameInstalled = installedVersion > 0
    let available = try? await gameUpdater.checkForUpdateAvailable(from: installedVersion)
    // A manual check takes precedence over an earlier refresh.
    guard requestID == updateRequestID else { return }
    gameUpdateAvailable = available ?? false
    if available != false { gameUpToDate = false }
  }

  private func requestUpdate() {
    guard !updateDisabled else { return }
    #if PROFILES_PREVIEW
    guard let target = selectedGame, target.app.path == ProfileCoordinator.installedGameApp()?.path else { return }
    let expectedApp: URL? = target.app
    #else
    let expectedApp: URL? = nil
    #endif
    // Claim the UI state before scheduling, including when checking for an update.
    updating = true
    updateRequestID = UUID()
    updateAction = "Checking for updates"
    updateSubAction = ""
    gameUpToDate = false
    Task { @MainActor in
      let installedVersion = gameUpdater.installedVersion()
      gameVersion = installedVersion
      gameInstalled = installedVersion > 0
      do {
        gameUpdateAvailable = try await gameUpdater.checkForUpdateAvailable(from: installedVersion)
        if gameUpdateAvailable {
          await updateGame(expectedApp: expectedApp)
        } else {
          gameUpToDate = true
          updating = false
        }
      } catch {
        updating = false
        showError("Game update check failed: \(error.localizedDescription)")
      }
    }
  }

  private var canUpdateGame: Bool {
    #if PROFILES_PREVIEW
    return gameInstalled && managedGame
    #else
    return gameInstalled
    #endif
  }

  private var updateDisabled: Bool {
    #if PROFILES_PREVIEW
    if profileLaunching || ordinaryLaunching { return true }
    #endif
    return updating || modUpdate.busy || modUpdate.installed || ordinaryIsRunning || !canUpdateGame
  }

  #if !PROFILES_PREVIEW
  private func modUpdateGameApp() throws -> URL {
    guard !updating else { throw ModUpdateFailure("Wait for the game update to finish first.") }
    let install = try gameUpdater.gamePath()
    let app = URL(fileURLWithPath: install)
      .appendingPathComponent("Star Trek Fleet Command.app", isDirectory: true)
      .resolvingSymlinksInPath().standardizedFileURL
    guard FileManager.default.isExecutableFile(atPath: app.appendingPathComponent("Contents/MacOS/Star Trek Fleet Command").path) else {
      throw ModUpdateFailure("The configured game installation is unavailable. Select it in the game launcher first.")
    }
    return app
  }
  #endif

  private var modUpdateDisabled: Bool {
    #if PROFILES_PREVIEW
    if profileLaunching || ordinaryLaunching { return true }
    #endif
    return updating || modUpdate.busy
  }

  private func launchSelected() {
    guard !launchDisabled else { return }
    launchStatus = ""
    #if PROFILES_PREVIEW
    if let profile = selectedProfile { launchProfile(profile); return }
    #endif
    launchGame()
  }

  #if PROFILES_PREVIEW
  private var selectedProfile: LaunchProfile? { profiles.first { $0.id == selectedProfileID } }
  private var monitoredLaunchTarget: String? {
    guard scenePhase == .active, !profileLaunching, !ordinaryLaunching, !showingProfiles else { return nil }
    return selectedProfileID == nil ? "ordinary" : selectedProfile?.id
  }

  private func selectProfile(_ id: String?) {
    guard selectedProfileID != id else { return }
    if selectedGame != ProfileCoordinator.game(for: profiles.first { $0.id == id }) {
      modUpdate.selectedGameChanged()
    }
    selectedGame = nil
    managedGame = false
    profileActivity = nil
    ordinaryActivity = nil
    selectedProfileID = id
    launchStatus = ""
  }

  @MainActor private func monitorLaunchActivity(_ target: String) async {
    while !Task.isCancelled {
      await refreshLaunchActivity(target)
      guard !Task.isCancelled, monitoredLaunchTarget == target else { return }
      try? await Task.sleep(for: .seconds(5))
    }
  }

  @MainActor private func refreshLaunchActivity(_ target: String) async {
    let selection = selectedProfileID
    guard !Task.isCancelled, monitoredLaunchTarget == target else { return }
    let installed = ProfileCoordinator.installedGameApp()
    let game = ProfileCoordinator.game(for: selectedProfile, installed: installed)
    if selectedGame != game {
      profileActivity = nil
      ordinaryActivity = nil
      selectedGame = game
    }
    managedGame = game != nil && game?.app.path == installed?.path
    guard let game else {
      ordinaryActivity = .unavailable
      if selection != nil { profileActivity = .unavailable }
      return
    }
    do {
      let reply = try await ProfileCoordinator.launchState()
      guard !Task.isCancelled, monitoredLaunchTarget == target, selectedProfileID == selection,
        ProfileCoordinator.game(for: selectedProfile) == game else { return }
      ordinaryActivity = reply.ordinaryStatus
      if let selection {
        let current = reply.profiles?.first { $0.id == selection }
        if current?.gameDirectory != selectedProfile?.gameDirectory {
          selectedGame = nil
          managedGame = false
          await refreshProfiles()
          return
        }
        profileActivity = current?.activity.flatMap { ProfileActivity(rawValue: $0) } ?? .unavailable
      }
    } catch {
      guard !Task.isCancelled, monitoredLaunchTarget == target, selectedProfileID == selection,
        ProfileCoordinator.game(for: selectedProfile) == game else { return }
      ordinaryActivity = .unavailable
      if selection != nil { profileActivity = .unavailable }
    }
  }

  @MainActor private func refreshProfiles() async {
    do {
      let reply = try await ProfileCoordinator.call(["launcher-state"])
      guard !Task.isCancelled, !showingProfiles else { return }
      guard let listed = reply.profiles else { throw ProfileCoordinator.failure("The profiles list was missing.") }
      profiles = listed.filter { $0.kind == "isolated" }
      profileListProblem = ""
      profileListWarning = reply.catalogWarningText
      if let id = selectedProfileID, !profiles.contains(where: { $0.id == id }) {
        selectProfile(nil)
        launchStatus = "The selected profile is no longer available. \(ordinaryLaunchName) is selected."
      }
    } catch {
      profileListWarning = ""
      profileListProblem = error.localizedDescription
    }
  }

  private func launchProfile(_ profile: LaunchProfile) {
    guard let game = selectedGame else {
      let error = ProfileCoordinator.failure("The game saved for this profile is unavailable.")
      profileLaunchFailure = ProfileLaunchFailure(error)
      return
    }
    profileLaunching = true
    launchStatus = "Waiting for \(profile.name) to start…"
    Task { @MainActor in
      defer { profileLaunching = false }
      do {
        let reply = try await ProfileCoordinator.launch(profile: profile, game: game)
        if let updated = reply.profile, let index = profiles.firstIndex(where: { $0.id == updated.id }) {
          profiles[index] = updated
        }
        if let warning = reply.labelWarning, !warning.isEmpty { profileListWarning = warning }
        profileActivity = .running
        launchStatus = ""
      } catch is CancellationError {
        launchStatus = ""
      } catch {
        launchStatus = ""
        profileLaunchFailure = ProfileLaunchFailure(error)
      }
    }
  }
  #endif

  private func openConfigSite() {
    guard let configSiteURL = URL(string: "https://modconfig.pages.dev") else { return }
    NSWorkspace.shared.open(configSiteURL)
  }

  private var selectedModFiles: ModFiles? {
    #if PROFILES_PREVIEW
    if selectedProfileID != nil { return selectedProfile?.modFiles }
    #endif
    return ModFiles.ordinary
  }

  private func openConfigFolder() {
    guard let directoryURL = selectedModFiles?.directoryURL else {
      showError("Could not locate the config folder for the selected launch target.")
      return
    }
    var isDirectory: ObjCBool = false
    guard FileManager.default.fileExists(atPath: directoryURL.path, isDirectory: &isDirectory),
      isDirectory.boolValue
    else {
      showError(
        "The mod folder is unavailable at \(directoryURL.path). "
          + "If you selected a named profile, check that it still appears in Profiles. "
          + "For a new launch target, launch it once with the mod to create the folder.")
      return
    }
    if !NSWorkspace.shared.open(directoryURL) {
      showError("Could not open the mod folder in Finder.")
    }
  }

  private func openConfigFile() {
    guard let configURL = selectedModFiles?.configURL else {
      showError("Could not locate the TOML file for the selected launch target.")
      return
    }
    var isDirectory: ObjCBool = false
    guard FileManager.default.fileExists(atPath: configURL.path, isDirectory: &isDirectory),
      !isDirectory.boolValue
    else {
      showError(
        "The mod config file is unavailable at \(configURL.path). "
          + "If you selected a named profile, check that it still appears in Profiles. "
          + "For a new launch target, launch it once with the mod to create the file.")
      return
    }

    guard let applicationURL = NSWorkspace.shared.urlForApplication(toOpen: configURL)
      ?? NSWorkspace.shared.urlForApplication(withBundleIdentifier: "com.apple.TextEdit")
    else {
      showError("No app is available to open the mod config file. Install a text editor and try again.")
      return
    }

    Task { @MainActor in
      do {
        try await NSWorkspace.shared.open(
          [configURL], withApplicationAt: applicationURL, configuration: NSWorkspace.OpenConfiguration())
      } catch {
        showError("Could not open the mod config file: \(error.localizedDescription)")
      }
    }
  }

  private func showProgress(_ progress: XsollaUpdateProgress) {
    switch progress {
    case .start:
      updateAction = "Updating"
      updateSubAction = "Planning"
    case .progress(let currentAction, let totalActions):
      updateAction = "Updating \(currentAction) of \(totalActions)"
    case .extracting:
      updateSubAction = "Extracting"
    case .downloading:
      updateSubAction = "Downloading"
    case .patching:
      updateSubAction = "Patching"
    case .waiting:
      updateSubAction = "Waiting"
    case .applyVersion:
      updateSubAction = "Applying Version"
    case .versionApplied:
      updateSubAction = "Version Applied"
    case .finalizing:
      updateSubAction = "Finalizing"
    case .cleaningUp:
      updateSubAction = "Cleaning Up"
    case .complete:
      updateSubAction = "Complete"
    }
  }

  @MainActor
  private func updateGame(expectedApp: URL?) async {
    logger.info("User requested game update")
    updateAction = "Starting"
    updateSubAction = "Planning"
    do {
      try await gameUpdater.updateGame(expectedApp: expectedApp, onProgress: showProgress)
      logger.info("Game update finished successfully")
    } catch {
      logger.error("Error updating game: \(error.localizedDescription, privacy: .public)")
      updateAction = "Update Failed"
      updateSubAction = "Failed"
      showError("Game update failed: \(error.localizedDescription)")
    }
    updating = false
    await refreshGameAvailability()
  }

  private func showError(_ message: String) {
    errorMessage = message
    showErrorAlert = true
  }

  // A GCD thread rather than a Task: runGame blocks until the game exits, which must not tie up a Swift concurrency
  // thread, and it waits for the entitlements panel, which needs the main thread free.
  private func launchGame() {
    #if PROFILES_PREVIEW
    ordinaryLaunching = true
    Task { @MainActor in
      do {
        guard let game = selectedGame, game == ProfileCoordinator.game(for: nil) else {
          throw ProfileCoordinator.failure("The configured game installation is unavailable.")
        }
        let access = try ProfileCoordinator.reserveOrdinary()
        let reply = try await ProfileCoordinator.launchState()
        guard selectedProfileID == nil, ProfileCoordinator.game(for: nil) == game else {
          throw CancellationError()
        }
        ordinaryActivity = reply.ordinaryStatus
        guard ordinaryActivity == .stopped else {
          throw ProfileCoordinator.failure(ordinaryActivity == .running
            ? "Your ordinary game is already running."
            : "Game status could not be verified. Inspect running sessions before launching.")
        }
        ordinaryLaunching = false
        startOrdinaryGame(expectedGameApp: game.app, access: access)
      } catch {
        ordinaryLaunching = false
        if error is CancellationError {
          ordinaryActivity = nil
        } else {
          if ordinaryActivity != .running { ordinaryActivity = .unavailable }
          showError(error.localizedDescription)
        }
      }
    }
    #else
    startOrdinaryGame()
    #endif
  }

  private func startOrdinaryGame(expectedGameApp: URL? = nil, access: FileHandle? = nil) {
    gameRunning = true
    DispatchQueue.global().async {
      defer { try? access?.close() }
      let result = Result { try runGame(expectedGameApp: expectedGameApp) }
      DispatchQueue.main.async {
        gameRunning = false
        #if PROFILES_PREVIEW
        ordinaryActivity = nil
        #endif
        if case .failure(let error) = result {
          showError(error.localizedDescription)
        }
      }
    }
  }
}

private enum LaunchError: LocalizedError {
  case loaderMissing
  case loaderFailed(Error)

  var errorDescription: String? {
    switch self {
    case .loaderMissing:
      return "The mod loader is missing from the launcher. Reinstall the community mod."
    case .loaderFailed(let error):
      return "Could not start the game: \(error.localizedDescription)"
    }
  }
}

// Runs the game through the mod's loader until it exits. A free function, so it can run off the main actor.
private func runGame(expectedGameApp: URL? = nil) throws {
  #if PROFILES_PREVIEW
  let launcher = try reserveModLauncher(forUpdate: false)
  defer { try? launcher.close() }
  guard let game = ProfileCoordinator.game(for: nil), game.app.path == expectedGameApp?.path else {
    throw ProfileCoordinator.failure("The configured installation changed before launch. Check it and try again.")
  }
  let gameDirectory = game.directory
  #endif
  do {
    #if PROFILES_PREVIEW
    try ensureGameHasLoaderEntitlements(gameApp: game.app, requireExactSelection: true,
      requireConfiguredGame: game.app.path == ProfileCoordinator.installedGameApp()?.path)
    #else
    try ensureGameHasLoaderEntitlements()
    #endif
  } catch {
    logger.error("Error ensuring game entitlements: \(error.localizedDescription, privacy: .public)")
    throw error
  }

  guard let loader = Bundle.main.path(forAuxiliaryExecutable: "stfc-community-mod-loader") else {
    logger.error("The mod loader is missing from the launcher bundle")
    throw LaunchError.loaderMissing
  }
  let process = Process()
  process.executableURL = URL(fileURLWithPath: loader)
  process.environment = LauncherBuildIdentity.gameEnvironment()
  #if PROFILES_PREVIEW
  // Admission must precede exec/dyld, and the loader must use this exact admitted directory.
  let reservation = try InstallationReservation.acquire(gameDirectory: gameDirectory, forUpdate: false)
  defer { reservation.release() }
  guard ProfileCoordinator.game(for: nil) == game else {
    throw ProfileCoordinator.failure("The selected game changed before launch. Check it and try again.")
  }
  process.arguments = ["--game-directory", gameDirectory.path]
  #endif
  do {
    try process.run()
  } catch {
    logger.error("Could not start the mod loader: \(error.localizedDescription, privacy: .public)")
    throw LaunchError.loaderFailed(error)
  }
  process.waitUntilExit()
}
