import AppKit
import SwiftUI

/// SwiftUI's @State is a macro in the macOS 27 SDK, and its plugin comes only with Xcode. The alias names the
/// property wrapper itself, so Apple's command line tools are still enough.
typealias ViewState = SwiftUI.State

/// The menu bar panel (mockup "Puffs Mac panel refresh", OK'd 26 Dec 2:45 PM).
struct PanelView: View {
    @EnvironmentObject var bridge: Bridge
    @EnvironmentObject var link: KeychainLink
    @ViewState var showSees = false   // the "What OpenAI can see" page

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if showSees { SeesPage(back: { showSees = false }) } else { main }
        }
        .padding(14)
        .frame(width: 360)
        .onAppear { bridge.panelOpened() }
        // the same window comes back on the next click, and onAppear doesn't always: key means it's open
        .onReceive(NotificationCenter.default.publisher(for: NSWindow.didBecomeKeyNotification)) { _ in
            bridge.panelOpened()
        }
    }

    @ViewBuilder private var main: some View {
        header
        if let err = bridge.lastError {
            Text(err).font(.caption).foregroundStyle(.red)
        }
        RestartNote()
        needsYou
        if bridge.state == .running { device }
        if link.on {
            Text(link.line + (link.sent > 0 ? " · \(link.sent) nudges sent" : ""))
                .font(.caption).foregroundStyle(.secondary)
        }
        if let m = bridge.health?.model, m.now != "other" { model(m) }
        month
        features
        if bridge.switches?.live_voice != nil {
            Button { showSees = true } label: {
                Row(icon: "eye.fill", color: Badge.teal, title: "What OpenAI can see", sub: seesLine) {
                    Image(systemName: "chevron.right").font(.caption.weight(.semibold)).foregroundStyle(.secondary)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .card()
        }
        footer
    }

    private var header: some View {
        HStack(spacing: 10) {
            Image(systemName: "pawprint.fill").font(.system(size: 17))
                .foregroundStyle(Color(red: 0.42, green: 0.23, blue: 0))
                .frame(width: 36, height: 36)
                .background(Circle().fill(Color(red: 1, green: 0.84, blue: 0.65)))
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text("Puffs").font(.headline)
                HStack(spacing: 5) {
                    Image(nsImage: Dot.image(bridge.dotColor)).accessibilityHidden(true)
                    Text(bridge.statusLine).font(.caption).foregroundStyle(.secondary)
                }
            }
            Spacer()
            Group {
                if bridge.state == .stopped {
                    Button("Start") { bridge.start() }.buttonStyle(.borderedProminent)
                } else {
                    Button("Stop") { bridge.stop() }
                    Button("Restart") { bridge.restart() }
                }
            }
            .controlSize(.small)
            .disabled(bridge.busy)
        }
    }

    /// What needs a person. A voice note that failed is said in its own row, with its button.
    @ViewBuilder private var needsYou: some View {
        let list = bridge.warnings.filter { $0.key != "vnotes" }
        if !list.isEmpty {
            VStack(alignment: .leading, spacing: 8) {
                ForEach(list) { w in
                    HStack(alignment: .top, spacing: 8) {
                        Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
                            .accessibilityHidden(true)
                        VStack(alignment: .leading, spacing: 1) {
                            Text(w.title).fontWeight(.semibold)
                            Text("Since \(Bridge.when(w.since)). \(w.sub)").font(.caption).foregroundStyle(.secondary)
                        }
                        .fixedSize(horizontal: false, vertical: true)
                        Spacer(minLength: 0)
                    }
                }
            }
            .padding(.horizontal, 10).padding(.vertical, 8)
            .amber()
        }
    }

    private var device: some View {
        HStack(spacing: 14) {
            if let d = bridge.health?.panel?.device {
                Label("\(d.battery)%", systemImage: battery(d))
                    .help("As of \(Bridge.when(d.at))\(d.charging ? ", charging" : "")")
            }
            Label(bridge.seenLine, systemImage: "wifi")
            Spacer()
            if bridge.health?.panel != nil {
                if bridge.updates.isEmpty {
                    Label("Up to date", systemImage: "checkmark.circle").help(versions)
                } else {
                    Label("Update waiting", systemImage: "arrow.down.circle.fill").foregroundStyle(.orange)
                        .help((bridge.updates + [versions]).joined(separator: "\n"))
                }
            }
        }
        .font(.callout).lineLimit(1)
        .padding(.horizontal, 11).padding(.vertical, 9)
        .card()
    }

    private func battery(_ d: Bridge.Panel.Device) -> String {
        if d.charging { return "battery.100.bolt" }
        return "battery.\(d.battery > 87 ? 100 : d.battery > 62 ? 75 : d.battery > 37 ? 50 : d.battery > 12 ? 25 : 0)"
    }

    private var versions: String {
        let app = Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "?"
        return "Puffs \(bridge.health?.panel?.device?.build ?? "?") · app \(app) · bridge \(bridge.health?.build?.prefix(8) ?? "?")"
    }

    private func model(_ m: Bridge.Model) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            Head("Runs on")
            Picker("Runs on", selection: Binding(get: { m.now }, set: { bridge.useModel($0) })) {
                Text("Mac + Anthropic").tag("claude")
                Text("OpenAI").tag("gpt")
            }
            .pickerStyle(.segmented).labelsHidden()
            .disabled(!m.gpt_ready && m.now == "claude")
            if !m.gpt_ready {
                Text(bridge.health?.panel?.needs.isEmpty == false ? "OpenAI needs notes, mail and cameras on, under What OpenAI can see."
                     : "OpenAI isn't set up on this Mac yet.")
                    .font(.caption).foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
    }

    @ViewBuilder private var month: some View {
        if let by = bridge.health?.provider_month_usd, !by.isEmpty {
            VStack(alignment: .leading, spacing: 6) {
                Head("This month", right: "Estimate")
                HStack(spacing: 18) {
                    ForEach([("openai", "OpenAI"), ("claude", "Anthropic")], id: \.0) { key, name in
                        if let v = by[key], let spent = v.first ?? nil { bar(name, spent, v.count > 1 ? v[1] ?? 0 : 0) }
                    }
                }
                .padding(.horizontal, 11).padding(.vertical, 10)
                .card()
            }
        }
    }

    private func bar(_ name: String, _ spent: Double, _ limit: Double) -> some View {
        VStack(spacing: 5) {
            HStack {
                Text(name)
                Spacer(minLength: 4)
                Text(limit > 0 ? String(format: "$%.2f of $%g", spent, limit) : String(format: "$%.2f", spent))
                    .foregroundStyle(.secondary)
            }
            .font(.caption).lineLimit(1)
            if limit > 0 {
                ProgressView(value: min(spent, limit), total: limit)
                    .tint(spent >= limit ? .orange : .accentColor).labelsHidden()
                    .accessibilityHidden(true)
            }
        }
        .frame(maxWidth: .infinity)
    }

    private var features: some View {
        let s = bridge.switches
        let f = bridge.health?.features
        return VStack(alignment: .leading, spacing: 6) {
            Head("Features")
            VStack(spacing: 0) {
                if s?.cameras_set ?? false {
                    Row(icon: "video.fill", color: Badge.pink, title: "Camera alerts", sub: cameraSub(f)) {
                        if let c = f?.cameras {
                            Button(c.paused_min > 0 ? "Resume" : "Pause 1 h") {
                                bridge.pauseCameras(minutes: c.paused_min > 0 ? 0 : 60)
                            }.controlSize(.small)
                        }
                        Switch("Camera alerts", s?.cameras ?? false, "cameras")
                    }
                    Divider()
                }
                Row(icon: "envelope.fill", color: Badge.blue, title: "Mail and to-dos", sub: "Drafts mail, never sends it") {
                    Switch("Mail and to-dos", s?.watch ?? true, "watch")
                }
                Divider()
                if let n = bridge.health?.panel?.notes {
                    notes(n)
                    Divider()
                }
                Row(icon: "music.note", color: Badge.orange, title: "Music",
                    sub: f?.sonos.map { $0.rooms > 0 ? "\($0.rooms) Sonos room\($0.rooms == 1 ? "" : "s")" : "Looking for Sonos" } ?? "Off") {
                    Switch("Music", s?.sonos ?? true, "sonos")
                }
                Divider()
                Row(icon: "magnifyingglass", color: Badge.violet, title: "Mac jobs", sub: "Notes, calendar and web search") {
                    Switch("Mac jobs", s?.long_jobs ?? true, "long_jobs")
                }
                if s?.away_set ?? false {
                    Divider()
                    Row(icon: "globe", color: Badge.teal, title: "Away access", sub: "Reach Puffs off home Wi‑Fi") {
                        Switch("Away access", s?.away ?? true, "away")
                    }
                }
            }
            .card()
            .disabled(s == nil)
        }
    }

    private func notes(_ n: Bridge.Panel.Notes) -> some View {
        let trying = Date().timeIntervalSince(bridge.retriedNotes) < 60
        return Row(icon: "waveform", color: Badge.gray, title: "Voice notes",
                   sub: n.failed > 0 ? (trying ? "Trying again…" : "\(n.failed) couldn't be written up") : notesSub(n),
                   warn: n.failed > 0 && !trying) {
            if n.failed > 0 {
                Button("Try again") { bridge.retryNotes() }.controlSize(.small).disabled(trying)
            } else {
                Button("Open") { bridge.openNotes() }.controlSize(.small).disabled(n.folder == nil)
                    .help("The notes folder, in Finder")
            }
        }
    }

    private func notesSub(_ n: Bridge.Panel.Notes) -> String {
        let last = n.last > 0 ? "Last saved \(Bridge.when(n.last))" : "None yet"
        guard let w = n.waiting else { return last }
        return last + (w > 0 ? " · \(w) waiting" : n.last > 0 ? " · none waiting" : "")
    }

    private func cameraSub(_ f: Bridge.Features?) -> String {
        guard let c = f?.cameras else { return "Off" }
        if c.paused_min > 0 { return "Paused for \(c.paused_min) min" }
        if let t = bridge.health?.panel?.last_alert, t > 0 { return "Last alert \(Bridge.when(t))" }
        return c.count > 0 ? "\(c.count) cameras" : "On"   // 0: their names haven't come from Google yet
    }

    /// What it can see now, by the switches: "Notes, mail, calendar, cameras".
    private var seesLine: String {
        guard let s = bridge.switches else { return "" }
        guard s.voice_personal == true else { return s.live_voice == true ? "Only what you say on a call" : "Nothing of yours" }
        return ["Notes", s.voice_private == true ? "mail, calendar" : nil, s.voice_cameras == true ? "cameras" : nil]
            .compactMap { $0 }.joined(separator: ", ")
    }

    private var footer: some View {
        HStack {
            Button("Open log") { bridge.openLog() }
            Spacer()
            Button("Open settings file") { bridge.openSettings() }
            Spacer()
            if bridge.voice == "loaded" {
                Button("Free voice memory") { bridge.freeVoiceMemory() }
                    .help("Unloads the spoken voice (Chatterbox) now, instead of after 10 idle minutes")
                Spacer()
            }
            Button("Quit") { NSApp.terminate(nil) }
                .help("Closes this app; the bridge keeps running and the app picks it up again at login")
        }
        .buttonStyle(.link).font(.caption)
    }
}

