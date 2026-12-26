#!/usr/bin/env bash
# Voxel Launcher 2 —— macOS 桌面版（Cocoa + WKWebView）构建脚本
# 环境：macOS 11+、Xcode Command Line Tools（clang / Objective-C++ / ARC）、CMake ≥ 3.16。
# voxel-core 在 macOS 上使用 libcurl + OpenSSL，可用 Homebrew 安装：brew install cmake curl openssl@3
# 可用环境变量：BUILD_DIR（默认 build/macos）、BUILD_TYPE（默认 Release）、JOBS
set -euo pipefail
cd "$(dirname "$0")"
if [ "$(uname -s)" != "Darwin" ]; then
  echo "[build] 此脚本只能在 macOS 上运行（Cocoa / WKWebView 由系统 SDK 提供）" >&2
  exit 1
fi
BUILD_DIR="${BUILD_DIR:-build/macos}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 2)}"

cmake -S . -B "$BUILD_DIR" -DVOXEL_GUI=ON -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" --target voxel-launcher-macos -j"$JOBS"
APP="$BUILD_DIR/voxel-launcher-macos.app"
if [ -d "$BUILD_DIR/$BUILD_TYPE/voxel-launcher-macos.app" ]; then APP="$BUILD_DIR/$BUILD_TYPE/voxel-launcher-macos.app"; fi
echo "[build] OK: $APP"
echo "[build] 运行: open \"$APP\""
