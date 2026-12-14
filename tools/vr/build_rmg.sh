#!/usr/bin/env bash
#
# Builds RMG (ext/RMG) against this repository's mupen64plus-core.
#
# Run from an MSYS2 UCRT64 shell (C:\msys64\ucrt64.exe):
#   tools/vr/build_rmg.sh [Release|RelWithDebInfo|Debug] [VR: ON|OFF]
#
# Output: ext/RMG/Bin/<config>/RMG.exe
#
set -e

config="${1:-Release}"
vr="${2:-ON}"

repo_dir="$(cd "$(dirname "$0")/../.." && pwd -W)"   # Windows-style path for the native cmake
rmg_dir="$repo_dir/ext/RMG"
build_dir="$rmg_dir/Build/$config"

if [ ! -d "$rmg_dir" ]; then
    echo "RMG not found in $rmg_dir: clone the VR branch there first:" >&2
    echo "  git clone -b openxr-work https://github.com/iChris4/RMG-VR.git ext/RMG" >&2
    exit 1
fi

# Netplay needs SDL3_net, which is optional for VR work.
netplay=OFF
if pkg-config --exists sdl3-net 2>/dev/null; then
    netplay=ON
fi

cmake -S "$rmg_dir" -B "$build_dir" -G "MSYS Makefiles" \
    -DCMAKE_BUILD_TYPE="$config" \
    -DPORTABLE_INSTALL=ON \
    -DUPDATER=OFF \
    -DNETPLAY="$netplay" \
    -DM64P_CORE_DIR="$repo_dir" \
    -DM64P_VR="$vr"

cmake --build "$build_dir" --parallel "$(nproc)"

install_args=(--prefix="$rmg_dir")
if [ "$config" = "Release" ]; then
    install_args+=(--strip)
fi
cmake --install "$build_dir" "${install_args[@]}"
cmake --build "$build_dir" --target=bundle_dependencies

# The core opens the OpenXR loader at run time, so the bundler cannot see it.
if [ "$vr" = "ON" ]; then
    cp -u "$(dirname "$(command -v gcc)")/libopenxr_loader.dll" "$rmg_dir/Bin/$config/"
fi

# Keep config, saves and caches next to the executable instead of %APPDATA%\RMG.
touch "$rmg_dir/Bin/$config/portable.txt"

echo "Built $rmg_dir/Bin/$config/RMG.exe (VR=$vr, netplay=$netplay)"
