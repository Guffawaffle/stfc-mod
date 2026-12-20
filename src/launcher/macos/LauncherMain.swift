// The launcher app: a resizable window, and quitting when it closes.

import AppKit
import Darwin
import SwiftUI

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
  static var maintenanceRequested: Bool { CommandLine.arguments.dropFirst().contains("--mod-maintenance") }
  private var maintenanceTask: Task<Void, Never>?
  private var maintenanceController: ModUpdateController?
  private var maintenanceWindow: NSWindow?
  private var commandJSON = false
  weak var guiUpdateController: ModUpdateController?

  private var maintenanceBusy: Bool {
    maintenanceController?.busy == true || guiUpdateController?.busy == true
  }

  func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool {
    !Self.maintenanceRequested
  }

  func applicationDidFinishLaunching(_ notification: Notification) {
    guard Self.maintenanceRequested else { return }
    // The SwiftUI scene deliberately contains no normal launcher in command
    // mode. Read-only commands do not run game polling, profile lookup or launch
    // actions. A prepared install opens the same Profiles content in Mod.
    for window in NSApplication.shared.windows { window.orderOut(nil) }
    maintenanceTask = Task { @MainActor in
      do {
        let request = try ModMaintenanceCommand.parse(Array(CommandLine.arguments.dropFirst()))
        commandJSON = request.json
        let game = URL(fileURLWithPath: request.gamePath, isDirectory: true).standardizedFileURL
        guard game.path == game.resolvingSymlinksInPath().path,
          FileManager.default.isExecutableFile(atPath: game.appendingPathComponent("Contents/MacOS/Star Trek Fleet Command").path) else {
          throw ModUpdateFailure("--game must select an installed game app without redirected paths.")
        }
        let update = ModUpdateController()
        let app = Bundle.main.bundleURL.standardizedFileURL
        if request.action == .status {
          let observed = await Task.detached { ModUpdateSystem.observeInstalled(app, game: game) }.value
          let encoded = try JSONEncoder().encode(observed)
          guard var reply = try JSONSerialization.jsonObject(with: encoded) as? [String: Any] else {
            throw ModUpdateFailure("The observed installation response could not be encoded.")
          }
          reply["ok"] = observed.state != "unavailable"
          reply["installation"] = game.path
          commandOutput(reply)
          Darwin.exit(observed.state == "unavailable" ? 1 : 0)
        }
        if request.action == .releases || request.action == .reinstall {
          await update.refreshHistory(includePrereleases: request.includePrereleases)
          guard !update.releases.isEmpty else { throw ModUpdateFailure(update.historyProblem) }
          if request.action == .releases {
            commandOutput(["ok": true, "releases": update.releases.map {
              ["tag": $0.tag, "channel": $0.channel.rawValue, "publishedAt": $0.publishedAt, "recommended": $0.recommended] as [String: Any]
            }, "notes": update.historyProblem])
            Darwin.exit(0)
          }
          guard let tag = request.tag else { throw ModUpdateFailure("Choose the Release or Pre tag to reinstall.") }
          await update.selectRelease(tag)
          guard update.candidate?.tag == tag else { throw ModUpdateFailure(update.details) }
        } else {
          await update.check()
          guard update.checkSucceeded else { throw ModUpdateFailure(update.details) }
          if request.action == .check {
            commandOutput(["ok": true, "installed": update.installedTag, "updateAvailable": update.updateAvailable,
                           "candidate": update.candidate?.tag ?? "", "status": update.status])
            Darwin.exit(0)
          }
          guard update.candidate != nil else {
            commandOutput(["ok": true, "changed": false, "status": update.status]); Darwin.exit(0)
          }
        }
        // The CLI must honor the same quit guard while mounting and verifying as the GUI.
        maintenanceController = update
        await update.download(gameApp: game)
        guard update.inspected, update.canApply else { throw ModUpdateFailure(update.details) }
        #if PROFILES_PREVIEW
        let panel = ProfilesPreviewView(launchProfileID: .constant(nil), startInMod: true, initialGameApp: game,
          closeWindow: { NSApplication.shared.terminate(nil) }).environmentObject(update)
        #else
        let panel = ModUpdatePanel(update: update, gameApp: { game }, closeWindow: { NSApplication.shared.terminate(nil) })
        #endif
        let hosting = NSHostingController(rootView: panel)
        let window = NSWindow(contentViewController: hosting)
        window.title = "Profiles"
        window.styleMask = [.titled, .closable, .miniaturizable]
        window.isReleasedWhenClosed = false
        window.delegate = self
        maintenanceWindow = window
        window.center(); window.makeKeyAndOrderFront(nil)
        NSApplication.shared.activate(ignoringOtherApps: true)
        commandOutput(["ok": true, "prepared": true, "installed": false,
                       "target": update.candidate?.tag ?? "", "confirmationRequired": true,
                       "message": "Review the verified release in Profiles > Mod, quit all copies of STFC, then confirm installation. No game closes automatically."])
      } catch {
        commandOutput(["ok": false, "error": error.localizedDescription])
        Darwin.exit(1)
      }
    }
  }

  private func commandOutput(_ value: [String: Any]) {
    guard var data = try? JSONSerialization.data(withJSONObject: value,
      options: commandJSON ? [.sortedKeys] : [.sortedKeys, .prettyPrinted]) else { return }
    data.append(10)
    try? FileHandle.standardOutput.write(contentsOf: data)
  }

  func windowShouldClose(_ sender: NSWindow) -> Bool { !maintenanceBusy }
  func windowWillClose(_ notification: Notification) { NSApplication.shared.terminate(nil) }
  func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
    maintenanceBusy ? .terminateCancel : .terminateNow
  }
  func applicationWillTerminate(_ notification: Notification) {
    guiUpdateController?.discardPreparedOnQuit()
    maintenanceController?.discardPreparedOnQuit()
    if let update = maintenanceController {
      commandOutput(["ok": true, "installed": update.installed, "cancelled": !update.installed,
                     "status": update.status, "details": update.details])
    }
    (maintenanceController ?? guiUpdateController)?.reopenOnQuit()
  }
}

