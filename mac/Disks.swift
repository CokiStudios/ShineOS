import Foundation

struct Disk: Identifiable, Hashable {
    let id: String      // disk4
    let name: String
    let size: UInt64
    let path: String    // place in the device tree: changes if another disk takes the same number
    var label: String { "\(name) · \(ByteCountFormatter.string(fromByteCount: Int64(size), countStyle: .file)) · \(id)" }
}

@discardableResult
func diskutil(_ args: String...) -> Data? {
    let p = Process(), out = Pipe()
    p.executableURL = URL(fileURLWithPath: "/usr/sbin/diskutil")
    p.arguments = args
    p.standardOutput = out
    p.standardError = FileHandle.nullDevice
    guard (try? p.run()) != nil else { return nil }
    let data = out.fileHandleForReading.readDataToEndOfFile()
    p.waitUntilExit()
    return p.terminationStatus == 0 ? data : nil
}
private func plist(_ data: Data?) -> [String: Any] {
    guard let data else { return [:] }
    return (try? PropertyListSerialization.propertyList(from: data, format: nil)) as? [String: Any] ?? [:]
}

/// USB sticks and cards only. External hard drives and SSDs are not removable media, so they never show up.
func usableDisk(_ i: [String: Any], images: Bool = false) -> Disk? {
    guard let id = i["DeviceIdentifier"] as? String, i["WholeDisk"] as? Bool == true,
          let size = (i["Size"] as? NSNumber)?.uint64Value, size > 0, i["WritableMedia"] as? Bool != false else { return nil }
    let bus = i["BusProtocol"] as? String ?? ""
    if bus == "Disk Image" { guard images else { return nil } }
    else {
        guard i["RemovableMedia"] as? Bool == true, i["VirtualOrPhysical"] as? String != "Virtual",
              i["Internal"] as? Bool != true || bus == "Secure Digital" else { return nil }
    }
    let name = (i["MediaName"] as? String ?? "").trimmingCharacters(in: .whitespaces)
    return Disk(id: id, name: name.isEmpty ? "USB" : name, size: size, path: i["DeviceTreePath"] as? String ?? "")
}

/// Whole disks that hold a file: we never offer the one with the parts in it.
func disksHolding(_ file: URL) -> Set<String> {
    var fs = statfs()
    guard statfs(file.path, &fs) == 0 else { return [] }
    let dev = withUnsafeBytes(of: fs.f_mntfromname) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
    let i = plist(diskutil("info", "-plist", dev))
    var all = Set([i["ParentWholeDisk"] as? String].compactMap { $0 })
    for s in i["APFSPhysicalStores"] as? [[String: Any]] ?? [] {
        if let d = s["APFSPhysicalStore"] as? String, let w = plist(diskutil("info", "-plist", d))["ParentWholeDisk"] as? String { all.insert(w) }
    }
    return all
}

func listDisks(images: Bool = false) -> [Disk] {
    let whole = plist(diskutil("list", "-plist"))["WholeDisks"] as? [String] ?? []
    return whole.compactMap { usableDisk(plist(diskutil("info", "-plist", $0)), images: images) }
}
