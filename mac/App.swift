import SwiftUI

let spanish = Locale.preferredLanguages.first?.hasPrefix("es") ?? false
func L(_ es: String, _ en: String) -> String { spanish ? es : en }
#if TESTDISKS
let allowImages = true
#else
let allowImages = false
#endif

/// What the engine reports back while it works, from its own thread
final class Job {
    private let lock = NSLock()
    private var stop = false
    private var last = Date.distantPast, lastPhase: Int32 = -1
    let show: (Int32, Double) -> Void
    init(_ show: @escaping (Int32, Double) -> Void) { self.show = show }
    func cancel() { lock.withLock { stop = true } }
    func step(_ phase: Int32, _ f: Double) -> Int32 {
        if phase != lastPhase || Date().timeIntervalSince(last) > 0.1 { last = Date(); lastPhase = phase; show(phase, f) }
        return lock.withLock { stop } ? 1 : 0
    }
}
let report: uf_progress = { ctx, phase, done, total in
    Unmanaged<Job>.fromOpaque(ctx!).takeUnretainedValue().step(phase, Double(done) / Double(max(total, 1)))
}

func explain(_ e: Int, _ file: String) -> String {
    switch e {
    case UF_NO_LIST: L("En esa carpeta falta el archivo .sha256. Descárgalo junto a las partes.", "The .sha256 file is missing from that folder. Download it next to the parts.")
    case UF_BAD_LIST: L("La lista \(file) no es válida, o hay más de una en la carpeta.", "The list \(file) is not valid, or there is more than one in the folder.")
    case UF_MISSING: L("Falta \(file).", "\(file) is missing.")
    case UF_DAMAGED: L("\(file) está dañado o incompleto. Descárgalo otra vez.", "\(file) is damaged or incomplete. Download it again.")
    case UF_READ: L("No se pudo leer \(file).", "Could not read \(file).")
    case UF_WRITE: L("No se pudo escribir. Revisa la USB y vuelve a intentarlo.", "Could not write. Check the USB drive and try again.")
    case UF_SMALL: L("No hay espacio suficiente.", "There is not enough space.")
    case UF_VERIFY: L("Lo grabado no coincide. No uses esta USB: prueba con otra.", "What was written does not match. Do not use this USB drive, try another one.")
    case UF_EXISTS: L("Ya existe un archivo con ese nombre.", "There is already a file with that name.")
    default: L("Cancelado.", "Canceled.")
    }
}

@MainActor final class Model: ObservableObject {
    @Published var folder: URL?
    @Published var found = ""
    @Published var problem = ""
    @Published var disks: [Disk] = []
    @Published var chosen: Disk?
    @Published var phase = ""
    @Published var fraction = 0.0
    @Published var busy = false
    @Published var result = ""
    @Published var good = false
    private var parts: OpaquePointer?
    private var job: Job?
    private var holding: Set<String> = []
    var ready: Bool { parts != nil && !busy }

    func open(_ url: URL) {
        guard !busy else { return }
        if let parts { uf_close(parts) }
        var isDir: ObjCBool = false
        FileManager.default.fileExists(atPath: url.path, isDirectory: &isDir)
        let dir = isDir.boolValue ? url : url.deletingLastPathComponent()
        var e: Int32 = 0
        parts = uf_open(dir.path, &e)
        folder = dir; result = ""
        if let set = parts {
            let size = ByteCountFormatter.string(fromByteCount: Int64(uf_size(set)), countStyle: .file)
            found = "\(String(cString: uf_name(set))) · \(uf_parts(set)) \(L("partes", "parts")) · \(size)"; problem = ""
        } else { found = ""; problem = explain(Int(e), String(cString: uf_detail())) }
        holding = disksHolding(dir)
        disks.removeAll { holding.contains($0.id) }
        if let c = chosen, holding.contains(c.id) { chosen = nil }
    }
    func watch() async {
        while !Task.isCancelled {
            if !busy {
                let now = await Task.detached { listDisks(images: allowImages) }.value.filter { !holding.contains($0.id) }
                if !busy, now != disks {
                    disks = now
                    if let c = chosen, !now.contains(c) { chosen = nil } // never picks one by itself
                }
            }
            try? await Task.sleep(for: .seconds(2))
        }
    }
    func cancel() { job?.cancel() }

