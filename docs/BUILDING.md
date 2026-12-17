# Building ODDTAKE

This is a release-time source snapshot of ODDTAKE's native Windows workspace, scene helper, Python worker and installer. It excludes private development history, media, test data, runtime binaries and model files. A few diagnostic headers are kept because the desktop app compiles them in; their input fixtures are not included.

## Native Windows code

Install the Visual Studio C++ desktop toolchain and a Windows SDK that provides the C++/WinRT headers and Windows import libraries. In its **x64 Developer Command Prompt**, go to the repository root and run:

```bat
build-native.cmd
```

This builds the native desktop executable and scene-preparation helper into `build-native`. You can pass a different unused output directory as the first argument. The script does not install or run the app. It omits branded icon resources; `gui/oddtake-brand.rc` documents where those would go. The art-preview rectangles remain in source, but the preview images are not part of this source tree.

## Workers and setup

- `studio.py` is the worker entry point and `src/` contains the writing, audio, scene, and production code. Generation requires separately configured dependencies: Python 3.12 and worker packages, FFmpeg, writer/voice backends, motion models, and compatible graphics support. Some legacy paths still expect an established local model/tool workspace.
- `installer/build-setup.ps1` uses the .NET Framework C# compiler on Windows. It takes an approved release root and a JSON payload list with a relative `source`, a relative `install` destination, and a `sha256` for every approved input. Build from a read-only review of your input set; the script stages in a new destination. A public release also needs its own trusted publisher signing and verification. The installer does not manufacture the missing media/runtime dependencies.
- The source build does **not** recreate the exact GitHub installer byte for byte: art, third-party binaries, and the complete distribution inputs are separate. A complete prompt-to-video render on a fresh Windows PC has not been verified.

The root [MIT license](../LICENSE) applies to original ODDTAKE source and software documentation. See [Third-party components](../NOTICE.md) for what that does not cover.
