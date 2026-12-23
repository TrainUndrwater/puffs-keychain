// Puffs Maps: the place card's map (owner, 22 Dec 1:12 PM "Build a maps card", 1:16 PM "Apple Maps with drive time",
// 1:17 PM "just build the Mac version with a card fallback"). A tiny background app (maps/build.sh, the Mac's own swiftc:
// no package, no key, no download), started like Puffs Contacts: the bridge asks the launcher, which runs
//
//   open -g -n -a "Puffs Maps.app" --stdout <temp>/puffs-map-XXXX.txt --args '<ask JSON>'
//
// (it has to run outside the bridge's sandbox: there MapKit finds places but can't load the map's tiles). The ask:
//   {"name": "...", "address": "...", "lat": 47.62, "lon": -122.35, "home": "...", "out": "<temp>/puffs-map-XXXX",
//    "sizes": [[368, 151, 2, 736], [464, 464, 1, 464]], "dark": false}
// A size is [width, height, scale, canvas]: a map width x height points, drawn at scale px a point, in the middle of a
// canvas x canvas black square (the keychain's JPEG decoder takes squares a multiple of 8: the card's 366 x 150 strip
// comes as 736 x 302 in a 736 square and is box-filtered about 2:1 as it decodes, so it is sharp; the black costs little).
// The full screen is 464 x 464 at 1x. Map i is written to "<out>-i.jpg".
//
// Its answer, on stdout: one JSON line {"ok": true, "name", "address", "category", "lat", "lon", "drive_min",
// "home_lat", "home_lon", "maps": [paths, "" for one that failed]} or {"ok": false, "why": "..."}, then "#end".
// Apple's MapKit does the work: MKLocalSearch (CLGeocoder for a bare address) finds the place, MKMapSnapshotter draws
// the map and we draw the pin and the "Apple Maps" credit on it, MKDirections (.automobile) gives the drive time from
// "home" (geocoded here; the bridge keeps the coordinates and passes home_lat/home_lon after the first time). No
// Location Services: nothing asks where the Mac is. The home address and its coordinates are never logged.
import AppKit
import CoreLocation
import Foundation
import MapKit

struct Ask: Decodable {
    var name: String?
    var address: String?
    var lat: Double?
    var lon: Double?
    var home: String?
    var home_lat: Double?
    var home_lon: Double?
    var out: String
    var sizes: [[Double]]
    var dark: Bool?
    var span_m: Double?
}

func say(_ obj: [String: Any]) {
    let data = (try? JSONSerialization.data(withJSONObject: obj, options: [])) ?? Data("{\"ok\":false}".utf8)
    FileHandle.standardOutput.write(data)
    FileHandle.standardOutput.write(Data("\n".utf8))
}

func finish(_ obj: [String: Any]) -> Never {
    say(obj)
    FileHandle.standardOutput.write(Data("#end\n".utf8))
    exit(0)
}

// one async MapKit call at a time, on the main run loop (a command-line tool has no app around it)
func wait<T>(_ seconds: Double, _ start: (@escaping (T?) -> Void) -> Void) -> T? {
    var result: T?
    var done = false
    start { r in result = r; done = true }
    let until = Date().addingTimeInterval(seconds)
    while !done && Date() < until {
        RunLoop.main.run(mode: .default, before: Date().addingTimeInterval(0.05))
    }
    return result
}

func geocode(_ text: String) -> CLLocationCoordinate2D? {
    let p: CLPlacemark? = wait(10) { done in
        CLGeocoder().geocodeAddressString(text) { marks, _ in done(marks?.first) }
    }
    return p?.location?.coordinate
}

func search(_ text: String, near: CLLocationCoordinate2D?) -> MKMapItem? {
    let r = MKLocalSearch.Request()
    r.naturalLanguageQuery = text
    if let c = near { r.region = MKCoordinateRegion(center: c, latitudinalMeters: 20000, longitudinalMeters: 20000) }
    return wait(10) { done in
        MKLocalSearch(request: r).start { resp, _ in done(resp?.mapItems.first) }
    }
}

func category(_ item: MKMapItem) -> String {
    guard let c = item.pointOfInterestCategory else { return "" }
    // "MKPOICategoryBakery" -> "Bakery"; "MKPOICategoryNationalPark" -> "National Park"
    var s = c.rawValue.replacingOccurrences(of: "MKPOICategory", with: "")
    s = s.replacingOccurrences(of: "([a-z])([A-Z])", with: "$1 $2", options: .regularExpression)
    return s
}