@main
struct STFC_Community_Patch_LauncherApp: App {
  @NSApplicationDelegateAdaptor(AppDelegate.self) var appDelegate
  @StateObject private var modUpdate = ModUpdateController()
  @FocusedValue(\.modFolderAction) private var modFolderAction
  #if PROFILES_PREVIEW
  @FocusedValue(\.profilesPresentation) private var profilesPresentation
  #endif

  var body: some Scene {
    WindowGroup("STFC Mod") {
      if AppDelegate.maintenanceRequested {
        EmptyView()
      } else {
        ContentView()
          .environmentObject(modUpdate)
          .onAppear { appDelegate.guiUpdateController = modUpdate }
          .frame(minWidth: 360, minHeight: 360)
      }
    }
    .defaultSize(width: 560, height: 520)
    .windowResizability(.contentMinSize)
    .commands {
      CommandGroup(replacing: .appInfo) {
        Button("About STFC Community Mod") {
          LauncherBuildIdentity.showAbout()
        }
      }
      CommandGroup(after: .sidebar) {
        #if PROFILES_PREVIEW
        Button("Profiles…") { profilesPresentation?.wrappedValue = true }
          .keyboardShortcut("p", modifiers: [.command, .shift])
          .disabled(profilesPresentation == nil)
        #endif
        Divider()
        Button("View Mod Folder") { modFolderAction?() }
          .disabled(modFolderAction == nil)
      }
    }
  }
}

private struct ModFolderActionKey: FocusedValueKey {
  typealias Value = @MainActor () -> Void
}

extension FocusedValues {
  var modFolderAction: (@MainActor () -> Void)? {
    get { self[ModFolderActionKey.self] }
    set { self[ModFolderActionKey.self] = newValue }
  }
}

#if PROFILES_PREVIEW
private struct ProfilesPresentationKey: FocusedValueKey {
  typealias Value = Binding<Bool>
}

extension FocusedValues {
  var profilesPresentation: Binding<Bool>? {
    get { self[ProfilesPresentationKey.self] }
    set { self[ProfilesPresentationKey.self] = newValue }
  }
}
#endif
