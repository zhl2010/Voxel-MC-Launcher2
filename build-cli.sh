#!/usr/bin/env bash
# 构建命令行版启动器（Linux / macOS 通用）
# 用法：bash build-cli.sh
set -euo pipefail
cd "$(dirname "$0")"

build_dir="build/posix"
app_version="${VOXEL_APP_VERSION:-2.6.1}"
case "$(uname -s)" in
  Darwin) app_os="macos" ;;
  MINGW*|MSYS*|CYGWIN*) app_os="windows" ;;
  *) app_os="linux" ;;
esac
case "$(uname -m)" in
  x86_64|amd64) app_arch="x64" ;;
  i386|i686) app_arch="x86" ;;
  aarch64|arm64) app_arch="arm64" ;;
  armv7l|armv6l) app_arch="arm" ;;
  *) app_arch="$(uname -m)" ;;
esac
output_name="voxel-cli-$app_version-$app_os-$app_arch"
args=(-DVOXEL_GUI=OFF -DVOXEL_APP_VERSION="$app_version" -DCMAKE_BUILD_TYPE=Release)

# macOS 自带的是 LibreSSL 和旧版 curl 头文件，优先用 Homebrew 的 openssl@3 / curl
if [ "$(uname)" = "Darwin" ]; then
  if command -v brew >/dev/null 2>&1; then
    prefix="$(brew --prefix)"
    args+=(-DCMAKE_PREFIX_PATH="${prefix}/opt/curl;${prefix}/opt/openssl@3")
  fi
fi

cmake -S . -B "$build_dir" "${args[@]}"
cmake --build "$build_dir" --target voxel-cli --parallel

"$build_dir/$output_name" --version
