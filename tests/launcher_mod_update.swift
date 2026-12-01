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

  static func main() throws {
    #if os(macOS)
    if CommandLine.arguments.count == 5, CommandLine.arguments[1] == "--exchange-child" {
      if CommandLine.arguments[2] == "before" { _exit(71) }
      try ModUpdateExchange(URL(fileURLWithPath: CommandLine.arguments[3]), URL(fileURLWithPath: CommandLine.arguments[4]))
      _exit(72) // Deliberate abrupt exit: no Swift/Foundation cleanup after activation.
    }
    #endif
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
    try require(try ModUpdateCandidate.tag(in: index, channel: .release) == "v2.5.0", "Exact channel selection")
    try rejects("wrong index schema") {
      _ = try ModUpdateCandidate.tag(in: Data(#"{"schema":2,"channels":{"release":"v2.5.0"}}"#.utf8), channel: .release)
    }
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
    try require(candidate.downloadURL.absoluteString == "https://github.com/Guffawaffle/stfc-mod/releases/download/v2.5.0/stfc-community-mod-installer.dmg", "Fixed repository/asset URL")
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
    #if os(macOS)
    let files = FileManager.default
    let parent = files.temporaryDirectory.appendingPathComponent("mod-update-failure-test-" + UUID().uuidString)
    try files.createDirectory(at: parent, withIntermediateDirectories: false)
    defer { try? files.removeItem(at: parent) }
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
    for point in ["before", "after"] {
      let recovery = try ModUpdateOwnedDirectory(parent: parent, prefix: "recovery-")
      let staged = recovery.url.appendingPathComponent("Previous.app")
      let installed = parent.appendingPathComponent("Installed-\(point).app")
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
        try ModUpdateExchange(staged, installed)
        try require(try String(contentsOf: installed.appendingPathComponent("payload"), encoding: .utf8) == "old", "Atomic rollback restores old app")
      }
    }
    #endif
    print("PASS: mod update feed, manifest, channel/version and self-path policy")
  }
}
