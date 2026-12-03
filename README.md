# OffHanger WoT Offline Vehicle Editor

Made by OpenAI

A vehicle editor for offline World of Tanks of OffHangar.

## Feature

1. Edit vehicle stats.

2. Edit your save. Send vehicle or modify your currency.

## Build requirement

1. Windows x64。
2. Visual Studio 2026 with C++ desktop workload
3. Windows SDK 10.0.26100 or higher version
4. CMake 4.2 or higher version

## Build

In root directory

```powershell
cmake --workflow --preset release
cmake --workflow --preset debug
```

## Test

In root directory

```batch
ctest --preset release
ctest --preset debug
```

Savegame

```batch
bin\Release\OffHangerWoTOfflineVehicleEditorTests.exe "D:\Games\WoT" "D:\SaveCopies\account.dat"
```