func oneLine(_ p: MKPlacemark) -> String {
    var parts: [String] = []
    let street = [p.subThoroughfare, p.thoroughfare].compactMap { $0 }.joined(separator: " ")
    if !street.isEmpty { parts.append(street) }
    if let city = p.locality { parts.append(city) }
    if parts.isEmpty, let t = p.title { parts.append(t) }
    return parts.joined(separator: ", ")
}

func driveMinutes(from: CLLocationCoordinate2D, to: CLLocationCoordinate2D) -> Int? {
    let r = MKDirections.Request()
    r.source = MKMapItem(placemark: MKPlacemark(coordinate: from))
    r.destination = MKMapItem(placemark: MKPlacemark(coordinate: to))
    r.transportType = .automobile
    let t: Double? = wait(10) { done in
        MKDirections(request: r).calculateETA { resp, _ in done(resp?.expectedTravelTime) }
    }
    guard let s = t else { return nil }
    return max(1, Int((s / 60).rounded()))
}

// the pin, drawn by us so it is the same on every macOS: a red drop with a white dot, its tip on the place
func drawPin(at p: CGPoint, scale: CGFloat) {
    let r = 11 * scale
    let tip = CGPoint(x: p.x, y: p.y)
    let c = CGPoint(x: p.x, y: p.y + r * 1.9)   // AppKit: y up, the head above the tip
    let path = NSBezierPath()
    path.move(to: tip)
    path.curve(to: CGPoint(x: c.x - r, y: c.y), controlPoint1: CGPoint(x: tip.x - r * 0.35, y: tip.y + r * 0.6),
               controlPoint2: CGPoint(x: c.x - r, y: c.y - r * 0.6))
    path.appendArc(withCenter: c, radius: r, startAngle: 180, endAngle: 0, clockwise: true)
    path.curve(to: tip, controlPoint1: CGPoint(x: c.x + r, y: c.y - r * 0.6),
               controlPoint2: CGPoint(x: tip.x + r * 0.35, y: tip.y + r * 0.6))
    path.close()
    NSGraphicsContext.saveGraphicsState()
    let shadow = NSShadow()
    shadow.shadowColor = NSColor.black.withAlphaComponent(0.35)
    shadow.shadowBlurRadius = 3 * scale
    shadow.shadowOffset = NSSize(width: 0, height: -1 * scale)
    shadow.set()
    NSColor(srgbRed: 1.0, green: 0.231, blue: 0.188, alpha: 1).setFill()   // #FF3B30
    path.fill()
    NSGraphicsContext.restoreGraphicsState()
    NSColor.white.setStroke()
    path.lineWidth = 1.5 * scale
    path.stroke()
    NSColor.white.setFill()
    NSBezierPath(ovalIn: CGRect(x: c.x - r * 0.38, y: c.y - r * 0.38, width: r * 0.76, height: r * 0.76)).fill()
}

// "Apple Maps" small at the map's bottom-left (the attribution MapKit's snapshots leave to the app), white with a shadow
func credit(in r: CGRect, scale: CGFloat, bottom: Bool) {
    let shadow = NSShadow()
    shadow.shadowColor = NSColor.black.withAlphaComponent(0.6)
    shadow.shadowBlurRadius = 2 * scale
    let attrs: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: 9 * scale, weight: .semibold),
                                                .foregroundColor: NSColor.white, .shadow: shadow]
    let s = NSAttributedString(string: "\u{F8FF}Maps", attributes: attrs)
    let size = s.size()
    // the card: bottom-left; the round full screen: top middle, where the glass doesn't clip it
    let at = bottom ? CGPoint(x: r.minX + 6 * scale, y: r.minY + 4 * scale)
                    : CGPoint(x: r.midX - size.width / 2, y: r.maxY - size.height - 30 * scale)
    s.draw(at: at)
}

