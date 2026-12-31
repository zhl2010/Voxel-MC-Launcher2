#!/usr/bin/env bash
# Voxel Launcher 2 —— Linux 桌面版（GTK3 + WebKit2GTK）构建脚本
# 依赖（Debian / Ubuntu）：
#   sudo apt-get install -y build-essential cmake pkg-config libgtk-3-dev libwebkit2gtk-4.1-dev libcurl4-openssl-dev libssl-dev
# 可用环境变量：BUILD_DIR（默认 build/linux-gtk）、BUILD_TYPE（默认 Release）、JOBS
set -euo pipefail
cd "$(dirname "$0")"
BUILD_DIR="${BUILD_DIR:-build/linux-gtk}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}"
APP_VERSION="${VOXEL_APP_VERSION:-2.6.1}"
case "$(uname -m)" in
  x86_64|amd64) APP_ARCH="x64" ;;
  i386|i686) APP_ARCH="x86" ;;
  aarch64|arm64) APP_ARCH="arm64" ;;
  armv7l|armv6l) APP_ARCH="arm" ;;
  *) APP_ARCH="$(uname -m)" ;;
esac
OUTPUT_NAME="voxel-$APP_VERSION-linux-$APP_ARCH"

if ! pkg-config --exists gtk+-3.0; then
  echo "[build] 缺少 GTK3 开发包：请安装 libgtk-3-dev" >&2
  exit 1
fi
if ! pkg-config --exists webkit2gtk-4.1 && ! pkg-config --exists webkit2gtk-4.0; then
  echo "[build] 缺少 WebKit2GTK 开发包：请安装 libwebkit2gtk-4.1-dev（或 4.0）" >&2
  exit 1
fi

cmake -S . -B "$BUILD_DIR" -DVOXEL_GUI=ON -DVOXEL_APP_VERSION="$APP_VERSION" -DCMAKE_BUILD_TYPE="$BUILD_TYPE"
cmake --build "$BUILD_DIR" --target voxel-launcher -j"$JOBS"
echo "[build] OK: $BUILD_DIR/$OUTPUT_NAME"
echo "[build] 运行: $BUILD_DIR/$OUTPUT_NAME"
