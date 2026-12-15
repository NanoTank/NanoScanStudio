#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage the Qt and codec dependency closure without replacing the host SANE stack."""

import os
import re
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path


LIBDIR = Path("/usr/lib/x86_64-linux-gnu")
QT = LIBDIR / "qt6"
PACKAGING = Path(__file__).resolve().parent
PROJECT = PACKAGING.parent.parent
APP_ID = "io.github.nanotank.NanoScanStudio"

# Only these leaves can enter the worker's search path. In particular SANE,
# libc, libstdc++, GLib, libusb, zlib and the graphics stack come from the host.
CORE_PREFIXES = ("libicu", "libb2.so.", "libdouble-conversion.so.")
GUI_PREFIXES = (
    "libQt6", "libpng", "libjpeg.so.", "libtiff.so.", "libwebp.so.", "libsharpyuv.so.", "libLerc.so.",
    "libjbig.so.", "libdeflate.so.", "libxcb-icccm.so.", "libxcb-image.so.",
    "libxcb-keysyms.so.", "libxcb-render-util.so.", "libxcb-cursor.so.", "libxcb-util.so.",
)
PLUGINS = (
    "platforms/libqxcb.so",
    "platforms/libqwayland-egl.so",
    "platforms/libqwayland-generic.so",
    "platforms/libqoffscreen.so",
    "wayland-shell-integration/libxdg-shell.so",
    "wayland-decoration-client/libbradient.so",
    "wayland-graphics-integration-client/libqt-plugin-wayland-egl.so",
    "iconengines/libqsvgicon.so",
    "imageformats/libqjpeg.so",
    "imageformats/libqsvg.so",
)


def command(*args):
    return subprocess.check_output(args, text=True)


def needed(path):
    return re.findall(r"\(NEEDED\).*?\[([^]]+)\]", command("readelf", "-d", path))


def package(path):
    """Use the package database's names even on an Ubuntu merged-/usr system."""
    resolved = str(path.resolve(strict=True))
    for candidate in (str(path), resolved, resolved.removeprefix("/usr")):
        result = subprocess.run(
            ["dpkg-query", "-S", candidate], capture_output=True, text=True, check=False,
        )
        if result.returncode == 0:
            return result.stdout.splitlines()[0].split(": ", 1)[0]
    raise RuntimeError(f"No Ubuntu package owns {path.name}")


def package_versions(name):
    fields = "${binary:Package}\t${Version}\t${source:Package}\t${source:Version}"
    return command("dpkg-query", "-W", f"-f={fields}", name).split("\t")


def stage(appdir):
    usr = appdir / "usr"
    gui = usr / "lib/gui"
    core = usr / "lib/qt-core"
    for folder in (gui, core, usr / "translations"):
        folder.mkdir(parents=True, exist_ok=True)

    def copy(source, destination):
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, destination)

    inventory = {}

    def add(source, destination):
        copy(source, destination)
        inventory[destination] = package(source)

    gui_program = usr / "bin/nanoscanstudio"
    worker = usr / "bin/nanoscanstudio-worker"
    qt_core = core / "libQt6Core.so.6"
    add(LIBDIR / qt_core.name, qt_core)
    for plugin in PLUGINS:
        add(QT / "plugins" / plugin, usr / "plugins" / plugin)
    add(Path("/usr/share/qt6/translations/qtbase_de.qm"), usr / "translations/qtbase_de.qm")

    # The worker has access only to Qt Core and these direct, private leaves.
    pending = [qt_core]
    while pending:
        for lib in needed(pending.pop()):
            if lib.startswith(CORE_PREFIXES) and not (core / lib).exists():
                add(LIBDIR / lib, core / lib)
                pending.append(core / lib)

    plugins = [usr / "plugins" / name for name in PLUGINS]
    pending = [gui_program, *plugins]
    while pending:
        for lib in needed(pending.pop()):
            if lib.startswith(GUI_PREFIXES) and not (core / lib).exists() and not (gui / lib).exists():
                add(LIBDIR / lib, gui / lib)
                pending.append(gui / lib)

    gui_binaries = [gui_program, *plugins, *sorted(gui.iterdir())]
    worker_binaries = [worker, *sorted(core.iterdir())]
    host_libraries = {}
    for binaries, libdirs in ((gui_binaries, (gui, core)), (worker_binaries, (core,))):
        for binary in binaries:
            runpath = ":".join("$ORIGIN/" + os.path.relpath(libdir, binary.parent) for libdir in libdirs)
            subprocess.run(["patchelf", "--set-rpath", runpath, binary], check=True)
            for lib in needed(binary):
                if not any((libdir / lib).is_file() for libdir in libdirs):
                    host_libraries[lib] = package(LIBDIR / lib)

    if "libsane.so.1" not in host_libraries or (gui / "libsane.so.1").exists() or (core / "libsane.so.1").exists():
        raise RuntimeError("The scanner worker must use the system libsane")

    copy(PACKAGING / "AppRun", appdir / "AppRun")
    copy(PACKAGING / "qt.conf", usr / "bin/qt.conf")
    (appdir / f"{APP_ID}.desktop").symlink_to(f"usr/share/applications/{APP_ID}.desktop")
    (appdir / f"{APP_ID}.png").symlink_to(f"usr/share/icons/hicolor/256x256/apps/{APP_ID}.png")
    (appdir / ".DirIcon").symlink_to(f"{APP_ID}.png")
    return inventory, host_libraries


