import AppKit
import Foundation
import ServiceManagement

/// Runs the Puffs bridge as this app's own child (in place of tools/bridge.sh's
/// LaunchAgent and its osascript wrapper), watches /health, and flips the
/// switches in config.json through tools/puffs_config.py.
@MainActor
final class Bridge: ObservableObject {
    enum State: Equatable { case starting, running, notAnswering, stopped }

    struct Health: Decodable {
        let pid: Int32
        let up_s: Double
        let keychain_s: Double?
        let features: Features?
        let model: Model?
    }
    /// Which company's model Puffs runs on (companion/puffs_model_switch.py). Missing on an older bridge.
    struct Model: Decodable { let now: String; let gpt_ready: Bool; let say: String? }
    struct Features: Decodable {
        struct Cam: Decodable { let count: Int; let paused_min: Int }
        struct Sonos: Decodable { let rooms: Int }
        let cameras: Cam?
        let watch: Bool
        let sonos: Sonos?
        let long_jobs: Bool
        let away: Bool
        let tts: String?
    }
    struct Switches: Decodable, Equatable {
        var cameras: Bool
        var watch: Bool
        var sonos: Bool
        var long_jobs: Bool
        var away: Bool
        var away_set: Bool
        var cameras_set: Bool
        var tts: String
    }

    @Published private(set) var state: State = .starting
    @Published private(set) var health: Health?
    @Published private(set) var switches: Switches?
    @Published private(set) var voice = "…"   // Chatterbox: loaded / loading / unloaded / not running
    @Published private(set) var busy = false
    @Published private(set) var stoppedAt: Date?
    @Published var lastError: String?

    let repo: URL
    /// The bridge runs from an installed copy of one commit (tools/puffs_install.py; audit, 18 Dec),
    /// so a restart never picks up whatever the repo folder happens to have checked out.
    /// Until something is installed, it runs from the repo as before.
    private var base: URL {
        let installed = URL(fileURLWithPath: NSHomeDirectory() + "/Library/Application Support/Puffs/current")
        let bridge = installed.appendingPathComponent("companion/puffs_bridge.py").path
        return FileManager.default.fileExists(atPath: bridge) ? installed : repo
    }
    private var companion: URL { base.appendingPathComponent("companion") }
    private var python: URL { companion.appendingPathComponent(".venv/bin/python") }
    private let port = 8765
    private let label = "is.puffs.bridge"
    private var child: Process?
    private var lastStart = Date.distantPast
    private var missedSince: Date?
    private var timer: Timer?

    /// Stop means stop: remembered across app restarts and logins until Start.
    private var userStopped: Bool {
        get { UserDefaults.standard.bool(forKey: "userStopped") }
        set { UserDefaults.standard.set(newValue, forKey: "userStopped") }
    }

    init() {
        let fromPlist = Bundle.main.object(forInfoDictionaryKey: "PuffsRepo") as? String
        repo = URL(fileURLWithPath: fromPlist ?? (NSHomeDirectory() + "/puffs-keychain"))
        if userStopped { state = .stopped }
        try? SMAppService.mainApp.register()   // open at login, once; a no-op after that
        Task {
            await takeOverFromLaunchAgent()
            await refreshSwitches()
            await poll()
        }
        timer = Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { [weak self] _ in
            Task { await self?.poll() }
        }
    }

    // MARK: colours and words

    var dotColor: NSColor {
        switch state {
        case .running: return needsRestart ? .systemOrange : .systemGreen
        case .starting: return .systemOrange
        case .notAnswering: return .systemRed
        case .stopped: return .systemGray
        }
    }

    var statusLine: String {
        switch state {
        case .running:
            guard let h = health else { return "Running" }
            let since = Date().addingTimeInterval(-h.up_s)
            return "Running since \(Self.clock.string(from: since)) · answering"
        case .starting: return "Starting…"
        case .notAnswering: return "Not answering on port \(port)"
        case .stopped:
            if let t = stoppedAt { return "Stopped at \(Self.clock.string(from: t))" }
            return "Stopped"
        }
    }

