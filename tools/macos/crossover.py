"""Package a trusted Windows game with a local CrossOver launcher and external savedata."""
import argparse
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("exe")
    parser.add_argument("--id", required=True)
    parser.add_argument("--icns", type=Path)
    args = parser.parse_args()
    root = args.folder.resolve()
    if not re.fullmatch(r"[a-zA-Z0-9-]+", args.id):
        parser.error("Expected an ASCII identifier")
    if not re.fullmatch(r'[\w .-]+\.exe', args.exe) or not (root / "Game" / args.exe).is_file():
        parser.error("Expected a Windows executable inside Game/")
    target = root / (root.name + ".app")
    if target.exists() or target.is_symlink():
        parser.error("Destination already exists")
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        app = Path(tmp) / target.name
        contents = app / "Contents"
        mac = contents / "MacOS"
        mac.mkdir(parents=True)
        info = dict(CFBundleName=root.name, CFBundleExecutable="Launcher",
                    CFBundleIdentifier="local.portable." + args.id + ".cx",
                    CFBundlePackageType="APPL", CFBundleVersion="1", WindowsGame=args.exe,
                    LSMultipleInstancesProhibited=True, NSHighResolutionCapable=True)
        if args.icns:
            (contents / "Resources").mkdir()
            shutil.copyfile(args.icns, contents / "Resources/Game.icns")
            info["CFBundleIconFile"] = "Game.icns"
        (contents / "Info.plist").write_bytes(plistlib.dumps(info))
        subprocess.run(["xcrun", "swiftc", "-O", Path(__file__).with_name("CrossOver.swift"),
                        "-o", mac / "Launcher"], check=True)
        subprocess.run(["codesign", "--force", "--sign", "-", app], check=True)
        subprocess.run(["codesign", "--verify", "--deep", "--strict", app], check=True)
        app.rename(target)
    print(target)


if __name__ == "__main__":
    main()
