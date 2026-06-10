# Repository Guidelines

## Project Structure & Module Organization

EdgeGestureCore is a native Windows C++ application. Source files live in `src/`, with paired `.h` and `.cpp` files for modules such as `GestureEngine`, `HidTouchpad`, `MouseSuppressor`, `Config`, `Json`, and `Actions`. `src/main.cpp` handles command-line entry, while `src/SelfTests.cpp` contains the built-in test harness. The solution and project files are `EdgeGestureCore.sln` and `EdgeGestureCore.vcxproj`. Runtime configuration is defined by the root `edge-gestures.json` template and copied into `bin\<Configuration>\` during builds. Build outputs go to `bin/`; intermediates go to `obj/`.

## Build, Test, and Development Commands

- `.\build.ps1 -Configuration Release` builds the x64 Release executable and copies `edge-gestures.json` beside it.
- `.\build.ps1 -Configuration Debug` builds the x64 Debug variant for local investigation.
- `.\bin\Release\EdgeGestureCore.exe --self-test` runs the gesture state-machine and JSON parser self-tests.
- `.\bin\Release\EdgeGestureCore.exe --diagnostic` starts the app with diagnostic logging enabled.
- `.\bin\Release\EdgeGestureCore.exe --help` lists supported runtime flags.

Builds require Visual Studio Build Tools with MSVC and the Windows SDK. The project uses C++20, Unicode, `/utf-8`, and x64-only configurations.

## Coding Style & Naming Conventions

Keep code in the existing `edge` namespace. Use 4-space indentation, K&R-style braces as shown in current files, and `#pragma once` for headers. Types use `PascalCase` (`GestureEngine`, `TouchFrame`), functions and methods use `PascalCase`, local variables and fields use `camelCase` or trailing underscores for private members (`configPath_`). Prefer standard library types and Win32 APIs already used in the codebase. Keep comments focused on non-obvious gesture, HID, or Win32 behavior.

## Testing Guidelines

Add deterministic checks to `src/SelfTests.cpp` when changing gesture state transitions, configuration parsing, or action mapping. Name tests with the `Test...` pattern and register them in `RunSelfTests()`. Run `--self-test` after each behavioral change. For hardware-facing changes, also verify the relevant diagnostic command, such as `--brightness-test`, `--volume-test`, or `--diagnostic --exit-after-ms 1000`.

## Commit & Pull Request Guidelines

Existing commits use short imperative summaries, for example `Support commented gesture configuration` and `Handle delayed corner tap clicks`. Follow that style: describe the behavior changed, not the files touched. Pull requests should include a concise problem statement, implementation notes, test results, and any hardware or Windows-version assumptions. Include screenshots or logs only when they clarify diagnostics or user-visible behavior.

## Security & Configuration Tips

Do not commit machine-specific generated files from `bin/` or `obj/`. Treat `edge-gestures.json` as the default template; document any new keys in `README.md` and keep defaults mirrored in `src/Config.h`. Avoid requiring administrator privileges or persistent driver/filter installation unless the architecture intentionally changes.
