# How to Build This Project

The build **must** run in the **MSYS2 UCRT64** environment. Using system CMake/Ninja or a different shell will fail.

## Quick Reference

| Method | Command |
|--------|---------|
| **VS Code/Cursor** | Run task: **Build (bash/UCRT64)** (default build) |
| **PowerShell** | `.\scripts\build.ps1` |
| **MSYS2 UCRT64 bash** | `./scripts/build.sh` or `cmake --build build/ucrt64-debug -j` |

## Environment Requirements

- **MSYSTEM**: `UCRT64`
- **PATH** must include (in order): `E:\MSYS2\ucrt64\bin`, `E:\MSYS2\usr\bin`
- **CMake preset**: `ucrt64-debug` (uses UCRT64 g++, ninja from `E:/MSYS2/ucrt64/bin`)

## Configuration

- `.vscode/settings.json` – CMake env and default terminal (MSYS2 UCRT64 bash)
- `.vscode/tasks.json` – Build task uses bash with UCRT64 env
- `CMakePresets.json` – Compiler: `E:/MSYS2/ucrt64/bin/g++.exe`, Ninja: `E:/MSYS2/ucrt64/bin/ninja.exe`

## From PowerShell (without the build script)

```powershell
$env:MSYSTEM = "UCRT64"
$env:CHERE_INVOKING = "1"
$env:MSYS2_PATH_TYPE = "inherit"
$env:PATH = "E:\MSYS2\ucrt64\bin;E:\MSYS2\usr\bin;$env:PATH"
cd K:\projects\6502_robots
cmake --build build/ucrt64-debug -j
```

## Targets

- `robots6502` – main game
- `robots_sim_server` – simulation server
- `robots_admin_viewer` – admin viewer
