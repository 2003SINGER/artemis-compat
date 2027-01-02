import AppKit
import Darwin

let fm = FileManager.default
let root = Bundle.main.bundleURL.deletingLastPathComponent()
let game = root.appendingPathComponent("Game", isDirectory: true).resolvingSymlinksInPath()
let save = root.appendingPathComponent("Save")
let cx = URL(fileURLWithPath: "/Applications/CrossOver.app/Contents/SharedSupport/CrossOver")
let env = ProcessInfo.processInfo.environment
let cache = fm.urls(for: .cachesDirectory, in: .userDomainMask)[0]
    .appendingPathComponent(Bundle.main.bundleIdentifier!)
let bottles = cache.appendingPathComponent("Bottles")
let bottle = bottles.appendingPathComponent("Portable")
func fail(_ reason: String) -> Never {
    let alert = NSAlert()
    alert.messageText = "启动失败"
    alert.informativeText = reason
    alert.runModal()
    exit(1)
}
func run(_ name: String, _ args: [String]) throws {
    let process = Process()
    process.executableURL = cx.appendingPathComponent("bin/" + name)
    process.environment = env.merging(["CX_BOTTLE_PATH": bottles.path]) { _, new in new }
    process.arguments = args
    process.currentDirectoryURL = bottle.appendingPathComponent("drive_c")
    if name == "cxbottle" { process.currentDirectoryURL = bottles }
    try process.run()
    process.waitUntilExit()
    if process.terminationStatus != 0 { fail("CrossOver " + name + " 退出，代码 " + String(process.terminationStatus)) }
}
func launch() throws {
    guard let exe = Bundle.main.object(forInfoDictionaryKey: "WindowsGame") as? String,
          exe == (exe as NSString).lastPathComponent, exe.hasSuffix(".exe"),
          fm.isReadableFile(atPath: game.appendingPathComponent(exe).path) else { fail("请将 App 与 Game 目录放在一起。") }
    guard fm.isExecutableFile(atPath: cx.appendingPathComponent("bin/wine").path) else {
        fail("此启动器需要在应用程序目录安装 CrossOver。")
    }
    try fm.createDirectory(at: bottles, withIntermediateDirectories: true)
    let fd = open(cache.appendingPathComponent("launch.lock").path, O_CREAT | O_RDWR, 0o600)
    guard fd >= 0, flock(fd, LOCK_EX | LOCK_NB) == 0 else { fail("已有启动器正在使用这个容器。") }
    defer { close(fd) }
    if !fm.fileExists(atPath: bottle.appendingPathComponent("cxbottle.conf").path) {
        try run("cxbottle", ["--bottle","Portable","--create","--template","win10_64"])
    }
    let devices = bottle.appendingPathComponent("dosdevices")
    for name in ["y:", "z:"] {
        let path = devices.appendingPathComponent(name)
        if (try? fm.destinationOfSymbolicLink(atPath: path.path)) != nil { try fm.removeItem(at:path) }
    }
    let drive = devices.appendingPathComponent("x:")
    if !fm.fileExists(atPath: drive.path) { try fm.createSymbolicLink(at: drive, withDestinationURL: cx) }
    let user = bottle.appendingPathComponent("drive_c/users/crossover")
    for url in try fm.contentsOfDirectory(at:user,includingPropertiesForKeys:nil) {
        if let dest = try? fm.destinationOfSymbolicLink(atPath:url.path), dest.hasPrefix(NSHomeDirectory()+"/") {
            try fm.removeItem(at:url)
            try fm.createDirectory(at:url,withIntermediateDirectories:false)
        }
    }
    try fm.createDirectory(at:save, withIntermediateDirectories:true)
    let view = bottle.appendingPathComponent("drive_c/PortableGame")
    try fm.createDirectory(at:view, withIntermediateDirectories:true)
    // Rebuild only links created in the private view. Keep real files intact.
    for url in try fm.contentsOfDirectory(at:view,includingPropertiesForKeys:nil) {
        if (try? fm.destinationOfSymbolicLink(atPath:url.path)) != nil { try fm.removeItem(at:url) }
    }
    for url in try fm.contentsOfDirectory(at:game,includingPropertiesForKeys:nil,options:.skipsHiddenFiles) {
        let name = url.lastPathComponent
        if name.lowercased() == "savedata" { continue }
        try fm.createSymbolicLink(at:view.appendingPathComponent(name), withDestinationURL:url)
    }
    try fm.createSymbolicLink(at:view.appendingPathComponent("savedata"),withDestinationURL:save)
    try run("wine",["--bottle","Portable","--wait-children","--workdir","C:\\PortableGame","--cx-app","C:\\PortableGame\\"+exe])
}
do { try launch() } catch { fputs("\(error)\n",stderr);fail(error.localizedDescription) }
