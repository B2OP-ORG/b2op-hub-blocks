#!/usr/bin/env python3
# Release builds: the wheel folder for the packages that ship esptool (the full AppImage, Windows).
#
#     python3 build_wheels.py <out folder> [--platform manylinux|windows] [--python 3.10 ... ]
#
# Downloads, with pip, every direct and indirect dependency of the pinned esptool as wheels for
# each supported Python version and the package's platform, builds the esptool wheel itself (it
# is published only as a source package), and writes index.json with each wheel's SHA-256 and the
# distributions that must be there. unpack.py reads it on the user's computer. The source package
# of esptool is kept next to it, for its licence (GPL-2.0-or-later).
#
# Needs network and pip. Check each release whether a newer Python is out (PYTHONS below).

import argparse
import hashlib
import json
import os
import subprocess
import sys

ESPTOOL = "esptool==5.7.0"
PYTHONS = ["3.10", "3.11", "3.12", "3.13", "3.14", "3.15"]
PLATFORMS = {
    "manylinux": ["manylinux_2_17_x86_64", "manylinux2014_x86_64", "manylinux_2_28_x86_64"],
    "windows": ["win_amd64"],
}


def run(*args):
    print("+", " ".join(args), flush=True)
    return subprocess.run(args, check=False).returncode == 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("out")
    parser.add_argument("--platform", choices=sorted(PLATFORMS), default="manylinux")
    parser.add_argument("--python", nargs="*", default=PYTHONS)
    a = parser.parse_args()
    os.makedirs(a.out, exist_ok=True)
    pip = [sys.executable, "-m", "pip"]
    # esptool itself: pure Python, built from its source package.
    if not run(*pip, "wheel", "--no-deps", "--wheel-dir", a.out, ESPTOOL):
        sys.exit("cannot build the esptool wheel")
    run(*pip, "download", "--no-deps", "--no-binary=:all:", "--dest", os.path.join(a.out, "source"), ESPTOOL)
    esptool_wheel = next(f for f in os.listdir(a.out) if f.startswith("esptool-") and f.endswith(".whl"))
    covered = []
    for version in a.python:
        platform_args = []
        for p in PLATFORMS[a.platform]:
            platform_args += ["--platform", p]
        # Its dependencies, as wheels for that Python (the esptool wheel stands for itself).
        ok = run(*pip, "download", "--only-binary=:all:", "--python-version", version, "--implementation", "cp", *platform_args,
                 "--find-links", a.out, "--dest", a.out, os.path.join(a.out, esptool_wheel))
        if ok:
            covered.append(version)
        else:
            print("no full set of wheels for Python %s: left out" % version, flush=True)
    wheels = []
    for f in sorted(os.listdir(a.out)):
        if f.endswith(".whl"):
            with open(os.path.join(a.out, f), "rb") as w:
                wheels.append({"file": f, "sha256": hashlib.sha256(w.read()).hexdigest()})
    # Everything esptool needs, by name: the wheels of one Python version.
    names = sorted({f["file"].split("-")[0].lower().replace("_", "-") for f in wheels})
    index = {"esptool": ESPTOOL.split("==")[1], "pythons": covered, "platform": a.platform, "distributions": names, "wheels": wheels}
    with open(os.path.join(a.out, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, indent=2)
    size = sum(os.path.getsize(os.path.join(a.out, w["file"])) for w in wheels)
    print("%d wheels, %.1f MB, Python %s" % (len(wheels), size / 1e6, ", ".join(covered)))


main()
