import Foundation
import Vision
import CoreGraphics
// usage: scan file.pgm  -> prints each QR payload found
let d = try! Data(contentsOf: URL(fileURLWithPath: CommandLine.arguments[1]))
var i = 0; var fields: [Int] = []
while fields.count < 3 {
    while d[i] == 0x20 || d[i] == 0x0A { i += 1 }
    if d[i] == 0x50 { i += 2; continue }
    var n = 0; while d[i] >= 0x30 && d[i] <= 0x39 { n = n * 10 + Int(d[i] - 0x30); i += 1 }
    fields.append(n)
}
i += 1
let w = fields[0], h = fields[1], pad = 40, W = w + 2 * pad
var px = [UInt8](repeating: 255, count: W * W)
for y in 0..<h { for x in 0..<w { px[(y + pad) * W + x + pad] = d[i + y * w + x] } }
let ctx = CGContext(data: &px, width: W, height: W, bitsPerComponent: 8, bytesPerRow: W, space: CGColorSpaceCreateDeviceGray(), bitmapInfo: 0)!
let img = ctx.makeImage()!
let req = VNDetectBarcodesRequest()
req.symbologies = [.qr]
try! VNImageRequestHandler(cgImage: img).perform([req])
for r in req.results ?? [] { print(r.payloadStringValue ?? "<none>") }
