import CoreBluetooth
import Foundation

/// The Bluetooth half of the keychain's nudges (owner, 19 Dec 11:30 AM; docs/BLE.md).
///
/// On battery the keychain rests with Wi-Fi off and keeps one idle Bluetooth link to this app.
/// The bridge makes signed 20-byte nudges ("look now: a camera event / an alert / a build");
/// this app fetches them from GET /ble/next on 127.0.0.1 and writes them to the keychain, which
/// turns Wi-Fi on and fetches the real thing over its usual signed, sealed requests. This app
/// never holds the token and nothing secret crosses Bluetooth. macOS asks once to allow
/// Bluetooth for PuffsBar (NSBluetoothAlwaysUsageDescription, build.sh).
final class KeychainLink: NSObject, ObservableObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    // The same as firmware/main/ble.c (tests/host/test_ble.py checks they match).
    static let service = CBUUID(string: "A4FC14B0-E5C5-4D37-8030-EC4826FD6A6B")
    static let nudge = CBUUID(string: "913802D7-C8A7-4043-86CF-A67AA8028F54")

    /// Off until a build of Puffs has Bluetooth in it (config/ble.cfg; parked 20 Dec): before this, the app
    /// scanned for a Puffs that couldn't answer, all day (26 Dec). On, for a test build:
    /// `defaults write is.puffs.bar bluetoothNudges -bool true`, then open the app again.
    let on = UserDefaults.standard.bool(forKey: "bluetoothNudges")

    @Published private(set) var line = "Bluetooth: starting"
    @Published private(set) var sent = 0

    private var central: CBCentralManager!
    private var keychain: CBPeripheral?
    private var chr: CBCharacteristic?
    private var needHello = true
    private var polling = false
    private let port = 8765
    private let knownKey = "keychainPeripheral"

    override init() {
        super.init()
        guard on else { return }   // no CBCentralManager: no scan, and macOS isn't asked for Bluetooth
        central = CBCentralManager(delegate: self, queue: .main)   // every callback on the main queue
    }

    private func set(_ s: String) { line = "Bluetooth: " + s }

    // MARK: finding and keeping the keychain

    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        switch c.state {
        case .poweredOn: find()
        case .unauthorized: set("not allowed (System Settings > Privacy & Security > Bluetooth)")
        case .poweredOff: set("off on this Mac")
        default: set("not available")
        }
    }

    private func find() {
        if let s = UserDefaults.standard.string(forKey: knownKey), let id = UUID(uuidString: s),
           let p = central.retrievePeripherals(withIdentifiers: [id]).first {
            connect(p)   // a pending connect never times out: it completes when the keychain is in range
            return
        }
        set("looking for the keychain")
        central.scanForPeripherals(withServices: [Self.service])
    }

    private func connect(_ p: CBPeripheral) {
        keychain = p
        p.delegate = self
        set("waiting for the keychain (it links on battery)")
        central.connect(p)
    }

    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral,
                        advertisementData: [String: Any], rssi: NSNumber) {
        c.stopScan()
        UserDefaults.standard.set(p.identifier.uuidString, forKey: knownKey)
        connect(p)
    }

    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        set("connecting")
        p.discoverServices([Self.service])
    }

    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        retry(p)
    }

    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        retry(p)
    }

    private func retry(_ p: CBPeripheral) {
        chr = nil
        needHello = true
        // The keychain turns Bluetooth off on the charger; it comes back when unplugged.
        set("waiting for the keychain (it links on battery)")
        central.connect(p)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == Self.service }) else {
            // the address changed hands (another device): look again
            UserDefaults.standard.removeObject(forKey: knownKey)
            central.cancelPeripheralConnection(p)
            keychain = nil
            central.scanForPeripherals(withServices: [Self.service])
            return
        }
        p.discoverCharacteristics([Self.nudge], for: s)
    }

    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        guard let c = s.characteristics?.first(where: { $0.uuid == Self.nudge }) else { return }
        chr = c
        needHello = true
        set("linked")
        poll()
    }

    // MARK: carrying nudges

    private struct Next: Decodable { let frames: [String] }

    /// One long poll at a time while linked: the bridge answers when something is waiting
    /// (or with a hello every 5 minutes, or with nothing after 25 s).
    private func poll() {
        guard !polling, chr != nil else { return }
        polling = true
        let hello = needHello
        var req = URLRequest(url: URL(string: "http://127.0.0.1:\(port)/ble/next?wait=25&hello=\(hello ? 1 : 0)")!)
        req.timeoutInterval = 40
        URLSession.shared.dataTask(with: req) { [weak self] data, resp, _ in
            DispatchQueue.main.async {
                guard let self else { return }
                self.polling = false
                let ok = (resp as? HTTPURLResponse)?.statusCode == 200
                let frames = ok ? ((try? JSONDecoder().decode(Next.self, from: data ?? Data()))?.frames ?? []) : []
                if ok { if hello { self.needHello = false } }
                for hex in frames { self.write(hex) }
                // bridge down or restarting: try again shortly (the keychain falls back to Wi-Fi
                // checks on its own once hellos stop)
                DispatchQueue.main.asyncAfter(deadline: .now() + (ok ? 0 : 5)) { self.poll() }
            }
        }.resume()
    }

    private func write(_ hex: String) {
        guard let p = keychain, let c = chr, let data = Data(hexString: hex), data.count == 20 else { return }
        // without response when the radio has room; the keychain's queue is one slot either way
        let type: CBCharacteristicWriteType = p.canSendWriteWithoutResponse ? .withoutResponse : .withResponse
        p.writeValue(data, for: c, type: type)
        sent += 1
    }
}

extension Data {
    init?(hexString s: String) {
        guard s.count % 2 == 0 else { return nil }
        var out = Data(capacity: s.count / 2)
        var i = s.startIndex
        while i < s.endIndex {
            let j = s.index(i, offsetBy: 2)
            guard let b = UInt8(s[i..<j], radix: 16) else { return nil }
            out.append(b)
            i = j
        }
        self = out
    }
}
