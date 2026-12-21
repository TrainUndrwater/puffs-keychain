import AppKit
import SwiftUI

/// The menu bar panel (mockup mac-app-mockup-v1.png, OK'd 18 Dec 6:45 AM).
struct PanelView: View {
    @EnvironmentObject var bridge: Bridge
    @EnvironmentObject var link: KeychainLink

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            header
            if let line = bridge.keychainLine {
                Text(line).font(.caption).foregroundStyle(.secondary)
            }
            Text(link.line + (link.sent > 0 ? " · \(link.sent) nudges sent" : ""))
                .font(.caption).foregroundStyle(.secondary)
            if bridge.needsRestart { restartNote }
            buttons
            if let err = bridge.lastError {
                Text(err).font(.caption).foregroundStyle(.red)
            }
            if let m = bridge.health?.model, m.now != "other" {
                section("Runs on")
                model(m)
            }
            section("Features")
            features
            section("Voice")
            voice
            footer
        }
        .padding(14)
        .frame(width: 360)
        .task { await bridge.refreshSwitches() }   // config.json may have been edited by hand
    }

    private var header: some View {
        HStack(spacing: 10) {
            Text("🐾").font(.title2)
                .frame(width: 36, height: 36)
                .background(Circle().fill(Color(red: 1, green: 0.84, blue: 0.65)))
            VStack(alignment: .leading, spacing: 2) {
                Text("Puffs bridge").font(.headline)
                HStack(spacing: 5) {
                    Image(nsImage: Dot.image(bridge.dotColor))
                    Text(bridge.statusLine).font(.caption).foregroundStyle(.secondary)
                }
            }
        }
    }

    private var restartNote: some View {
        HStack {
            Text(bridge.pendingChanges.joined(separator: ", ") + ". Takes effect on restart (~1 s).")
                .font(.caption)
            Spacer()
            Button("Restart now") { bridge.restart() }.buttonStyle(.borderedProminent).controlSize(.small)
        }
        .padding(8)
        .background(RoundedRectangle(cornerRadius: 8).fill(Color.yellow.opacity(0.18)))
    }

    private var buttons: some View {
        HStack {
            if bridge.state == .stopped {
                Button { bridge.start() } label: { Text("Start").frame(maxWidth: .infinity) }
                    .buttonStyle(.borderedProminent)
            } else {
                Button { bridge.stop() } label: { Text("Stop").frame(maxWidth: .infinity) }
                Button { bridge.restart() } label: { Text("Restart").frame(maxWidth: .infinity) }
                    .buttonStyle(.borderedProminent)
            }
        }
        .disabled(bridge.busy)
    }

    private func model(_ m: Bridge.Model) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Picker("", selection: Binding(get: { m.now }, set: { bridge.useModel($0) })) {
                Text("Claude").tag("claude")
                Text("GPT").tag("gpt")
            }
            .pickerStyle(.segmented).labelsHidden()
            .disabled(!m.gpt_ready && m.now == "claude")
            Text(m.now == "gpt" ? "Camera pictures and recording summaries stay with Claude"
                 : m.gpt_ready ? "Talking, mail sorting, watches and Mac jobs" : "GPT isn't set up on this Mac yet")
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    private func section(_ title: String) -> some View {
        Text(title.uppercased()).font(.caption2.weight(.semibold)).foregroundStyle(.secondary)
            .padding(.top, 2)
    }

    @ViewBuilder private var features: some View {
        let s = bridge.switches
        let f = bridge.health?.features
        VStack(spacing: 0) {
            if s?.cameras_set ?? false {
                row("📷", "Camera alerts", cameraSub(f), on: s?.cameras ?? false, key: "cameras") {
                    if f?.cameras != nil {
                        Button((f?.cameras?.paused_min ?? 0) > 0 ? "Resume" : "Pause 1 h") {
                            bridge.pauseCameras(minutes: (f?.cameras?.paused_min ?? 0) > 0 ? 0 : 60)
                        }.controlSize(.small)
                    }
                }
                Divider()
            }
            row("✉️", "Watching mail & to‑do", "Drafts only, never sends", on: s?.watch ?? true, key: "watch") {}
            Divider()
            row("🔊", "Music (Sonos)", f?.sonos.map { "\($0.rooms) rooms" } ?? "", on: s?.sonos ?? true, key: "sonos") {}
            Divider()
            row("⚙️", "Mac jobs", "Notes, calendar, web search", on: s?.long_jobs ?? true, key: "long_jobs") {}
            if s?.away_set ?? false {
                Divider()
                row("🌍", "Away access", "Reach Puffs off home Wi‑Fi", on: s?.away ?? true, key: "away") {}
            }
        }
        .background(RoundedRectangle(cornerRadius: 9).fill(Color(nsColor: .controlBackgroundColor)))
        .disabled(s == nil)
    }

    private func cameraSub(_ f: Bridge.Features?) -> String {
        guard let c = f?.cameras else { return "Off" }
        if c.paused_min > 0 { return "Paused for \(c.paused_min) min" }
        return "\(c.count) cameras"
    }

    private func row<Extra: View>(_ icon: String, _ title: String, _ sub: String, on: Bool, key: String,
                                  @ViewBuilder extra: () -> Extra) -> some View {
        HStack(spacing: 10) {
            Text(icon).frame(width: 22)
            VStack(alignment: .leading, spacing: 1) {
                Text(title)
                if !sub.isEmpty { Text(sub).font(.caption).foregroundStyle(.secondary) }
            }
            Spacer()
            extra()
            Toggle("", isOn: Binding(get: { on }, set: { bridge.set(key, $0) }))
                .toggleStyle(.switch).labelsHidden().controlSize(.small)
        }
        .padding(.horizontal, 10).padding(.vertical, 7)
    }

    private var voice: some View {
        HStack(spacing: 10) {
            Text("🗣️").frame(width: 22)
            VStack(alignment: .leading, spacing: 1) {
                Text((bridge.switches?.tts ?? "").capitalized)
                Text("Chatterbox \(bridge.voice)").font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            if bridge.voice == "loaded" {
                Button("Free memory") { bridge.freeVoiceMemory() }.controlSize(.small)
            }
        }
        .padding(.horizontal, 10).padding(.vertical, 7)
        .background(RoundedRectangle(cornerRadius: 9).fill(Color(nsColor: .controlBackgroundColor)))
    }

    private var footer: some View {
        HStack {
            Button("Open log") { bridge.openLog() }
            Spacer()
            Button("Open settings file") { bridge.openSettings() }
            Spacer()
            Button("Quit") { NSApp.terminate(nil) }
                .help("Closes this app; the bridge keeps running and the app picks it up again at login")
        }
        .buttonStyle(.link).font(.caption)
    }
}
