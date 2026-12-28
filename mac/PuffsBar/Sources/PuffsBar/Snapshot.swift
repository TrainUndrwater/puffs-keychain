import AppKit
import SwiftUI

/// PuffsBar --snapshot sample.json out.png [main|sees] [dark]: draws the panel from made-up data into a picture and
/// quits. Nothing is started, stopped or asked: it never touches the bridge or the app that is running (mac/snapshot.py).
enum Snapshot {
    struct Sample: Decodable { let health: Bridge.Health; let switches: Bridge.Switches; let updates: [String] }

    @MainActor static func runIfAsked() {
        let a = CommandLine.arguments
        guard a.count >= 4, a[1] == "--snapshot" else { return }
        do {
            let s = try JSONDecoder().decode(Sample.self, from: Data(contentsOf: URL(fileURLWithPath: a[2])))
            try draw(PanelView(showSees: a.contains("sees")), Bridge(sample: s), dark: a.contains("dark"), to: a[3])
            exit(0)
        } catch {
            FileHandle.standardError.write(Data("snapshot: \(error)\n".utf8))
            exit(1)
        }
    }

    @MainActor private static func draw(_ panel: PanelView, _ bridge: Bridge, dark: Bool, to path: String) throws {
        NSApplication.shared.setActivationPolicy(.prohibited)
        let view = NSHostingView(rootView: panel.environmentObject(bridge).environmentObject(KeychainLink())
            .background(Color(nsColor: .windowBackgroundColor)))
        let w = NSWindow(contentRect: NSRect(origin: .zero, size: view.fittingSize), styleMask: .borderless,
                         backing: .buffered, defer: false)
        w.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
        w.contentView = view
        RunLoop.main.run(until: Date().addingTimeInterval(0.5))   // the switches slide into place
        view.layoutSubtreeIfNeeded()
        guard let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: Int(view.bounds.width * 2),
                                         pixelsHigh: Int(view.bounds.height * 2), bitsPerSample: 8, samplesPerPixel: 4,
                                         hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB, bytesPerRow: 0,
                                         bitsPerPixel: 0) else { throw CocoaError(.fileWriteUnknown) }
        rep.size = view.bounds.size
        view.cacheDisplay(in: view.bounds, to: rep)
        guard let png = rep.representation(using: .png, properties: [:]) else { throw CocoaError(.fileWriteUnknown) }
        try png.write(to: URL(fileURLWithPath: path))
    }
}
