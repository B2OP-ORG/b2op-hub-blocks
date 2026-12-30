#!/usr/bin/env python3
# Unpacks the esptool wheels shipped with the app for the Python that runs this script.
#
#     python -I unpack.py <wheel folder> <target folder>
#
# Standard library only: no pip, no venv (Debian installs those separately). The wheel folder has
# an index.json from build_wheels.py: every wheel with its SHA-256. The wheels that fit this
# Python (its version, ABI and platform) are unpacked into <target>/<key>/, where the key names
# the Python and the wheel set, so a newer app or another Python gets a folder of its own. Two
# copies of the app at once: the second waits for the first (a lock file). Unpacking happens in a
# temporary folder that is renamed when complete, so an interrupted run leaves nothing half done.
#
# Prints the folder (with run_esptool.py in it) and exits 0; exit 3 when no wheel set fits this
# Python (then `pip install esptool` is the way out), 2 for other problems.

import hashlib
import json
import os
import platform
import shutil
import sys
import sysconfig
import tempfile
import time
import zipfile

RUNNER = """# Started by the app: python -I run_esptool.py <esptool arguments>
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import esptool

sys.argv[0] = "esptool"
sys.exit(esptool._main())
"""


def fail(code, text):
    sys.stderr.write(text + "\n")
    sys.exit(code)


def platform_tags():
    """Platform tags this Python takes, best first."""
    machine = platform.machine().lower()
    if sys.platform == "win32":
        return ["win_amd64"] if sys.maxsize > 2**32 and machine in ("amd64", "x86_64") else ["win32"]
    if sys.platform.startswith("linux"):
        arch = {"amd64": "x86_64", "arm64": "aarch64"}.get(machine, machine)
        libc, version = platform.libc_ver()
        tags = []
        if libc == "glibc" and version:
            major, minor = (int(x) for x in version.split(".")[:2])
            for m in range(minor, 4, -1) if major == 2 else []:
                tags.append("manylinux_2_%d_%s" % (m, arch))
            if (major, minor) >= (2, 17):
                tags.append("manylinux2014_" + arch)
            if (major, minor) >= (2, 12):
                tags.append("manylinux2010_" + arch)
            if (major, minor) >= (2, 5):
                tags.append("manylinux1_" + arch)
        else:
            for m in range(30, 0, -1):
                tags.append("musllinux_1_%d_%s" % (m, arch))
        return tags
    if sys.platform == "darwin":
        return [sysconfig.get_platform().replace("-", "_").replace(".", "_")]
    return []


def compatible(tag):
    """How well a wheel's tag (python-abi-platform) fits: lower is better, None for not at all."""
    py, abi, plat = tag
    major, minor = sys.version_info[:2]
    here = "cp%d%d" % (major, minor)
    plats = platform_tags()
    pys = set(py.split("."))
    abis = set(abi.split("."))
    platforms = plat.split(".")
    if "any" in platforms:
        plat_rank = len(plats)
    else:
        ranks = [plats.index(p) for p in platforms if p in plats]
        if not ranks:
            return None
        plat_rank = min(ranks)
    if here in pys and here in abis:
        return (0, plat_rank)
    if "abi3" in abis and any(p.startswith("cp3") and int(p[3:]) <= minor for p in pys if p[3:].isdigit()):
        return (1, plat_rank)
    if abis == {"none"} and (pys & {"py3", "py%d%d" % (major, minor), here}):
        return (2, plat_rank)
    return None


def parse_wheel(name):
    """Distribution, version and tags of a wheel's file name."""
    parts = name[:-4].split("-")
    if len(parts) not in (5, 6):
        return None
    return parts[0].lower().replace("_", "-"), parts[1], (parts[-3], parts[-2], parts[-1])


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main():
    if len(sys.argv) != 3:
        fail(2, "usage: unpack.py <wheel folder> <target folder>")
    wheels, target = sys.argv[1], sys.argv[2]
    try:
        with open(os.path.join(wheels, "index.json"), encoding="utf-8") as f:
            index = json.load(f)
    except (OSError, ValueError) as e:
        fail(2, "no wheel index: %s" % e)
    # The best wheel of each distribution.
    best = {}
    for wheel in index.get("wheels", []):
        parsed = parse_wheel(wheel["file"])
        if not parsed:
            continue
        rank = compatible(parsed[2])
        if rank is None:
            continue
        if parsed[0] not in best or rank < best[parsed[0]][0]:
            best[parsed[0]] = (rank, wheel)
    needed = set(d.lower() for d in index.get("distributions", []))
    missing = sorted(needed - set(best))
    if missing:
        fail(3, "no wheels for Python %d.%d on this system: %s" % (sys.version_info[0], sys.version_info[1], ", ".join(missing)))
    chosen = sorted(w["file"] for _, w in best.values())
    key = "py%d%d-%s" % (sys.version_info[0], sys.version_info[1], hashlib.sha256("\n".join(chosen).encode()).hexdigest()[:12])
    folder = os.path.join(target, key)
    if os.path.exists(os.path.join(folder, "run_esptool.py")):
        print(folder)
        return
    try:
        os.makedirs(target, exist_ok=True)
    except OSError as e:
        fail(2, "cannot create %s: %s" % (target, e))
    lock = os.path.join(target, key + ".lock")
    # Another copy of the app may be at it: wait for it (or for a stale lock to age).
    for _ in range(600):
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            os.close(fd)
            break
        except FileExistsError:
            if os.path.exists(os.path.join(folder, "run_esptool.py")):
                print(folder)
                return
            try:
                if time.time() - os.path.getmtime(lock) > 120:
                    os.remove(lock)
            except OSError:
                pass
            time.sleep(0.1)
        except OSError as e:
            fail(2, "cannot write in %s: %s" % (target, e))
    try:
        temporary = tempfile.mkdtemp(prefix=key + ".", dir=target)
        for _, wheel in best.values():
            path = os.path.join(wheels, wheel["file"])
            if sha256(path) != wheel["sha256"]:
                fail(2, "%s is damaged (its checksum does not match)" % wheel["file"])
            with zipfile.ZipFile(path) as z:
                for member in z.namelist():
                    # Nothing outside the folder.
                    if member.startswith("/") or ".." in member.split("/"):
                        fail(2, "%s has a bad path: %s" % (wheel["file"], member))
                z.extractall(temporary)
        with open(os.path.join(temporary, "run_esptool.py"), "w", encoding="utf-8") as f:
            f.write(RUNNER)
        shutil.rmtree(folder, ignore_errors=True)
        os.replace(temporary, folder)
    finally:
        try:
            os.remove(lock)
        except OSError:
            pass
    print(folder)


main()
