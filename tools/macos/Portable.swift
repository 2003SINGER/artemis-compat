import AppKit
import Darwin

let usageText = """
usage: Launcher [--diagnostic] [--check-paths] [--help|-h]

Starts the bundled artemis-mac runtime for this game. Options may be given in any order.
macOS -psn_* arguments are ignored.

  --diagnostic    Run hidden with a separate test save directory (<game root>/Save-test).
                  The engine receives --save-dir <root>/Save-test (the normal Save path is
                  not passed), plus --diagnostic --test-save-dir <root>/Save-test.
                  Only Save-test is created; the normal Save is never created or written.
  --check-paths   Print the final engine argv and exit; no directories are created.
  --help, -h      Print this help and exit.

Unknown options and unexpected positional arguments are usage errors: a message and
this usage text go to stderr, and the process exits with status 2 before creating any
directory, showing a dialog, or starting the engine.
"""

func printUsage() {
    print(usageText)
}

func usageError(_ reason: String) -> Never {
    fputs("Launcher: " + reason + "\n" + usageText + "\n", stderr)
    exit(2)
}

func fail(_ reason: String) -> Never {
    fputs(reason + "\n", stderr)
    // Never open a modal alert in modes that must stay background-safe.
    let raw = CommandLine.arguments
    let backgroundSafe = raw.contains("--diagnostic") || raw.contains("--check-paths") ||
                         raw.contains("--headless") || raw.contains("--help") || raw.contains("-h")
    if backgroundSafe { exit(1) }
    let alert = NSAlert()
    alert.messageText = "Artemis"
    alert.informativeText = reason
    alert.runModal()
    exit(1)
}

// Parse Launcher arguments strictly before touching the filesystem. macOS may
// append -psn_* when launched from Finder; those are ignored. Everything else
// must be one of the documented flags (any order, no positional arguments).
let rawArguments = CommandLine.arguments.dropFirst().filter { !$0.hasPrefix("-psn_") }
var wantsDiagnostic = false
var wantsCheckPaths = false
var wantsHelp = false
for argument in rawArguments {
    switch argument {
    case "--diagnostic": wantsDiagnostic = true
    case "--check-paths": wantsCheckPaths = true
    case "--help", "-h": wantsHelp = true
    default:
        if argument.hasPrefix("-") {
            usageError("unknown option: " + argument)
        }
        usageError("unexpected argument: " + argument)
    }
}
if wantsHelp {
    printUsage()
    exit(0)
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
let testSave = root.appendingPathComponent("Save-test")
let binary = app.appendingPathComponent("Contents/MacOS/artemis-mac")
guard fm.isReadableFile(atPath: pack.path), fm.isExecutableFile(atPath: binary.path) else {
    fail("请将应用放在 Game 旁边。找不到运行时或 " + pack.path)
}

// In diagnostic mode even the base --save-dir points at Save-test, so the
// normal Save path never appears in the engine argv at all.
let runDir = wantsDiagnostic ? testSave : save
var args = [binary.path, pack.path, "--os", "windows", "--save-dir", runDir.path]
args += Bundle.main.infoDictionary?["ArtemisOptions"] as? [String] ?? []
if wantsDiagnostic {
    args += ["--diagnostic", "--test-save-dir", testSave.path]
}

// --check-paths is read-only: it prints the final argv without creating any
// directory (including Save or Save-test).
if wantsCheckPaths {
    print(args)
    exit(0)
}

do {
    try fm.createDirectory(at: runDir, withIntermediateDirectories: true)
    guard fm.isWritableFile(atPath: runDir.path), fm.changeCurrentDirectoryPath(runDir.path) else {
        fail("无法写入 " + runDir.path)
    }
} catch { fail(error.localizedDescription) }
let argv = args.map { strdup($0) } + [nil]
execv(binary.path, argv)
fail(String(cString: strerror(errno)))