def notices(appdir, inputs, inventory, host_libraries):
    folder = appdir / "usr/share/licenses/nanoscanstudio"
    folder.mkdir(parents=True)
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copy2(PROJECT / name, folder / name)
    shutil.copy2(PACKAGING / "RUNTIME-SOURCES.md", folder / "RUNTIME-SOURCES.md")
    shutil.copy2(PACKAGING / "inputs.txt", folder / "RUNTIME-INPUTS.txt")

    versions = {name: package_versions(name) for name in sorted(set(inventory.values()))}
    debian = folder / "ubuntu-copyright"
    debian.mkdir()
    common_licenses = set()
    for name, fields in versions.items():
        doc = Path("/usr/share/doc") / name.split(":")[0] / "copyright"
        shutil.copyfile(doc, debian / (fields[0].split(":")[0] + ".txt"))
        common_licenses.update(re.findall(r"/usr/share/common-licenses/([A-Za-z0-9.-]+)",
                                          doc.read_text(errors="replace")))
    common = folder / "common-licenses"
    common.mkdir()
    for name in sorted(common_licenses):
        source = Path("/usr/share/common-licenses") / name
        if source.is_file():
            shutil.copyfile(source, common / name)

    with (folder / "bundled-files.tsv").open("w") as listing:
        listing.write("File\tUbuntu binary package\tVersion\tSource package\tSource version\n")
        for path, name in sorted(inventory.items()):
            fields = "\t".join(versions[name])
            listing.write(f"{path.relative_to(appdir)}\t{fields}\n")
    with (folder / "host-library-abi.tsv").open("w") as listing:
        listing.write("SONAME\tUbuntu 24.04 provider\n")
        for lib, name in sorted(host_libraries.items()):
            listing.write(f"{lib}\t{name}\n")

    runtime = folder / "appimage-runtime"
    runtime.mkdir()
    archive_notices = (
        ("type2-runtime-20251108.tar.gz", "type2-runtime-20251108/LICENSE", "type2-runtime-LICENSE"),
        ("fuse-3.15.0.tar.xz", "fuse-3.15.0/LICENSE", "libfuse-LICENSE"),
        ("fuse-3.15.0.tar.xz", "fuse-3.15.0/LGPL2.txt", "libfuse-LGPL2.txt"),
        ("fuse-3.15.0.tar.xz", "fuse-3.15.0/GPL2.txt", "libfuse-GPL2.txt"),
        ("squashfuse-0.5.2.tar.gz", "squashfuse-0.5.2/LICENSE", "squashfuse-LICENSE"),
        ("musl-1.2.5.tar.gz", "musl-1.2.5/COPYRIGHT", "musl-COPYRIGHT"),
    )
    for archive, member, name in archive_notices:
        with tarfile.open(inputs / archive) as source:
            (runtime / name).write_bytes(source.extractfile(member).read())
    for name in ("zstd-LICENSE", "zlib-LICENSE", "mimalloc-LICENSE"):
        shutil.copyfile(inputs / name, runtime / name)


if __name__ == "__main__":
    appdir, inputs = map(Path, sys.argv[1:])
    inventory, host_libraries = stage(appdir)
    notices(appdir, inputs, inventory, host_libraries)