/// The page behind "What OpenAI can see". Each switch is a yes in config.json; the bridge reads them as it starts.
struct SeesPage: View {
    @EnvironmentObject var bridge: Bridge
    let back: () -> Void

    var body: some View {
        let s = bridge.switches
        let personal = s?.voice_personal ?? false
        // pictures go only while Puffs runs on OpenAI, and that needs the three above them
        let all = personal && s?.voice_private == true && s?.voice_cameras == true
        HStack(spacing: 8) {
            Button(action: back) { Image(systemName: "chevron.left").fontWeight(.semibold).padding(4) }
                .buttonStyle(.borderless).accessibilityLabel("Back")
            Text("What OpenAI can see").font(.headline)
        }
        if let err = bridge.lastError {
            Text(err).font(.caption).foregroundStyle(.red)
        }
        RestartNote()
        Row(icon: "mic.fill", color: Badge.green, title: "Live voice", sub: "Your sound goes to OpenAI during a call") {
            Switch("Live voice", s?.live_voice ?? false, "live_voice")
        }
        .card()
        VStack(alignment: .leading, spacing: 6) {
            Head("During calls and when OpenAI answers")
            VStack(spacing: 0) {
                Row(icon: "note.text", color: Badge.gray, title: "Notes, lists and recent talk", sub: "Needed for the ones below") {
                    Switch("Notes, lists and recent talk", personal, "voice_personal")
                }
                Divider()
                Row(icon: "envelope.fill", color: Badge.blue, title: "Mail and calendar", sub: "Only what a question needs") {
                    Switch("Mail and calendar", personal && s?.voice_private ?? false, "voice_private").disabled(!personal)
                }
                Divider()
                Row(icon: "video.fill", color: Badge.pink, title: "What the cameras saw", sub: "In words, names included") {
                    Switch("What the cameras saw", personal && s?.voice_cameras ?? false, "voice_cameras").disabled(!personal)
                }
                Divider()
                Row(icon: "photo.fill", color: Badge.orange, title: "Camera pictures", sub: "Used to describe camera alerts") {
                    Switch("Camera pictures", all && s?.gpt_pictures ?? false, "gpt_pictures").disabled(!all)
                }
            }
            .card()
        }
        Text("“Runs on OpenAI” needs notes, mail and cameras on. With one of them off, Puffs runs on Mac + Anthropic. "
             + "OpenAI can keep what it's sent for up to 30 days. Changes take effect after a restart, about 15 seconds.")
            .font(.caption).foregroundStyle(.secondary)
            .fixedSize(horizontal: false, vertical: true)
    }
}

