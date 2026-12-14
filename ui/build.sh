#!/bin/sh
# Build the C core as a shared library, then the Avalonia front end, then run the headless tests.
# Telemetry is off for the .NET CLI and for Avalonia's build tasks.
set -eu
export DOTNET_CLI_TELEMETRY_OPTOUT=1 AVALONIA_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
root=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$root" -B "$root/build-linux" -DCMAKE_BUILD_TYPE=Release
cmake --build "$root/build-linux" --target erpcore
dotnet build "$root/ui/NativeErp.sln" -c Release
# Engine tests need a running document engine (scripts/docserver.sh start) and ERP_ENGINE_URL.
dotnet test "$root/ui/NativeErp.Ui.Tests" -c Release --no-build --filter "Category!=Engine"
