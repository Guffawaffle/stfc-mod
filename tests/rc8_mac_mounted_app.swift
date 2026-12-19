// One experiment per fresh runner so the assessment cannot warm the direct path.
import Darwin
import Foundation

@main
struct RC8Probe {
  static let tag = "v2.12.0-rc.8"
  enum Problem: Error { case mode, manifest, identity, checksum, assessment }

  static func main() async {
    do {
      try await run()
    } catch let failure as ModUpdateCheckFailure {
      print(ModUpdateCheckReport(failure, runningTag: "v2.12.0-rc.7", target: tag).supportText)
      exit(1)
    } catch let problem as Problem {
      print("PROBE failed: \(problem)")
      exit(1)
    } catch {
      print("PROBE failed: \(type(of: error)) code \((error as NSError).code)")
      exit(1)
    }
  }

  static func run() async throws {
    guard let mode = CommandLine.arguments.dropFirst().first, ["direct", "assess"].contains(mode)
    else { throw Problem.mode }
    print("PROBE mode=\(mode) fetching published \(tag) manifest")
    let files = FileManager.default
    let url = URL(string: "https://github.com/Guffawaffle/stfc-mod/releases/download/\(tag)/release-manifest.json")!
    let manifest = try await ModUpdateTransfer(limit: 131_072).fetch(url)
    defer { try? files.removeItem(at: manifest) }
    let data = try Data(contentsOf: manifest)
    guard ModUpdateSystem.digest(data) == "beb05176013ded27de075bdd579ff360518506f4284a29aed44264f4f3617e09"
    else { throw Problem.manifest }
    let candidate = try ModUpdateCandidate.read(data, tag: tag, channel: .pre)
    guard candidate.source == "a4a3bf93140d9e4cd0d81ccb2c7c07dbec694518", candidate.buildRun == "50490111441",
      candidate.sha256 == "9abfcc66f621d7d51d432ae9bf4eed83678adc50b5f8b398a83ae28214a48638"
    else { throw Problem.identity }

    print("PROBE manifest verified, fetching DMG for build \(candidate.buildRun)")
    let download = try await ModUpdateTransfer(limit: 1_073_741_824).fetch(candidate.downloadURL)
    defer { try? files.removeItem(at: download) }
    guard try ModUpdateSystem.hash(download) == candidate.sha256 else { throw Problem.checksum }
    print("PROBE verified DMG SHA-256 \(candidate.sha256)")
    // Use the same extension in both groups. prepare moves this to its own installer.dmg.
    let image = download.appendingPathExtension("dmg")
    try files.moveItem(at: download, to: image)
    defer { try? files.removeItem(at: image) }
    if mode == "assess" {
      let check = Process()
      check.executableURL = URL(fileURLWithPath: "/usr/sbin/spctl")
      check.arguments = ["--assess", "--type", "open", "--context", "context:primary-signature",
        "--verbose=2", image.path]
      check.standardInput = FileHandle.nullDevice
      try check.run()
      check.waitUntilExit()
      print("PROBE outer DMG assessment status \(check.terminationStatus)")
      guard check.terminationReason == .exit, check.terminationStatus == 0 else { throw Problem.assessment }
    }
    print("PROBE entering RC.7 prepare")
    let prepared = try await Task.detached {
      try ModUpdateSystem.prepare(image, candidate: candidate, team: ModUpdateCandidate.publisherTeam)
    }.value
    try prepared.workspace.removeIfOwned()
    print("PROBE PASS: mounted and copied app validated, disk image detached, workspace removed")
  }
}