/// Switches changed but not in effect yet.
private struct RestartNote: View {
    @EnvironmentObject var bridge: Bridge

    var body: some View {
        let changes = bridge.pendingChanges
        if !changes.isEmpty {
            HStack {
                Text((changes.count > 2 ? "\(changes.count) changes" : changes.joined(separator: ", "))
                     + ". Takes effect after a restart (about 15 s).")
                    .font(.caption).fixedSize(horizontal: false, vertical: true)
                Spacer()
                Button("Restart now") { bridge.restart() }
                    .buttonStyle(.borderedProminent).controlSize(.small).disabled(bridge.busy)
            }
            .padding(.horizontal, 10).padding(.vertical, 8)
            .amber()
        }
    }
}

private struct Head: View {
    let title: String, right: String
    init(_ title: String, right: String = "") { self.title = title; self.right = right }

    var body: some View {
        HStack {
            Text(title).fontWeight(.semibold)
            Spacer()
            Text(right)
        }
        .font(.caption).foregroundStyle(.secondary).padding(.horizontal, 2)
    }
}

private struct Row<Right: View>: View {
    let icon: String, color: Color, title: String, sub: String
    var warn = false
    @ViewBuilder let right: () -> Right

    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: icon).font(.system(size: 13, weight: .medium)).foregroundStyle(.white)
                .frame(width: 26, height: 26)
                .background(RoundedRectangle(cornerRadius: 7).fill(color))
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 1) {
                Text(title)
                if !sub.isEmpty { Text(sub).font(.caption).foregroundStyle(warn ? Color.orange : Color.secondary) }
            }
            .lineLimit(1)
            Spacer(minLength: 4)
            right()
        }
        .padding(.horizontal, 10).padding(.vertical, 8)
    }
}

