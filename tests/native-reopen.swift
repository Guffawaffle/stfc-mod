// Appended to a temporary copy of ModUpdate.swift by native-reopen.py.
extension ModUpdateController {
  func prepareProbe(at destination: URL, backup: URL) throws {
    let root = destination.deletingLastPathComponent()
    let workspace = try ModUpdateOwnedDirectory(parent: root, prefix: "prepared-")
    defer { try? workspace.removeIfOwned() }
    let prior = ModUpdateCheckReport(ModUpdateCheckFailure(step: .mounted,
      cause: ModUpdateFailure("fixture", reason: .signature, code: -67050)),
      runningTag: "v2.12.0-rc.7", target: "v2.12.0-rc.8")
    prior.save()
    lastFailedCheck = ModUpdateCheckReport.load()
    precondition(lastFailedCheck?.savedSupportText.contains(prior.date.ISO8601Format()) == true)
    let release = ModUpdateReleaseIdentity(tag: "v2.12.0-rc.11", channel: .pre, source: String(repeating: "a", count: 40),
      profilesRevision: String(repeating: "b", count: 40), buildRun: "1")
    let prepared = ModUpdatePrepared(workspace: workspace, app: destination, release: release, team: "fixture", recoveryChoice: nil)
    let result = ModUpdateInstallResult(backup: backup, installedIdentity: try ModUpdateFileIdentity(destination), recoveryWarning: "")
    finishInstall(prepared, result: result, restored: false)
    precondition(installed && lastFailedCheck == nil && ModUpdateCheckReport.load() == nil)
  }

  func setProbeBusy(_ value: Bool) { busy = value }
}

@main @MainActor final class ReopenProbe: NSObject {
  private let delegate = AppDelegate()
  private let update = ModUpdateController()
  private let app = Bundle.main.bundleURL.standardizedFileURL
  private let pid = getpid()
  private var root: URL { app.deletingLastPathComponent() }
  private var identifier: String { "org.stfcmod.reopen." + root.lastPathComponent }
  private let window = NSWindow(contentRect: NSRect(x: 60, y: 60, width: 480, height: 320),
                                styleMask: [.titled, .closable], backing: .buffered, defer: false)
  private let sheet = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 300, height: 180),
                               styleMask: [.titled], backing: .buffered, defer: false)

  static func main() {
    // Bound even a blocked AppKit event loop in either disposable process.
    DispatchQueue.global().asyncAfter(deadline: .now() + 45) { Darwin._exit(124) }
    let application = NSApplication.shared
    let probe = ReopenProbe()
    guard Bundle.main.bundleIdentifier == probe.identifier else { Darwin.exit(2) }
    let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "unknown"
    probe.record("start.\(version)")
    guard probe.app.lastPathComponent == "Reopen Probe.app",
          version == (CommandLine.arguments.contains("--probe-original") ? "1" : "2")
    else { probe.fail("Launch Services opened an unexpected path or version") }
    guard application.activationPolicy() == .regular || application.setActivationPolicy(.regular)
    else { probe.fail("Cannot activate AppKit") }
    application.delegate = probe.delegate
    probe.delegate.guiUpdateController = probe.update
    NotificationCenter.default.addObserver(probe, selector: #selector(ReopenProbe.didLaunch(_:)),
      name: NSApplication.didFinishLaunchingNotification, object: application)
    withExtendedLifetime(probe) { application.run() }
  }

  private func record(_ name: String, _ value: String = "") {
    do {
      try Data(value.utf8).write(to: root.appendingPathComponent("\(name).\(pid)"), options: .atomic)
    } catch { Darwin.exit(3) }
  }

  private func fail(_ message: String) -> Never {
    record("failure", message)
    Darwin.exit(1)
  }

  @objc private func didLaunch(_ notification: Notification) {
    window.makeKeyAndOrderFront(nil)
    if CommandLine.arguments.contains("--probe-original") {
      window.beginSheet(sheet)
      DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { self.exchangeAndReopen() }
    } else {
      guard update.lastFailedCheck == nil else { fail("Saved failure survived the successful install") }
      inspect(samples: 0)
    }
  }

  private func exchangeAndReopen() {
    guard window.attachedSheet === sheet, sheet.isVisible else { fail("AppKit sheet is not attached") }
    do {
      let staged = root.appendingPathComponent("Staged.app", isDirectory: true)
      let original = try ModUpdateFileIdentity(app)
      let replacement = try ModUpdateFileIdentity(staged)
      try ModUpdateExchange(staged, app)
      guard try original.sameObject(staged), try replacement.sameObject(app) else { fail("Swap failed") }
      try update.prepareProbe(at: app, backup: staged)
    } catch { fail("Cannot prepare the post-install state: \(error)") }

    update.setProbeBusy(true)
    guard delegate.applicationShouldTerminate(NSApplication.shared) == .terminateCancel
    else { fail("Delegate failed to veto quit during maintenance") }
    update.reopen()
    update.setProbeBusy(false)
    DispatchQueue.main.async {
      guard self.window.attachedSheet === self.sheet,
            self.delegate.applicationShouldTerminate(NSApplication.shared) == .terminateNow
      else { self.fail("Expected to be able to quit with the sheet attached") }
      self.record("requested")
      self.update.reopen()
      self.record("returned")
      DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
        self.record("closing-sheet")
        self.window.endSheet(self.sheet)
        DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
          guard self.window.attachedSheet == nil else { self.fail("Sheet remained visible") }
          self.record("retry-without-sheet")
          self.update.reopen()
          self.record("retry-returned")
          DispatchQueue.main.asyncAfter(deadline: .now() + 2) {
            self.fail("Launcher did not quit even after sheet closed: \(self.update.details)")
          }
        }
      }
    }
  }

  private func inspect(samples: Int) {
    let files = FileManager.default
    if !files.fileExists(atPath: root.path) || files.fileExists(atPath: root.appendingPathComponent("stop").path) {
      NSApplication.shared.terminate(nil)
      return
    }
    // Python creates this marker only after waiting for the old process to exit.
    var next = 0
    if files.fileExists(atPath: root.appendingPathComponent("inspect").path) {
      let live = NSRunningApplication.runningApplications(withBundleIdentifier: identifier)
      if window.isVisible, live.count == 1, live.first?.processIdentifier == pid {
        next = samples + 1
        if next == 21 { record("ready") }
      }
    }
    DispatchQueue.main.asyncAfter(deadline: .now() + 0.1) { [next] in self.inspect(samples: next) }
  }
}
