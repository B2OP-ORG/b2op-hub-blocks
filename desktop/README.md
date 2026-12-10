# B2OP Hub Editor, desktop version

The editor as a native program for Linux and Windows, in C++23. It reads and writes the same
projects as the web app in the rest of this repository.

**State:** build system, packages and foundation only. The program has no window yet; it
answers `--version` and `--doctor`.

## Build

Everything below runs in this folder, `desktop/`. First fetch the libraries (the web app does
not need them):

```sh
git submodule update --init --depth 1
```

### Linux

You need CMake 3.25+, Ninja, GCC 12+, SDL3 3.2+ and libcurl:

```sh
sudo apt install cmake ninja-build g++ pkgconf libsdl3-dev libcurl4-openssl-dev   # Debian 13+, Ubuntu 26.04+
sudo pacman -S cmake ninja gcc sdl3 curl                                          # Arch
```

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
build/linux-debug/bin/b2op-hub-editor --doctor
```

If your distribution has no SDL3, add `-DB2OP_SYSTEM_DEPS=OFF` to the first command to build it
from the submodule. That needs the development packages listed in
[packaging/appimage/Containerfile](packaging/appimage/Containerfile).

### Windows with Visual Studio 2022 or newer

Install the workload *Desktop development with C++*, open *x64 Native Tools Command Prompt*, and
use the same commands with the preset `windows-msvc-debug`. The program ends up in
`build\windows-msvc-debug\bin`.

### Windows programs built on Linux

Install MinGW-w64 (`g++-mingw-w64-x86-64-posix` on Debian and Ubuntu, `mingw-w64-gcc` on Arch) and
use the preset `windows-mingw-debug`. With Wine installed, `ctest` runs the tests too; it needs a
UTF-8 locale.

### Presets and options

| Preset | |
|---|---|
| `linux-debug`, `linux-release` | |
| `linux-asan` | debug with address and undefined-behaviour sanitizers |
| `windows-msvc-debug`, `windows-msvc-release` | from a Visual Studio prompt |
| `windows-mingw-debug`, `windows-mingw-release` | on Linux or in MSYS2 |

| Option | Default | |
|---|---|---|
| `B2OP_SYSTEM_DEPS` | `ON` on Linux, `OFF` on Windows | SDL3 from the system instead of the submodule |
| `B2OP_BUNDLE_TOOLS` | `OFF` | put external programs into the package |
| `B2OP_BUILD_TESTS` | `ON` | |
| `B2OP_WERROR` | `OFF` | warnings are errors, as in CI |
| `B2OP_SANITIZE` | empty | any other sanitizers, e.g. `thread` |

## Packages

The Linux packages are built in containers, so Docker or Podman is all they need. The results are
in `build/packages/`.

| Command | Result |
|---|---|
| `packaging/appimage/build.sh` | AppImage without external programs, and its debug symbols |
| `packaging/appimage/build.sh --with-tools` | AppImage with them |
| `packaging/deb/build.sh` | `.deb` for Debian 13+ and Ubuntu 26.04+ |
| `packaging/arch/convert.sh` | Arch package, converted from the `.deb` with `debtap`. The first run downloads more than 1 GB of package lists. |
| `packaging/test-packages.sh` | installs, runs and removes all of them on clean systems |
| `cpack` in a Windows build folder | installer and zip; needs NSIS |

The `.deb` installs [udev rules](packaging/linux/70-b2op-hub.rules) that allow access to hubs over
USB. With the AppImage, copy that file to `/etc/udev/rules.d/` yourself, then run
`sudo udevadm control --reload` and plug the hub in again.

[CI](../.github/workflows/desktop.yml) builds and tests all of this, and attaches the packages to
the GitHub release when a tag `v<version>` is pushed.

## Layout

```text
cmake/          version, warnings, module helper, installed files, packages, MinGW toolchain
src/base/       foundation: results, log, paths, files, JSON, main-thread queue, processes, external programs
src/platform/   the parts of the modules that differ between Linux and Windows
src/app/        main(), command line, --doctor
tests/          one doctest program per module, and a helper that plays external programs
data/generated/ exported from the web app, never edited by hand
data/icons/     rendered by tools/generate-icons.sh
packaging/      everything about packages
third_party/    pinned submodules and their licences
```

Every folder in `src/` with a `CMakeLists.txt` is a static library made by `b2op_add_module()`
([cmake/Modules.cmake](cmake/Modules.cmake)). Public headers are in
`src/<module>/include/<module>/`; a module can include only headers of modules it lists under
`DEPENDS`.

## Rules worth knowing

- **Version:** `package.json` in the repository root, for both apps. Change it with
  `npm version <version> --no-git-tag-version`, which also updates `data/generated/`.
- **Data from the web app:** what exists only as TypeScript is exported with
  `npm run export-desktop` and committed, so that building needs no Node.js. CI fails when it is
  out of date. Stubs, guides and examples are installed directly from `src/` and `public/`.
- **Errors:** functions that can fail return `base::Result<T>`. The error carries a translation key
  for the user and a technical detail for the log.
- **Threads:** application state belongs to the main thread. Others hand work over with
  `base::MainQueue`.
- **Paths and text:** text is UTF-8 in `std::string`, paths are `std::filesystem::path`. Convert
  only with `pathToUtf8()` and `pathFromUtf8()`.
- **External programs** are started with `base::Process`, never through a shell.
- **Compilers:** GCC 12, MSVC and MinGW-w64 all have to work. `std::format` and `std::print` are
  missing from GCC 12; use `{fmt}`.