    private func run(_ work: @escaping (OpaquePointer, UnsafeMutableRawPointer) -> (Int, String), done: String) {
        guard let set = parts, !busy else { return }
        busy = true; result = ""; fraction = 0; phase = L("Preparando", "Getting ready")
        let j = Job { p, f in Task { @MainActor in
            guard self.busy else { return }
            self.fraction = f
            self.phase = p == UF_CHECKING ? L("Comprobando las partes", "Checking the parts") : p == UF_WRITING ? L("Escribiendo", "Writing") : L("Verificando", "Verifying")
        } }
        job = j
        let awake = ProcessInfo.processInfo.beginActivity(options: [.userInitiated, .idleSystemSleepDisabled], reason: "Writing a disk")
        Thread.detachNewThread {
            let (e, extra) = work(set, Unmanaged.passUnretained(j).toOpaque())
            let text = e == UF_OK ? done : extra.isEmpty ? explain(e, String(cString: uf_detail())) : extra
            Task { @MainActor in
                ProcessInfo.processInfo.endActivity(awake)
                self.job = nil; self.busy = false; self.good = e == UF_OK; self.result = text
            }
        }
    }
    func join() {
        guard let set = parts else { return }
        let p = NSSavePanel()
        p.nameFieldStringValue = String(cString: uf_name(set)); p.directoryURL = folder
        guard p.runModal() == .OK, let out = p.url else { return }
        run({ s, c in (Int(uf_join(s, out.path, report, c)), "") }, done: L("Listo: \(out.lastPathComponent) está completa.", "Done: \(out.lastPathComponent) is complete."))
    }
    func flash(_ disk: Disk) {
        run({ s, c in flashDisk(s, disk, c) }, done: L("Listo. Ya puedes sacar la USB.", "Done. You can take the USB drive out."))
    }
}

func flashDisk(_ set: OpaquePointer, _ disk: Disk, _ ctx: UnsafeMutableRawPointer) -> (Int, String) {
    // The same disk must still be there: numbers get reused
    guard listDisks(images: allowImages).contains(disk) else { return (Int(UF_WRITE), L("Esa USB ya no está conectada.", "That USB drive is no longer connected.")) }
    guard diskutil("unmountDisk", disk.id) != nil else { return (Int(UF_WRITE), L("La USB está en uso. Cierra lo que la esté usando.", "The USB drive is in use. Close whatever is using it.")) }
    let fd = device_open("/dev/r" + disk.id)
    guard fd >= 0 else { diskutil("mountDisk", disk.id); return (Int(UF_WRITE), L("macOS no dio permiso para escribir en la USB.", "macOS did not allow writing to the USB drive.")) }
    guard device_size(fd) == disk.size else { close(fd); return (Int(UF_WRITE), L("Esa USB ya no está conectada.", "That USB drive is no longer connected.")) }
    var d = uf_disk(ctx: UnsafeMutableRawPointer(bitPattern: Int(fd)), size: disk.size, write: device_write, read: device_read, flush: device_flush)
    let e = Int(uf_flash(set, &d, report, ctx))
    close(fd)
    if e == UF_OK { diskutil("eject", disk.id) }
    return (e, "")
}

