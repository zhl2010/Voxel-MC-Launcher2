#!/usr/bin/env bash
# 构建命令行版启动器（Linux / macOS 通用）
# 用法：bash build-cli.sh
set -euo pipefail
cd "$(dirname "$0")"

build_dir="build/posix"
args=(-DVOXEL_GUI=OFF -DCMAKE_BUILD_TYPE=Release)

# Termux（安卓）：依赖用 pkg install clang cmake libcurl openssl 装，
# 前缀是 $PREFIX，直接告诉 CMake，省得它去 /usr 找不到 curl 与 openssl。
if [ -n "${TERMUX_VERSION:-}" ] || printf '%s' "${PREFIX:-}" | grep -q com.termux; then
  args+=(-DCMAKE_PREFIX_PATH="${PREFIX}")
fi

# macOS 自带的是 LibreSSL 和旧版 curl 头文件，优先用 Homebrew 的 openssl@3 / curl
if [ "$(uname)" = "Darwin" ]; then
  if command -v brew >/dev/null 2>&1; then
    prefix="$(brew --prefix)"
    args+=(-DCMAKE_PREFIX_PATH="${prefix}/opt/curl;${prefix}/opt/openssl@3")
  fi
fi

cmake -S . -B "$build_dir" "${args[@]}"
cmake --build "$build_dir" --target voxel-cli --parallel

"$build_dir/voxel-cli" --version
