"""Build a signed local launcher next to Game/ without bundling player data."""
import argparse
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile


def run(*args):
    subprocess.run(args, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("--pack", default="root.pfs")
    parser.add_argument("--id", required=True)
    parser.add_argument("--icon", type=Path, help="Local PNG icon")
    parser.add_argument("--loose-first", action="store_true",
                        help="Prefer local files beside the PFS, including scripts. Trusted games only.")
    parser.add_argument("--scheduled-boot", action="store_true")
    parser.add_argument("--zero-if-unset")
    args = parser.parse_args()
    root = args.folder.resolve()
    if not re.fullmatch(r"[A-Za-z0-9-]+", args.id):
        parser.error("Expected an ASCII identifier")
    if (Path(args.pack).name != args.pack or not args.pack.endswith(".pfs")
            or not (root / "Game" / args.pack).is_file()):
        parser.error("Expected a PFS filename inside Game/")
    dest = root / (root.name + ".app")
    if dest.exists() or dest.is_symlink():
        parser.error(f"Refusing to replace {dest}")
    options = ["--scheduled-boot"] if args.scheduled_boot else []
    if args.loose_first:
        options.append("--loose-first")
    if args.zero_if_unset:
        if not re.fullmatch(r"g\.[A-Za-z0-9_]+", args.zero_if_unset):
            parser.error("Expected g.name")
        options += ["--zero-if-unset", args.zero_if_unset]
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        app = Path(tmp) / dest.name
        mac = app / "Contents/MacOS"
        mac.mkdir(parents=True)
        info = dict(CFBundleName=root.name, CFBundleIdentifier="local.artemis." + args.id,
                    CFBundleExecutable="Launcher", CFBundlePackageType="APPL",
                    CFBundleVersion="1", NSHighResolutionCapable=True,
                    ArtemisPack=args.pack, ArtemisOptions=options)
        if args.icon:
            icons = Path(tmp) / "Game.iconset"
            icons.mkdir()
            for size in (16, 32, 128, 256, 512):
                for scale in (1, 2):
                    suffix = "@2x" if scale == 2 else ""
                    png = icons / f"icon_{size}x{size}{suffix}.png"
                    run("sips", "-z", str(size * scale), str(size * scale), args.icon, "--out", png)
            resources = app / "Contents/Resources"
            resources.mkdir()
            run("iconutil", "-c", "icns", icons, "-o", resources / "Game.icns")
            info["CFBundleIconFile"] = "Game.icns"
        (app / "Contents/Info.plist").write_bytes(plistlib.dumps(info))
        shutil.copy(args.runtime, mac / "artemis-mac")
        run("xcrun", "swiftc", "-O", Path(__file__).with_name("Portable.swift"),
            "-o", mac / "Launcher")
        run("codesign", "--force", "--sign", "-", mac / "artemis-mac")
        run("codesign", "--force", "--sign", "-", app)
        run("codesign", "--verify", "--strict", "--deep", app)
        app.rename(dest)
    print(dest)


if __name__ == "__main__":
    main()
