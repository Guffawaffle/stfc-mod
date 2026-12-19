// No external assessment. The code under test must verify the downloaded DMG unaided.
import Darwin
import Foundation

@main
struct RC8Probe {
  static let tag = "v2.12.0-rc.8"
  enum Problem: Error { case manifest, identity, checksum, negativeControl }

  static func main() async {
    do {
      try await run()
    } catch let failure as ModUpdateCheckFailure {
      print(ModUpdateCheckReport(failure, runningTag: "diagnostic", target: tag).supportText)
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
    print("PROBE patched updater fetching published \(tag) manifest")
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
    print("PROBE entering production prepare with the unmodified download")
    let prepared = try await Task.detached {
      try ModUpdateSystem.prepare(download, candidate: candidate, team: ModUpdateCandidate.publisherTeam)
    }.value
    try prepared.workspace.removeIfOwned()
    print("PROBE PASS: mounted and copied app validated, disk image detached, workspace removed")

    // An invalid file with the wrong digest must stop before assessment. With
    // its own digest it must stop at assessment, before hdiutil can run.
    let bytes = Data("Not a disk image".utf8)
    let fixture = ModUpdateCandidate(tag: tag, channel: .pre, source: candidate.source,
      profilesRevision: candidate.profilesRevision, buildRun: candidate.buildRun,
      sha256: ModUpdateSystem.digest(bytes), version: candidate.version)
    for check in [candidate, fixture] {
      let bad = files.temporaryDirectory.appendingPathComponent(UUID().uuidString)
      try bytes.write(to: bad, options: .withoutOverwriting)
      defer { try? files.removeItem(at: bad) }
      let expected: ModUpdateCheckFailure.Step = check.sha256 == candidate.sha256 ? .digest : .assess
      do {
        let unexpected = try ModUpdateSystem.prepare(bad, candidate: check, team: ModUpdateCandidate.publisherTeam)
        try unexpected.workspace.removeIfOwned()
        throw Problem.negativeControl
      } catch let failure as ModUpdateCheckFailure {
        guard failure.step == expected, failure.retainedAt == nil,
          (failure.cause as? ModUpdateFailure)?.reason == (expected == .digest ? .mismatch : .toolExit)
        else { throw failure }
        print("PROBE PASS: rejected invalid input at \(expected.rawValue)")
      }
    }
  }
}
