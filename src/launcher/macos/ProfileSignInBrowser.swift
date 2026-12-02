// Browser choices belong to the launcher. Profiles validates the selected browser and mode again at launch.
#if PROFILES_PREVIEW
import AppKit
import Foundation

enum ProfileSignInBrowser: String, Codable, CaseIterable, Sendable {
  case chrome, edge

  var name: String { self == .chrome ? "Google Chrome" : "Microsoft Edge" }
  // Edge's application identity differs from its com.microsoft.Edge policy domain.
  var bundleID: String { self == .chrome ? "com.google.Chrome" : "com.microsoft.edgemac" }
  var appURL: URL { URL(fileURLWithPath: "/Applications/\(name).app", isDirectory: true) }

  var isInstalled: Bool {
    Bundle(url: appURL)?.bundleIdentifier == bundleID
      && FileManager.default.isExecutableFile(atPath: appURL.appendingPathComponent("Contents/MacOS/\(name)").path)
  }
}

struct ProfileSignInChoice: Codable, Sendable {
  enum Mode: String, Codable, Sendable {
    case isolated
    // Decode prior test preferences so choosing the replacement browser is explicit.
    case retiredPrivate = "incognito-test"
  }
  let browser: ProfileSignInBrowser
  let mode: Mode

  var arguments: [String] { ["--browser", browser.rawValue, "--browser-mode", Mode.isolated.rawValue] }
}

@MainActor
enum ProfileBrowserPrompt {
  private static func key(_ profileID: String) -> String { "launcher.profileSignIn.\(profileID)" }

  private static func saved(for profileID: String) -> ProfileSignInChoice? {
    guard let data = UserDefaults.standard.data(forKey: key(profileID)) else { return nil }
    return try? JSONDecoder().decode(ProfileSignInChoice.self, from: data)
  }

  static func summary(for profileID: String) -> String {
    guard let choice = saved(for: profileID) else { return "Choose a sign-in browser on first launch." }
    guard choice.mode == .isolated else { return "Choose a browser to replace private sign-in." }
    return "\(choice.browser.name) · separate sign-in"
  }

  static func forget(profileID: String) {
    UserDefaults.standard.removeObject(forKey: key(profileID))
  }

  static func choice(for profile: LaunchProfile, configure: Bool = false) throws -> ProfileSignInChoice? {
    let previous = saved(for: profile.id)
    if !configure, let previous, previous.mode == .isolated, previous.browser.isInstalled { return previous }

    let available = ProfileSignInBrowser.allCases.filter(\.isInstalled)
    guard !available.isEmpty else {
      throw ProfileCoordinator.failure("Install Google Chrome or Microsoft Edge in Applications to sign in to a game profile.")
    }
    // This asks macOS which app handles HTTPS; it neither opens a page nor reads browser profiles or cookies.
    let defaultApp = URL(string: "https://scopely.com").flatMap { NSWorkspace.shared.urlForApplication(toOpen: $0) }
    let defaultID = defaultApp.flatMap { Bundle(url: $0)?.bundleIdentifier }
    let defaultBrowser = available.first {
      $0.bundleID == defaultID
        && $0.appURL.resolvingSymlinksInPath().standardizedFileURL == defaultApp?.resolvingSymlinksInPath().standardizedFileURL
    }
    let defaultName = defaultApp?.deletingPathExtension().lastPathComponent ?? "unavailable"

    let alert = NSAlert()
    alert.messageText = "Sign-in browser for \(profile.name)"
    let browserSupport = defaultBrowser != nil
      ? "Your default browser is \(defaultName)."
      : "Your default browser is \(defaultName). Choose Chrome or Edge installed in Applications."
    let previousChoice = previous?.mode == .retiredPrivate
      ? "Private sign-in testing has ended. Choose a browser to continue.\n\n" : ""
    alert.informativeText = previousChoice + browserSupport
      + " Each game profile uses separate browser data to keep its sign-in apart. Your usual browser profile is unchanged."
    alert.addButton(withTitle: "Save choice")
    alert.addButton(withTitle: "Cancel")

    let accessory = NSView(frame: NSRect(x: 0, y: 0, width: 420, height: 32))
    let browser = NSPopUpButton(frame: NSRect(x: 0, y: 0, width: 420, height: 26), pullsDown: false)
    browser.addItems(withTitles: available.map { $0.name + ($0 == defaultBrowser ? " (default browser)" : "") })
    let initial = previous?.browser ?? defaultBrowser ?? available[0]
    browser.selectItem(at: available.firstIndex(of: initial) ?? 0)
    browser.setAccessibilityLabel("Sign-in browser")
    accessory.addSubview(browser)

    alert.accessoryView = accessory

    guard alert.runModal() == .alertFirstButtonReturn else { return nil }
    guard available.indices.contains(browser.indexOfSelectedItem) else {
      throw ProfileCoordinator.failure("Choose an available sign-in browser.")
    }
    let choice = ProfileSignInChoice(browser: available[browser.indexOfSelectedItem],
                                     mode: .isolated)
    UserDefaults.standard.set(try JSONEncoder().encode(choice), forKey: key(profile.id))
    return choice
  }
}
#endif
