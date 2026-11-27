// YaSimsim for Mac (menu bar app, no Dock icon).
// - When RustDesk/AnyDesk is in front and connected to a PC running YaSimsim:
//     not paired yet -> asks once for the 6-digit pairing code shown in YaSimsim on that PC;
//     paired and the PC shows its lock screen -> Touch ID -> the PC unlocks.
// - Each PC gives this Mac its own token, kept in the macOS Keychain (service "YaSimsim").
import AppKit
import LocalAuthentication
import Security

let port = 47811
let remoteApps: Set<String> = ["com.carriez.rustdesk", "com.philandro.anydesk"]
let home = FileManager.default.homeDirectoryForCurrentUser
let supportDir = home.appendingPathComponent("Library/Application Support/YaSimsim")
let pcsURL = supportDir.appendingPathComponent("pcs.json")

func log(_ s: String) {
    let url = home.appendingPathComponent("Library/Logs/YaSimsim.log")
    let line = "\(ISO8601DateFormatter().string(from: Date())) \(s)\n"
    if let h = try? FileHandle(forWritingTo: url) { h.seekToEndOfFile(); h.write(line.data(using: .utf8)!); h.closeFile() }
    else { try? line.write(to: url, atomically: true, encoding: .utf8) }
}

// ---------------------------------------------------------------- texts
let lang: String = { let l = Locale.preferredLanguages.first?.prefix(2) ?? "en"; return l == "ar" ? "ar" : (l == "fr" ? "fr" : "en") }()
func L(_ ar: String, _ fr: String, _ en: String) -> String { lang == "ar" ? ar : (lang == "fr" ? fr : en) }

// ---------------------------------------------------------------- storage
struct PC: Codable { var id: String; var name: String; var hosts: [String] }
func loadPCs() -> [PC] { (try? JSONDecoder().decode([PC].self, from: Data(contentsOf: pcsURL))) ?? [] }
func savePCs(_ p: [PC]) {
    try? FileManager.default.createDirectory(at: supportDir, withIntermediateDirectories: true)
    if let d = try? JSONEncoder().encode(p) { try? d.write(to: pcsURL) }
}
func keychainSet(_ account: String, _ token: String) {
    let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: "YaSimsim", kSecAttrAccount as String: account]
    SecItemDelete(q as CFDictionary)
    var add = q; add[kSecValueData as String] = token.data(using: .utf8)!
    add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
    SecItemAdd(add as CFDictionary, nil)
}
func keychainGet(_ account: String) -> String? {
    let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: "YaSimsim", kSecAttrAccount as String: account,
                            kSecReturnData as String: true, kSecMatchLimit as String: kSecMatchLimitOne]
    var out: CFTypeRef?
    guard SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess, let d = out as? Data else { return nil }
    return String(data: d, encoding: .utf8)
}
func keychainDelete(_ account: String) {
    SecItemDelete([kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: "YaSimsim", kSecAttrAccount as String: account] as CFDictionary)
}