struct Main: View {
    @ObservedObject var m: Model
    @State private var asking = false
    var body: some View {
        VStack(alignment: .leading, spacing: 22) {
            step("1", L("Partes", "Parts")) {
                HStack {
                    Text(m.found.isEmpty ? L("Elige la carpeta donde las descargaste", "Choose the folder you downloaded them to") : m.found)
                        .foregroundStyle(m.found.isEmpty ? .secondary : .primary).lineLimit(2)
                    Spacer()
                    Button(L("Elegir…", "Choose…")) { pick() }.disabled(m.busy)
                }
                if !m.problem.isEmpty { Text(m.problem).foregroundStyle(.red).fixedSize(horizontal: false, vertical: true) }
            }
            step("2", "USB") {
                Picker("USB", selection: $m.chosen) {
                    Text(m.disks.isEmpty ? L("Conecta una memoria USB", "Connect a USB drive") : L("Elige una", "Choose one")).tag(Disk?.none)
                    ForEach(m.disks) { Text($0.label).tag(Disk?.some($0)) }
                }.labelsHidden().disabled(m.busy || m.disks.isEmpty)
            }
            Group {
                if m.busy {
                    VStack(alignment: .leading, spacing: 6) {
                        HStack { Text(m.phase); Spacer(); Text(m.fraction, format: .percent.precision(.fractionLength(0))).monospacedDigit() }
                        ProgressView(value: m.fraction)
                    }
                } else if !m.result.isEmpty { Text(m.result).foregroundStyle(m.good ? Color.primary : .red).fixedSize(horizontal: false, vertical: true) }
                else { Color.clear }
            }.frame(height: 40)
            HStack {
                Button(L("Solo unir…", "Only join…")) { m.join() }.disabled(!m.ready)
                Spacer()
                if m.busy { Button(L("Cancelar", "Cancel"), role: .cancel) { m.cancel() } }
                else { Button(L("Unir y grabar", "Unite and flash")) { asking = true }.keyboardShortcut(.defaultAction).disabled(!m.ready || m.chosen == nil) }
            }.controlSize(.large)
        }
        .padding(24).frame(width: 480)
        .task { await m.watch() }
        .onDrop(of: [.fileURL], isTargeted: nil) { p in
            _ = p.first?.loadObject(ofClass: URL.self) { u, _ in if let u { Task { @MainActor in m.open(u) } } }
            return true
        }
        .alert(L("¿Borrar todo lo que hay en \(m.chosen?.name ?? "")?", "Erase everything on \(m.chosen?.name ?? "")?"), isPresented: $asking, presenting: m.chosen) { d in
            Button(L("Borrar y grabar", "Erase and flash"), role: .destructive) { m.flash(d) }
            Button(L("Cancelar", "Cancel"), role: .cancel) {}
        } message: { d in Text(d.label + "\n" + L("No se puede deshacer.", "This cannot be undone.")) }
    }
    private func step<C: View>(_ n: String, _ title: String, @ViewBuilder _ c: () -> C) -> some View {
        VStack(alignment: .leading, spacing: 8) { Text("\(n). \(title)").font(.headline); c() }
    }
    private func pick() {
        let p = NSOpenPanel(); p.canChooseDirectories = true; p.canChooseFiles = false
        if p.runModal() == .OK, let u = p.url { m.open(u) }
    }
}

@MainActor final class Delegate: NSObject, NSApplicationDelegate {
    static let model = Model()
    func applicationShouldTerminateAfterLastWindowClosed(_: NSApplication) -> Bool { true }
    func applicationShouldTerminate(_: NSApplication) -> NSApplication.TerminateReply {
        guard Self.model.busy else { return .terminateNow }
        let a = NSAlert()
        a.messageText = L("Todavía no termina", "Still working")
        a.informativeText = L("Si cierras ahora, la USB queda incompleta.", "If you quit now, the USB drive will be incomplete.")
        a.addButton(withTitle: L("Seguir", "Keep going")); a.addButton(withTitle: L("Cerrar", "Quit"))
        return a.runModal() == .alertSecondButtonReturn ? .terminateNow : .terminateCancel
    }
}
@main struct ShineApp: App {
    @NSApplicationDelegateAdaptor(Delegate.self) var delegate
    #if TESTDISKS
    init() { // --flash FOLDER disk4: same path as the button, without a window
        let a = CommandLine.arguments
        guard a.count == 4, a[1] == "--flash" else { return }
        var e: Int32 = 0
        guard let s = uf_open(a[2], &e) else { print("open", e); exit(1) }
        let normal = listDisks().map(\.id), all = listDisks(images: true)
        print("offered normally:", normal, "- holding the parts:", disksHolding(URL(fileURLWithPath: a[2])))
        guard let d = all.first(where: { $0.id == a[3] }) else { print("no disk"); exit(1) }
        let j = Job { _, _ in }
        let r = flashDisk(s, d, Unmanaged.passUnretained(j).toOpaque())
        print("flash", r.0, r.1, String(cString: uf_detail())); exit(Int32(r.0))
    }
    #endif
    var body: some Scene {
        Window("Shine Unite and Flash", id: "main") { Main(m: Delegate.model) }.windowResizability(.contentSize)
            .commands { CommandGroup(replacing: .newItem) {} }
    }
}
