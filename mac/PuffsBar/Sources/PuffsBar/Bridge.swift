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
        // From here on: missing on a bridge from before 26 Dec
        let build: String?
        let provider_month_usd: [String: [Double?]]?   // "claude" and "openai": spent, limit
        let warnings: [Warning]?
        let openai_sees: [String: Bool]?               // what the running bridge may give OpenAI
        let panel: Panel?                              // only when asked for: the panel is open
    }
    /// Something that needs a person (companion/puffs_panel.py).
    struct Warning: Decodable, Identifiable {
        let key: String, title: String, sub: String
        let since: Double
        var id: String { key }
    }
    struct Panel: Decodable {
        struct Device: Decodable { let battery: Int; let charging: Bool; let at: Double; let build: String }
        struct Notes: Decodable { let last: Double; let waiting: Int?; let failed: Int; let folder: String? }
        let device: Device?
        let last_alert: Double
        let notes: Notes
        let staged: Bool       // a build for Puffs that it hasn't fetched yet
        let needs: [String]    // what OpenAI must be allowed to see before it can be chosen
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
        // what OpenAI can see; missing with an older tools/puffs_config.py
        var live_voice: Bool?
        var voice_personal: Bool?
        var voice_private: Bool?
        var voice_cameras: Bool?
        var gpt_pictures: Bool?

        subscript(key: String) -> Bool? {
            switch key {
            case "live_voice": return live_voice
            case "voice_personal": return voice_personal
            case "voice_private": return voice_private
            case "voice_cameras": return voice_cameras
            case "gpt_pictures": return gpt_pictures
            default: return nil
            }
        }
    }

    @Published private(set) var state: State = .starting
    @Published private(set) var health: Health?
    @Published private(set) var switches: Switches?
    @Published private(set) var voice = "…"   // Chatterbox: loaded / loading / unloaded / not running
    @Published private(set) var busy = false
    @Published private(set) var stoppedAt: Date?
    @Published private(set) var updates: [String] = []   // new versions that aren't running yet
    @Published private(set) var retriedNotes = Date.distantPast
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
    private var misses = 0                      // checks in a row without an answer
    private var lastStuck = Date.distantPast    // when a stuck bridge was last restarted
    private var timer: Timer?
    private var checking = false
    private var opening = false
    private var lastPid: Int32 = 0              // the bridge that answered last
    private var exitWatch: DispatchSourceProcess?   // a bridge this app didn't start (it was running already)
    private var watchedPid: Int32 = 0
    private var saving: Task<Void, Never>?      // the switch being saved; the next one waits for it
    private let appFile = Bridge.changed(Bundle.main.executableURL)   // this app's own file, as it was started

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
            schedule()
        }
    }

    /// Made-up data for a picture of the panel (Snapshot.swift). Starts, asks and changes nothing.
    init(sample: Snapshot.Sample) {
        repo = URL(fileURLWithPath: "/")
        opening = true   // so panelOpened() never asks the real bridge
        state = .running
        health = sample.health
        switches = sample.switches
        updates = sample.updates
    }

    // MARK: when to look

    /// Every 3 s only while someone is looking or something is wrong; once a minute otherwise. A bridge that
    /// quits is heard at once (terminationHandler, exitWatch), so the minute is only for one that hangs.
    /// It was every 3 s, twice, day and night: about 57,600 requests a day (26 Dec).
    static let openEvery: TimeInterval = 3, closedEvery: TimeInterval = 60, troubleEvery: TimeInterval = 10

    /// The panel is the app's only wide window; the menu bar item's own window is small.
    private var panelIsOpen: Bool { NSApp?.windows.contains { $0.isVisible && $0.frame.width >= 300 } ?? false }

    private func schedule() {
        timer?.invalidate()
        let open = panelIsOpen
        let every = open ? Self.openEvery
            : (state == .running || state == .stopped) ? Self.closedEvery : Self.troubleEvery
        let t = Timer(timeInterval: every, repeats: false) { [weak self] _ in
            Task { @MainActor in await self?.check() }
        }
        t.tolerance = open ? 0.3 : every / 4   // macOS may join it with other wake-ups
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    private func check() async {
        guard !checking else { return }   // the check that is running sets the next one
        checking = true
        await poll()
        checking = false
        schedule()
    }

    /// The panel came up: everything fresh now, then every 3 s while it's open.
    func panelOpened() {
        guard !opening else { return }   // asked twice for one click
        opening = true
        Task {
            defer { opening = false }
            try? await Task.sleep(nanoseconds: 200_000_000)   // the window is on screen by then
            guard panelIsOpen else { return }
            await refreshSwitches()   // config.json may have been edited by hand
            await check()
        }
    }

    /// Hear at once when a bridge started by someone else (an earlier run of this app) exits.
    private func watchExit(of pid: Int32) {
        guard child == nil, pid > 1, pid != watchedPid else { return }
        exitWatch?.cancel()
        watchedPid = pid
        let src = DispatchSource.makeProcessSource(identifier: pid, eventMask: .exit, queue: .main)
        src.setEventHandler { [weak self] in
            Task { @MainActor in
                guard let self, self.watchedPid == pid else { return }
                self.exitWatch?.cancel()
                self.exitWatch = nil
                self.watchedPid = 0
                if self.child == nil { self.relaunchAfterExit() }
            }
        }
        exitWatch = src
        src.resume()
    }

    /// Running but not answering: three misses in a row, so not one slow moment or the Mac just waking up.
    /// At most every 10 minutes: a bridge that hangs at every start is left red for a person to see.
    private func restartIfStuck() async {
        guard misses >= 3, !busy, !userStopped, Date().timeIntervalSince(lastStart) > 120,
              Date().timeIntervalSince(lastStuck) > 600 else { return }
        let pid = lastPid
        guard pid > 1, await bridgePids().contains(pid), !busy, !userStopped else { return }   // still our bridge
        lastStuck = Date()
        busy = true
        let awake = holdAwake("restarting a Puffs bridge that stopped answering")
        kill(pid, SIGUSR1)   // every thread's stack into puffs-bridge.log: what it hung on
        try? await Task.sleep(nanoseconds: 1_000_000_000)
        await killBridge()
        await launch()
        ProcessInfo.processInfo.endActivity(awake)
        busy = false
    }

    // MARK: colours and words

    var dotColor: NSColor {
        switch state {
        case .running: return needsRestart || !warnings.isEmpty ? .systemOrange : .systemGreen
        case .starting: return .systemOrange
        case .notAnswering: return .systemRed
        case .stopped: return .systemGray
        }
    }

    var statusLine: String {
        switch state {
        case .running:
            guard let h = health else { return "Running" }
            if warnings.count == 1 { return "1 thing needs you" }
            if warnings.count > 1 { return "\(warnings.count) things need you" }
            let since = Date().addingTimeInterval(-h.up_s)
            return "Running since \(Self.clock.string(from: since))"
        case .starting: return "Starting…"
        case .notAnswering: return "Not answering on port \(port)"
        case .stopped:
            if let t = stoppedAt { return "Stopped at \(Self.clock.string(from: t))" }
            return "Stopped"
        }
    }

    var warnings: [Warning] { state == .running ? health?.warnings ?? [] : [] }

    var seenLine: String {
        guard let s = health?.keychain_s, s >= 0 else { return "Not seen yet" }
        return "Seen \(Self.ago(s)) ago"
    }

    /// The time today, "yesterday", or the date.
    static func when(_ ts: Double) -> String {
        let d = Date(timeIntervalSince1970: ts)
        if Calendar.current.isDateInToday(d) { return clock.string(from: d) }
        if Calendar.current.isDateInYesterday(d) { return "yesterday" }
        return d.formatted(.dateTime.month(.abbreviated).day())
    }

    static let sees = [("live_voice", "Live voice"), ("voice_personal", "Notes for OpenAI"), ("voice_private", "Mail for OpenAI"),
                       ("voice_cameras", "Cameras for OpenAI"), ("gpt_pictures", "Pictures for OpenAI")]

    /// The switches in config.json that differ from what the running bridge has on.
    var pendingChanges: [String] {
        guard state == .running, let f = health?.features, let s = switches else { return [] }
        var out: [String] = []
        if s.cameras_set && s.cameras != (f.cameras != nil) { out.append("Camera alerts \(s.cameras ? "on" : "off")") }
        if s.watch != f.watch { out.append("Watching \(s.watch ? "on" : "off")") }
        if s.sonos != (f.sonos != nil) { out.append("Music \(s.sonos ? "on" : "off")") }
        if s.long_jobs != f.long_jobs { out.append("Mac jobs \(s.long_jobs ? "on" : "off")") }
        if s.away_set && s.away != f.away { out.append("Away access \(s.away ? "on" : "off")") }
        if let now = health?.openai_sees {
            for (key, name) in Self.sees where s[key] != nil && now[key] != nil && s[key] != now[key] {
                out.append("\(name) \(s[key] == true ? "on" : "off")")
            }
        }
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
        schedule()   // by how it went: once a minute, or sooner while something is wrong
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
        misses = h == nil ? misses + 1 : 0
        if let h {
            missedSince = nil
            state = .running
            lastPid = h.pid
            watchExit(of: h.pid)
        } else if userStopped {
            state = .stopped
        } else if Date().timeIntervalSince(lastStart) < 30 {
            state = .starting
        } else {
            if missedSince == nil { missedSince = Date() }
            state = .notAnswering
            if watchedPid > 1 && kill(watchedPid, 0) != 0 { watchedPid = 0 }   // gone before it could be watched
            // keep it running, like launchd's KeepAlive did: a crashed bridge comes back after 10 s
            if child == nil && watchedPid == 0 && Date().timeIntervalSince(missedSince!) >= 10 && !busy {
                missedSince = nil
                await launch()
            } else {
                await restartIfStuck()
            }
        }
        if panelIsOpen { voice = await chatterboxStatus() }   // shown there and nowhere else
        if panelIsOpen { updates = waitingUpdates() }
    }

    /// New versions that are here but not running yet, in words. Empty: up to date.
    private func waitingUpdates() -> [String] {
        var out: [String] = []
        if health?.panel?.staged == true { out.append("Puffs hasn't fetched its new version yet.") }
        if let running = health?.build, running != "repo folder",
           let installed = try? String(contentsOf: base.appendingPathComponent("BUILD"), encoding: .utf8),
           String(installed.trimmingCharacters(in: .whitespacesAndNewlines).prefix(140)) != running {
            out.append("The bridge's new version starts with Restart.")
        }
        if appFile != Self.changed(Bundle.main.executableURL) {
            out.append("This app's new version starts when you quit it and open it again.")
        }
        return out
    }

    private static func changed(_ file: URL?) -> Date? {
        guard let file else { return nil }
        return (try? FileManager.default.attributesOfItem(atPath: file.path))?[.modificationDate] as? Date
    }

    private func fetchHealth() async -> Health? {
        guard let url = URL(string: "http://127.0.0.1:\(port)/health\(panelIsOpen ? "?panel=1" : "")") else { return nil }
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

    /// One at a time: each save reads the whole file and writes it back, so two at once could lose one.
    func set(_ name: String, _ on: Bool) {
        let before = saving
        saving = Task {
            await before?.value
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

    /// Write up the voice notes that failed, now.
    func retryNotes() {
        retriedNotes = Date()
        Task {
            if await bridgePost("/vnote/retry") == nil { lastError = "Couldn't reach the bridge" }
        }
    }

    func openNotes() {
        guard let folder = health?.panel?.notes.folder else { return }
        NSWorkspace.shared.open(URL(fileURLWithPath: folder, isDirectory: true))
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