func snapshot(_ at: CLLocationCoordinate2D, w: Double, h: Double, scale: Double, canvas: Int, spanM: Double, dark: Bool,
              path: String) -> Bool {
    let o = MKMapSnapshotter.Options()
    o.region = MKCoordinateRegion(center: at, latitudinalMeters: spanM * h / max(w, h),
                                  longitudinalMeters: spanM * w / max(w, h))
    o.size = NSSize(width: w, height: h)
    o.appearance = NSAppearance(named: dark ? .darkAqua : .aqua)
    o.pointOfInterestFilter = .includingAll
    let shot: MKMapSnapshotter.Snapshot? = wait(15) { done in
        MKMapSnapshotter(options: o).start { s, _ in done(s) }
    }
    guard let s = shot else { return false }
    guard let rep = NSBitmapImageRep(bitmapDataPlanes: nil, pixelsWide: canvas, pixelsHigh: canvas, bitsPerSample: 8,
                                     samplesPerPixel: 4, hasAlpha: true, isPlanar: false, colorSpaceName: .deviceRGB,
                                     bytesPerRow: 0, bitsPerPixel: 0) else { return false }
    rep.size = NSSize(width: canvas, height: canvas)   // 1 point = 1 pixel here
    NSGraphicsContext.saveGraphicsState()
    NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
    NSColor.black.setFill()
    NSRect(x: 0, y: 0, width: canvas, height: canvas).fill()
    let mw = CGFloat(w * scale), mh = CGFloat(h * scale)
    let box = CGRect(x: (CGFloat(canvas) - mw) / 2, y: (CGFloat(canvas) - mh) / 2, width: mw, height: mh)
    s.image.draw(in: box)
    var p = s.point(for: at)                   // in the snapshot's points, y down
    p = CGPoint(x: box.minX + p.x * CGFloat(scale), y: box.maxY - p.y * CGFloat(scale))
    drawPin(at: p, scale: CGFloat(scale) * (w >= 400 ? 1.4 : 1.0))
    credit(in: box, scale: CGFloat(scale) * (w >= 400 ? 1.4 : 1.0), bottom: w != h)
    NSGraphicsContext.restoreGraphicsState()
    guard let jpg = rep.representation(using: .jpeg, properties: [.compressionFactor: 0.7]) else { return false }
    return (try? jpg.write(to: URL(fileURLWithPath: path))) != nil
}

guard CommandLine.arguments.count > 1, let data = CommandLine.arguments[1].data(using: .utf8),
      let ask = try? JSONDecoder().decode(Ask.self, from: data) else {
    finish(["ok": false, "why": "bad ask"])
}
_ = NSApplication.shared   // AppKit drawing outside an app

var home: CLLocationCoordinate2D?
if let la = ask.home_lat, let lo = ask.home_lon { home = CLLocationCoordinate2D(latitude: la, longitude: lo) }
else if let h = ask.home, !h.isEmpty { home = geocode(h) ?? search(h, near: nil)?.placemark.coordinate }

let name = (ask.name ?? "").trimmingCharacters(in: .whitespaces)
let address = (ask.address ?? "").trimmingCharacters(in: .whitespaces)
var at: CLLocationCoordinate2D?
var found: MKMapItem?
let query = [name, address].filter { !$0.isEmpty }.joined(separator: ", ")
if !query.isEmpty { found = search(query, near: home) }
if let f = found { at = f.placemark.coordinate }
if at == nil, !address.isEmpty { at = geocode(address) }
if at == nil, let la = ask.lat, let lo = ask.lon, abs(la) <= 90, abs(lo) <= 180, la != 0 || lo != 0 {
    at = CLLocationCoordinate2D(latitude: la, longitude: lo)   // the model's own coordinates: only when nothing was found
}
guard let place = at else { finish(["ok": false, "why": "not found"]) }

var out: [String: Any] = ["ok": true, "lat": place.latitude, "lon": place.longitude]
out["name"] = found?.name ?? name
out["address"] = found.map { oneLine($0.placemark) } ?? address
out["category"] = found.map(category) ?? ""
if let h = home {
    out["home_lat"] = h.latitude
    out["home_lon"] = h.longitude
    if let m = driveMinutes(from: h, to: place) { out["drive_min"] = m }
}
var maps: [String] = []
for (i, sz) in ask.sizes.enumerated() {
    guard sz.count == 4, sz[0] > 0, sz[1] > 0, sz[2] >= 1, sz[2] <= 3, sz[3] >= 8, sz[3] <= 1024,
          sz[0] * sz[2] <= sz[3], sz[1] * sz[2] <= sz[3] else { maps.append(""); continue }
    let path = ask.out + "-\(i).jpg"
    let span = ask.span_m ?? (sz[0] == sz[1] ? 900 : 700)
    let ok = snapshot(place, w: sz[0], h: sz[1], scale: sz[2], canvas: Int(sz[3]), spanM: span, dark: ask.dark ?? false,
                      path: path)
    maps.append(ok ? path : "")
}
out["maps"] = maps
finish(out)
