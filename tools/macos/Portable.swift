import AppKit
import Darwin

func fail(_ reason: String) -> Never {
    fputs(reason + "\n", stderr)
    if CommandLine.arguments.contains("--headless") { exit(1) }
    let alert = NSAlert()
    alert.messageText = "Artemis"
    alert.informativeText = reason
    alert.runModal()
    exit(1)
}

let app = Bundle.main.bundleURL
let root = app.deletingLastPathComponent()
let fm = FileManager.default
guard let name = Bundle.main.infoDictionary?["ArtemisPack"] as? String,
      name == (name as NSString).lastPathComponent, name.hasSuffix(".pfs") else {
    fail("缺少正确的 PFS 文件名")
}
let pack = root.appendingPathComponent("Game").appendingPathComponent(name)
let save = root.appendingPathComponent("Save")
let binary = app.appendingPathComponent("Contents/MacOS/artemis-mac")
guard fm.isReadableFile(atPath: pack.path), fm.isExecutableFile(atPath: binary.path) else {
    fail("请将应用放在 Game 旁边。找不到运行时或 " + pack.path)
}
var args = [binary.path, pack.path, "--os", "windows", "--save-dir", save.path]
args += Bundle.main.infoDictionary?["ArtemisOptions"] as? [String] ?? []
let extra = CommandLine.arguments.dropFirst().filter { !$0.hasPrefix("-psn_") }
if extra.first == "--check-paths" {
    print(args)
    exit(0)
}
do {
    try fm.createDirectory(at: save, withIntermediateDirectories: true)
    guard fm.isWritableFile(atPath: save.path), fm.changeCurrentDirectoryPath(save.path) else {
        fail("无法写入 " + save.path)
    }
} catch { fail(error.localizedDescription) }
let argv = (args + extra).map { strdup($0) } + [nil]
execv(binary.path, argv)
fail(String(cString: strerror(errno)))