    var keychainLine: String? {
        guard state == .running, let s = health?.keychain_s else { return nil }
        if s < 0 { return "Keychain: not seen since the bridge started" }
        return "Keychain: seen \(Self.ago(s)) ago"
    }

    /// The switches in config.json that differ from what the running bridge has on.
    var pendingChanges: [String] {
        guard state == .running, let f = health?.features, let s = switches else { return [] }
        var out: [String] = []
        if s.cameras_set && s.cameras != (f.cameras != nil) { out.append("Camera alerts \(s.cameras ? "on" : "off")") }
        if s.watch != f.watch { out.append("Watching \(s.watch ? "on" : "off")") }
        if s.sonos != (f.sonos != nil) { out.append("Music \(s.sonos ? "on" : "off")") }
        if s.long_jobs != f.long_jobs { out.append("Mac jobs \(s.long_jobs ? "on" : "off")") }
        if s.away_set && s.away != f.away { out.append("Away access \(s.away ? "on" : "off")") }
        return out
    }
    var needsRestart: Bool { !pendingChanges.isEmpty }

    static let clock: DateFormatter = {
        let f = DateFormatter(); f.timeStyle = .short; f.dateStyle = .none; return f
    }()
    static func ago(_ s: Double) -> String {
        if s < 90 { return "\(Int(s)) s" }
        if s < 5400 { return "\(Int(s / 60)) min" }
        return "\(Int(s / 3600)) h"
    }

    // MARK: start, stop, restart

    func start() {
        userStopped = false
        stoppedAt = nil
        Task { await launch() }
    }

    func stop() {
        userStopped = true
        Task {
            busy = true
            await killBridge()
            busy = false
            stoppedAt = Date()
            state = .stopped
        }
    }

    func restart() {
        userStopped = false
        stoppedAt = nil
        Task {
            busy = true
            let awake = holdAwake("restarting the Puffs bridge")
            await killBridge()
            await launch()
            ProcessInfo.processInfo.endActivity(awake)
            busy = false
        }
    }

    /// The bridge's caffeinate goes with it: with nothing else holding it awake, an idle Mac went into
    /// maintenance sleep at once and the bridge came back only at the next dark wake, 7.5 min later
    /// PuffsBar holds the Mac awake itself until the new bridge answers.
    private func holdAwake(_ why: String) -> NSObjectProtocol {
        ProcessInfo.processInfo.beginActivity(options: [.idleSystemSleepDisabled, .userInitiated], reason: why)
    }

    /// The bridge exited without Stop or Restart (a crash, or a TERM from a tool): back within about 2 s,
    /// the Mac held awake meanwhile, not after the poll's 10 s of misses.
    private func relaunchAfterExit() {
        guard !userStopped && !busy else { return }
        busy = true
        let awake = holdAwake("relaunching the Puffs bridge")
        Task {
            try? await Task.sleep(nanoseconds: 2_000_000_000)   // its port let go
            await launch()
            ProcessInfo.processInfo.endActivity(awake)
            busy = false
        }
    }