private struct Switch: View {
    @EnvironmentObject var bridge: Bridge
    let name: String, on: Bool, key: String
    init(_ name: String, _ on: Bool, _ key: String) { self.name = name; self.on = on; self.key = key }

    var body: some View {
        Toggle(name, isOn: Binding(get: { on }, set: { bridge.set(key, $0) }))
            .toggleStyle(.switch).labelsHidden().controlSize(.small)
    }
}

private enum Badge {
    static let pink = Color(red: 0.84, green: 0.15, blue: 0.49), blue = Color(red: 0.12, green: 0.48, blue: 0.88)
    static let gray = Color(red: 0.29, green: 0.29, blue: 0.32), orange = Color(red: 0.76, green: 0.35, blue: 0)
    static let violet = Color(red: 0.36, green: 0.36, blue: 0.84), teal = Color(red: 0.06, green: 0.5, blue: 0.53)
    static let green = Color(red: 0.11, green: 0.49, blue: 0.23)
}

private extension View {
    func card() -> some View {
        background(RoundedRectangle(cornerRadius: 10).fill(Color(nsColor: .controlBackgroundColor)))
            .overlay(RoundedRectangle(cornerRadius: 10).strokeBorder(Color(nsColor: .separatorColor)))
    }
    func amber() -> some View {
        background(RoundedRectangle(cornerRadius: 10).fill(Color.orange.opacity(0.14)))
            .overlay(RoundedRectangle(cornerRadius: 10).strokeBorder(Color.orange.opacity(0.35)))
    }
}
