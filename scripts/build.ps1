# Build script - must run in UCRT64 environment (same as .vscode/tasks.json)
# Uses MSYS2 UCRT64 cmake, ninja, and g++ from E:\MSYS2\ucrt64\bin
$env:MSYSTEM = "UCRT64"
$env:CHERE_INVOKING = "1"
$env:MSYS2_PATH_TYPE = "inherit"
$env:PATH = "E:\MSYS2\ucrt64\bin;E:\MSYS2\usr\bin;$env:PATH"

Set-Location $PSScriptRoot\..
cmake --build build/ucrt64-debug -j @args