    private func launch() async {
        if await fetchHealth() != nil { await poll(); return }   // already up (by hand, or from before)
        state = .starting
        lastStart = Date()
        let p = Process()
        // caffeinate -i -s: the Mac doesn't idle-sleep while the bridge runs (on power), as before
        p.executableURL = URL(fileURLWithPath: "/usr/bin/caffeinate")
        // The bridge runs inside companion/bridge.sb (audit fix 2): puffs_launch.py starts it there
        // and starts its voice and camera helpers in their own sandboxes. "bridge_sandbox": false in
        // config.json, or no bridge.sb, runs it unsandboxed (the launcher logs why). An installed
        // build from before the launcher has no puffs_launch.py: started the old way, and said so.
        let launcher = companion.appendingPathComponent("puffs_launch.py")
        let sandboxed = FileManager.default.fileExists(atPath: launcher.path)
        p.arguments = sandboxed ? ["-i", "-s", python.path, "-I", "puffs_launch.py"]
                                : ["-i", "-s", python.path, "puffs_bridge.py"]
        p.currentDirectoryURL = companion
        var env = ProcessInfo.processInfo.environment
        env["PATH"] = "/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
        p.environment = env
        let errLog = URL(fileURLWithPath: NSHomeDirectory() + "/Library/Logs/puffs-bridge.err.log")
        if !FileManager.default.fileExists(atPath: errLog.path) {
            FileManager.default.createFile(atPath: errLog.path, contents: nil)
        }
        if let h = try? FileHandle(forWritingTo: errLog) {
            h.seekToEndOfFile()
            if !sandboxed {
                h.write(Data("[PuffsBar] no companion/puffs_launch.py in this build: the bridge runs WITHOUT its sandbox\n".utf8))
            }
            p.standardOutput = h
            p.standardError = h
        }
        p.terminationHandler = { [weak self] _ in
            Task { @MainActor in
                guard let self, self.child === p else { return }
                self.child = nil
                self.relaunchAfterExit()
            }
        }
        do {
            try p.run()
            child = p
        } catch {
            lastError = "Couldn't start the bridge: \(error.localizedDescription)"
            state = .notAnswering
            return
        }
        for _ in 0..<60 {   // up to 30 s; it usually answers in about 1 s
            try? await Task.sleep(nanoseconds: 500_000_000)
            if await fetchHealth() != nil { break }
        }
        await poll()
    }

    /// TERM the bridge's Python (not caffeinate, which then exits with it), KILL after 10 s.
    private func killBridge() async {
        var pids: [Int32] = []
        if let h = await fetchHealth() { pids.append(h.pid) }
        pids += await bridgePids()
        for pid in Set(pids) where pid > 1 {
            kill(pid, SIGTERM)
            for _ in 0..<20 {
                if kill(pid, 0) != 0 { break }
                try? await Task.sleep(nanoseconds: 500_000_000)
            }
            if kill(pid, 0) == 0 { kill(pid, SIGKILL) }
        }
        health = nil
    }

    /// Bridges started from this repo's companion folder, found when /health doesn't answer.
    private func bridgePids() async -> [Int32] {
        let out = await run("/usr/bin/pgrep", ["-U", String(getuid()), "-f", "puffs_bridge\\.py$"])
        return out.split(separator: "\n").compactMap { Int32($0.trimmingCharacters(in: .whitespaces)) }
    }

    /// The old LaunchAgent would start a second bridge and bring back a stopped one:
    /// boot it out and disable it (its plist stays; tools/bridge.sh install brings it back).
    private func takeOverFromLaunchAgent() async {
        let domain = "gui/\(getuid())"
        let printed = await run("/bin/launchctl", ["print", "\(domain)/\(label)"])
        guard !printed.isEmpty else { return }
        _ = await run("/bin/launchctl", ["bootout", "\(domain)/\(label)"])
        _ = await run("/bin/launchctl", ["disable", "\(domain)/\(label)"])
        try? await Task.sleep(nanoseconds: 1_000_000_000)
    }

    // MARK: watching

    func poll() async {
        let h = await fetchHealth()
        health = h
        if h != nil {
            missedSince = nil
            state = .running
        } else if userStopped {
            state = .stopped
        } else if Date().timeIntervalSince(lastStart) < 30 {
            state = .starting
        } else {
            if missedSince == nil { missedSince = Date() }
            state = .notAnswering
            // keep it running, like launchd's KeepAlive did: a crashed bridge comes back after 10 s
            if child == nil && Date().timeIntervalSince(missedSince!) >= 10 && !busy {
                missedSince = nil
                await launch()
            }
        }
        voice = await chatterboxStatus()
    }