// ---------------------------------------------------------------- network
func http(_ host: String, _ path: String, method: String = "GET", headers: [String: String] = [:], timeout: TimeInterval) -> (Int?, String) {
    guard let url = URL(string: "http://\(host):\(port)\(path)") else { return (nil, "bad url") }
    var req = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: timeout)
    req.httpMethod = method
    headers.forEach { req.setValue($0.value, forHTTPHeaderField: $0.key) }
    let sem = DispatchSemaphore(value: 0); var out: (Int?, String) = (nil, "timeout")
    URLSession.shared.dataTask(with: req) { d, r, e in
        if let r = r as? HTTPURLResponse { out = (r.statusCode, d.flatMap { String(data: $0, encoding: .utf8) } ?? "") }
        else if let e = e { out = (nil, e.localizedDescription) }
        sem.signal()
    }.resume()
    _ = sem.wait(timeout: .now() + timeout + 1)
    return out
}
func shell(_ path: String, _ args: [String]) -> String {
    let p = Process(); p.executableURL = URL(fileURLWithPath: path); p.arguments = args
    let pipe = Pipe(); p.standardOutput = pipe; p.standardError = FileHandle.nullDevice
    do { try p.run() } catch { return "" }
    let d = pipe.fileHandleForReading.readDataToEndOfFile(); p.waitUntilExit()
    return String(data: d, encoding: .utf8) ?? ""
}
/// IPv4 peers of the remote-control app's established TCP connections
func remotePeers(_ app: NSRunningApplication) -> [String] {
    let pids = NSRunningApplication.runningApplications(withBundleIdentifier: app.bundleIdentifier ?? "").map { String($0.processIdentifier) }.joined(separator: ",")
    if pids.isEmpty { return [] }
    let out = shell("/usr/sbin/lsof", ["-nP", "-a", "-p", pids, "-iTCP", "-sTCP:ESTABLISHED"])
    var ips: [String] = []
    for line in out.split(separator: "\n") {
        guard let r = line.range(of: #"->([0-9.]+):"#, options: .regularExpression) else { continue }
        let ip = String(line[r].dropFirst(2).dropLast()); if !ips.contains(ip) { ips.append(ip) }
    }
    return ips
}

// ---------------------------------------------------------------- app
final class App: NSObject, NSApplicationDelegate {
    let q = DispatchQueue(label: "yasimsim")
    var status: NSStatusItem!
    var timer: DispatchSourceTimer?
    var front: NSRunningApplication?
    var busy = false
    var prompted: Set<String> = []          // PCs already asked during this lock episode
    var declined: Set<String> = []          // hosts whose pairing the user cancelled (until relaunch)
    var probed: [String: String] = [:]      // host -> YaSimsim PC name ("" = not YaSimsim)

    func applicationDidFinishLaunching(_ n: Notification) {
        log("YaSimsim for Mac started")
        status = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        if let b = status.button {
            b.image = NSImage(systemSymbolName: "lock.open.fill", accessibilityDescription: "YaSimsim")
            b.image?.isTemplate = true
        }
        rebuildMenu()
        NSWorkspace.shared.notificationCenter.addObserver(self, selector: #selector(activated(_:)), name: NSWorkspace.didActivateApplicationNotification, object: nil)
        if let a = NSWorkspace.shared.frontmostApplication, remoteApps.contains(a.bundleIdentifier ?? "") { setFront(a) }
    }

    func rebuildMenu() {
        let m = NSMenu()
        m.addItem(withTitle: "YaSimsim", action: nil, keyEquivalent: "").isEnabled = false
        let pcs = loadPCs()
        if pcs.isEmpty {
            m.addItem(withTitle: L("لا يوجد حاسوب مرتبط بعد", "Aucun PC associé", "No paired PC yet"), action: nil, keyEquivalent: "").isEnabled = false
        }
        for pc in pcs {
            let it = NSMenuItem(title: "\(pc.name)  ·  " + L("فك الارتباط", "Dissocier", "Unpair"), action: #selector(unpair(_:)), keyEquivalent: "")
            it.target = self; it.representedObject = pc.id; m.addItem(it)
        }
        m.addItem(.separator())
        let pair = NSMenuItem(title: L("ربط حاسوب بعنوانه…", "Associer un PC par son adresse…", "Pair a PC by address…"), action: #selector(manualPair), keyEquivalent: "")
        pair.target = self; m.addItem(pair)
        m.addItem(.separator())
        let quit = NSMenuItem(title: L("إنهاء YaSimsim", "Quitter YaSimsim", "Quit YaSimsim"), action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        m.addItem(quit)
        status.menu = m
    }

    @objc func unpair(_ sender: NSMenuItem) {
        guard let id = sender.representedObject as? String else { return }
        keychainDelete(id); savePCs(loadPCs().filter { $0.id != id }); rebuildMenu(); log("unpaired \(id)")
    }

    @objc func manualPair() {
        let a = NSAlert(); a.messageText = L("ربط حاسوب", "Associer un PC", "Pair a PC")
        a.informativeText = L("اكتب عنوان الحاسوب (مثلاً 192.168.1.20 أو desktop.local).", "Adresse du PC (ex. 192.168.1.20 ou desktop.local).", "PC address (e.g. 192.168.1.20 or desktop.local).")
        let f = NSTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24)); a.accessoryView = f
        a.addButton(withTitle: "OK"); a.addButton(withTitle: L("إلغاء", "Annuler", "Cancel"))
        NSApp.activate(ignoringOtherApps: true)
        guard a.runModal() == .alertFirstButtonReturn else { return }
        let host = f.stringValue.trimmingCharacters(in: .whitespaces)
        q.async {
            let (c, b) = http(host, "/ping", timeout: 3)
            guard c == 200, b.hasPrefix("WatchUnlock OK") else {
                DispatchQueue.main.async { self.info(L("لم يُعثر على YaSimsim في هذا العنوان.", "YaSimsim introuvable à cette adresse.", "YaSimsim not found at this address.")) }; return
            }
            let name = String(b.dropFirst("WatchUnlock OK".count)).trimmingCharacters(in: .whitespaces)
            DispatchQueue.main.async { self.askCode(host: host, name: name.isEmpty ? host : name) }
        }
    }

    func info(_ s: String) { let a = NSAlert(); a.messageText = "YaSimsim"; a.informativeText = s; NSApp.activate(ignoringOtherApps: true); a.runModal() }

    // returns true when paired
    @discardableResult func askCode(host: String, name: String) -> Bool {
        let a = NSAlert()
        a.messageText = L("وُجد YaSimsim على \(name)", "YaSimsim trouvé sur \(name)", "YaSimsim found on \(name)")
        a.informativeText = L("على ذلك الحاسوب افتح YaSimsim ← «ربط جهاز جديد» ← «اعرض رمز الربط»، ثم اكتب الرمز هنا.",
                              "Sur ce PC, ouvrez YaSimsim → « Associer un appareil » → « Afficher le code », puis tapez le code ici.",
                              "On that PC open YaSimsim → “Pair a device” → “Show the code”, then type the code here.")
        let f = NSTextField(frame: NSRect(x: 0, y: 0, width: 160, height: 28)); f.font = .monospacedDigitSystemFont(ofSize: 18, weight: .semibold)
        f.placeholderString = "000 000"; a.accessoryView = f
        a.addButton(withTitle: L("ربط", "Associer", "Pair")); a.addButton(withTitle: L("ليس الآن", "Pas maintenant", "Not now"))
        NSApp.activate(ignoringOtherApps: true)
        a.window.initialFirstResponder = f
        guard a.runModal() == .alertFirstButtonReturn else { declined.insert(host); return false }
        let code = f.stringValue.filter(\.isNumber)
        let devName = Host.current().localizedName ?? "Mac"
        let (c, b) = http(host, "/pair", method: "POST", headers: ["X-Pair-Code": code, "X-Device-Name": devName, "X-Device-Kind": "mac"], timeout: 5)
        guard c == 200, let d = b.data(using: .utf8), let j = try? JSONSerialization.jsonObject(with: d) as? [String: String],
              let token = j["token"], let id = j["id"] else {
            info(c == 429 ? L("محاولات خاطئة كثيرة: انتظر 10 دقائق.", "Trop d’essais : attendez 10 minutes.", "Too many attempts: wait 10 minutes.")
                          : L("الرمز غير صحيح أو انتهت صلاحيته.", "Code incorrect ou expiré.", "Wrong or expired code."))
            return false
        }
        keychainSet(id, token)
        var pcs = loadPCs().filter { $0.id != id }
        pcs.append(PC(id: id, name: j["name"] ?? name, hosts: [host] + [j["mdns"]].compactMap { $0 }.filter { $0 != host }))
        savePCs(pcs); rebuildMenu(); log("paired with \(j["name"] ?? name) @ \(host)")
        info(L("تم الربط. عندما ترى \(j["name"] ?? name) مقفلاً في RustDesk سيطلب الماك بصمتك ويفتحه.",
               "Associé. Quand \(j["name"] ?? name) sera verrouillé dans RustDesk, le Mac demandera votre empreinte et le déverrouillera.",
               "Paired. When \(j["name"] ?? name) is locked in RustDesk, the Mac will ask for your fingerprint and unlock it."))
        return true
    }

    @objc func activated(_ n: Notification) {
        let app = n.userInfo?[NSWorkspace.applicationUserInfoKey] as? NSRunningApplication
        let id = app?.bundleIdentifier ?? ""
        if id == Bundle.main.bundleIdentifier || id.hasPrefix("com.apple.LocalAuthentication") || id.hasPrefix("com.apple.coreauth") { return }
        setFront(remoteApps.contains(id) ? app : nil)
    }

    func setFront(_ app: NSRunningApplication?) {
        q.async {
            let was = self.front != nil; self.front = app
            if app != nil && !was {
                self.prompted.removeAll()
                let t = DispatchSource.makeTimerSource(queue: self.q)
                t.schedule(deadline: .now() + 0.3, repeating: 2.0)
                t.setEventHandler { [weak self] in self?.tick() }
                t.resume(); self.timer = t
            } else if app == nil && was { self.timer?.cancel(); self.timer = nil }
        }
    }

    func tick() {
        guard let app = front, !busy else { return }
        let peers = remotePeers(app)
        var pcs = loadPCs()
        // 1) a paired PC in this session?
        if let pc = pcs.first(where: { p in p.hosts.contains(where: peers.contains) }), let token = keychainGet(pc.id) {
            let host = pc.hosts.first(where: peers.contains) ?? pc.hosts[0]
            let (c, b) = http(host, "/status", headers: ["X-Token": token], timeout: 2)
            if c == 403 { log("\(pc.name): token refused (disabled or removed on the PC)"); return }
            guard c == 200 else { return }
            if b == "unlocked" { prompted.remove(pc.id); return }
            if b == "locked" && !prompted.contains(pc.id) {
                prompted.insert(pc.id); busy = true
                DispatchQueue.main.async { self.touchID(pc: pc, host: host, token: token) }
            }
            return
        }
        // 2) an unpaired PC running YaSimsim -> ask for the pairing code once
        for ip in peers where !declined.contains(ip) {
            if probed[ip] == nil {
                let (c, b) = http(ip, "/ping", timeout: 1.5)
                probed[ip] = (c == 200 && b.hasPrefix("WatchUnlock OK")) ? String(b.dropFirst("WatchUnlock OK".count)).trimmingCharacters(in: .whitespaces) : ""
            }
            guard let name = probed[ip], !name.isEmpty else { continue }
            if pcs.contains(where: { $0.hosts.contains(ip) }) { continue }
            busy = true
            DispatchQueue.main.async { self.askCode(host: ip, name: name); self.q.async { self.busy = false } }
            pcs = loadPCs(); return
        }
    }

    func touchID(pc: PC, host: String, token: String) {
        let ctx = LAContext(); ctx.localizedFallbackTitle = ""
        var err: NSError?
        guard ctx.canEvaluatePolicy(.deviceOwnerAuthenticationWithBiometrics, error: &err) else {
            log("Touch ID unavailable: \(err?.localizedDescription ?? "")"); q.async { self.busy = false }; return
        }
        NSApp.activate(ignoringOtherApps: true)
        ctx.evaluatePolicy(.deviceOwnerAuthenticationWithBiometrics, localizedReason: L("فتح \(pc.name)", "déverrouiller \(pc.name)", "unlock \(pc.name)")) { ok, e in
            self.q.async {
                defer { self.busy = false }
                guard ok else { log("Touch ID cancelled: \(e?.localizedDescription ?? "")"); return }
                let (c, b) = http(host, "/unlock", method: "POST", headers: ["X-Token": token], timeout: 5)
                log("unlock \(pc.name) -> \(c.map(String.init) ?? "no answer") \(b)")
            }
        }
    }
}

let app = NSApplication.shared
let delegate = App()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()
