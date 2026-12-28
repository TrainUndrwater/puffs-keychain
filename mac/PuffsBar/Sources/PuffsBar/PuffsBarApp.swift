import AppKit
import SwiftUI

@main
struct PuffsBarApp: App {
    @StateObject private var bridge = Bridge()
    @StateObject private var link = KeychainLink()   // Bluetooth nudges, off unless switched on (docs/BLE.md)

    init() { Snapshot.runIfAsked() }   // --snapshot: a picture of the panel, and out (before any Bridge is made)

    var body: some Scene {
        MenuBarExtra {
            PanelView().environmentObject(bridge).environmentObject(link)
        } label: {
            HStack(spacing: 4) {
                Image(nsImage: Dot.image(bridge.dotColor))
                Text("Puffs")
            }
        }
        .menuBarExtraStyle(.window)
    }
}

/// A coloured dot for the menu bar. Not a template image, so macOS keeps its colour.
enum Dot {
    static func image(_ color: NSColor) -> NSImage {
        let img = NSImage(size: NSSize(width: 8, height: 8), flipped: false) { rect in
            color.setFill()
            NSBezierPath(ovalIn: rect).fill()
            return true
        }
        img.isTemplate = false
        return img
    }
}