    private func fetchHealth() async -> Health? {
        guard let url = URL(string: "http://127.0.0.1:\(port)/health") else { return nil }
        var req = URLRequest(url: url)
        req.timeoutInterval = 3
        guard let (data, _) = try? await URLSession.shared.data(for: req) else { return nil }
        return try? JSONDecoder().decode(Health.self, from: data)
    }

    private func chatterboxStatus() async -> String {
        guard let url = URL(string: "http://127.0.0.1:8768/status") else { return "not running" }
        var req = URLRequest(url: url)
        req.timeoutInterval = 2
        guard let (data, _) = try? await URLSession.shared.data(for: req) else { return "not running" }
        return String(decoding: data, as: UTF8.self)
    }

    // MARK: switches and actions

    func refreshSwitches() async {
        let out = await run(python.path, [base.appendingPathComponent("tools/puffs_config.py").path, "get"])
        switches = try? JSONDecoder().decode(Switches.self, from: Data(out.utf8))
    }

    func set(_ name: String, _ on: Bool) {
        Task {
            let out = await run(python.path,
                                [base.appendingPathComponent("tools/puffs_config.py").path, "set", name, on ? "on" : "off"])
            if let s = try? JSONDecoder().decode(Switches.self, from: Data(out.utf8)) {
                switches = s
            } else {
                lastError = "Couldn't save the switch"
            }
        }
    }

    func pauseCameras(minutes: Int) {
        Task {
            _ = await bridgePost("/camera/pause?min=\(minutes)")
            await poll()
        }
    }

    /// Claude or GPT, for everything Puffs asks a model. Takes effect at once, no restart.
    func useModel(_ name: String) {
        Task {
            let out = await bridgePost("/model?use=\(name)")
            let got = out.flatMap { try? JSONDecoder().decode(Model.self, from: $0) }
            lastError = got?.now == name ? nil : (got?.say ?? "Couldn't switch the model")
            await poll()
        }
    }

    func freeVoiceMemory() {
        Task {
            guard let url = URL(string: "http://127.0.0.1:8768/unload") else { return }
            var req = URLRequest(url: url)
            req.httpMethod = "POST"
            req.timeoutInterval = 5
            _ = try? await URLSession.shared.data(for: req)
            voice = await chatterboxStatus()
        }
    }

    /// A token-checked POST on the bridge (the keychain's own API), token read from config.json.
    private func bridgePost(_ path: String) async -> Data? {
        let cfgURL = URL(fileURLWithPath: NSHomeDirectory() + "/.config/puffs/config.json")
        guard let raw = try? Data(contentsOf: cfgURL),
              let cfg = try? JSONSerialization.jsonObject(with: raw) as? [String: Any],
              let token = cfg["token"] as? String,
              let url = URL(string: "http://127.0.0.1:\(port)\(path)") else { return nil }
        var req = URLRequest(url: url)
        req.httpMethod = "POST"
        req.httpBody = Data()
        req.setValue(token, forHTTPHeaderField: "X-Puffs-Token")
        req.timeoutInterval = 5
        return try? await URLSession.shared.data(for: req).0
    }

    func openLog() {
        NSWorkspace.shared.open(URL(fileURLWithPath: NSHomeDirectory() + "/Library/Logs/puffs-bridge.log"))
    }

    func openSettings() {
        Task { _ = await run("/usr/bin/open", ["-t", NSHomeDirectory() + "/.config/puffs/config.json"]) }
    }

    /// Runs a command off the main thread and returns its output ("" on failure).
    private func run(_ exe: String, _ args: [String]) async -> String {
        await Task.detached {
            let p = Process()
            p.executableURL = URL(fileURLWithPath: exe)
            p.arguments = args
            let pipe = Pipe()
            p.standardOutput = pipe
            p.standardError = FileHandle.nullDevice
            do { try p.run() } catch { return "" }
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            p.waitUntilExit()
            return p.terminationStatus == 0 ? String(decoding: data, as: UTF8.self) : ""
        }.value
    }
}
