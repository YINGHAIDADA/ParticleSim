#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_TYPE="${BUILD_TYPE:-Debug}"
CLEAN_MODE="none"
RUN_AFTER_BUILD=0
EXTRA_CMAKE_ARGS=()

usage() {
    cat <<'EOF'
用法: ./build.sh [选项] [-- 额外 CMake 参数]

选项:
  -d, --debug       构建 Debug 版本（默认，内部开启 -O2 保证 60fps）
  -r, --release     构建 Release 版本
  -c, --clean       清理构建产物但保留 _deps 第三方源码缓存
      --clean-all   彻底删除整个构建目录（包含 _deps）
      --run         编译完成后直接启动 ParticleSim
  -h, --help        显示本帮助信息

环境变量（可选）:
  VULKAN_SDK        指定 Vulkan SDK 路径（未设置时在 macOS/Linux 下自动探测）
  CC / CXX          指定 C / C++ 编译器
  CMAKE             指定 cmake 可执行文件
  BUILD_DIR         覆盖构建目录（默认 output/<平台>-<配置>，如 output/macOS-debug）
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        -d|--debug)
            BUILD_TYPE="Debug"
            shift
            ;;
        -r|--release)
            BUILD_TYPE="Release"
            shift
            ;;
        -c|--clean)
            CLEAN_MODE="keep_deps"
            shift
            ;;
        --clean-all)
            CLEAN_MODE="all"
            shift
            ;;
        --run)
            RUN_AFTER_BUILD=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        --)
            shift
            EXTRA_CMAKE_ARGS+=("$@")
            break
            ;;
        *)
            EXTRA_CMAKE_ARGS+=("$1")
            shift
            ;;
    esac
done

CMAKE_BIN="${CMAKE:-cmake}"
if ! command -v "$CMAKE_BIN" >/dev/null 2>&1; then
    echo "错误: 未找到 cmake，请先安装 CMake (>= 3.21)。" >&2
    exit 1
fi

case "$(uname -s)" in
    Darwin) OS_TAG="macOS" ;;
    Linux)  OS_TAG="linux" ;;
    *)      OS_TAG="build" ;;
esac

BUILD_LOWER="$(printf '%s' "$BUILD_TYPE" | tr '[:upper:]' '[:lower:]')"
BUILD_DIR="${BUILD_DIR:-${SCRIPT_DIR}/output/${OS_TAG}-${BUILD_LOWER}}"

# macOS 下若未显式导出 VULKAN_SDK，则尝试探测 ~/VulkanSDK/<version>/macOS
if [[ -z "${VULKAN_SDK:-}" && "$OS_TAG" == "macOS" && -d "${HOME}/VulkanSDK" ]]; then
    LATEST_SDK="$(find "${HOME}/VulkanSDK" -mindepth 2 -maxdepth 2 -type d -name macOS 2>/dev/null | sort -V | tail -n 1 || true)"
    if [[ -n "$LATEST_SDK" ]]; then
        export VULKAN_SDK="$LATEST_SDK"
    fi
fi

if [[ "$CLEAN_MODE" == "all" && -d "$BUILD_DIR" ]]; then
    echo "==> 删除整个构建目录: $BUILD_DIR"
    rm -rf "$BUILD_DIR"
elif [[ "$CLEAN_MODE" == "keep_deps" && -d "$BUILD_DIR" ]]; then
    echo "==> 清理构建产物（保留 _deps 缓存）: $BUILD_DIR"
    find "$BUILD_DIR" -mindepth 1 -maxdepth 1 ! -name '_deps' -exec rm -rf {} +
fi

GENERATOR_ARGS=()
if [[ ! -f "${BUILD_DIR}/CMakeCache.txt" ]]; then
    if command -v ninja >/dev/null 2>&1; then
        GENERATOR_ARGS=(-G Ninja)
    fi
fi

echo "==> 配置项目 (${OS_TAG} / ${BUILD_TYPE})"
if [[ -n "${VULKAN_SDK:-}" ]]; then
    echo "    VULKAN_SDK: ${VULKAN_SDK}"
fi

"$CMAKE_BIN" \
    -S "$SCRIPT_DIR" \
    -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    ${GENERATOR_ARGS[@]+"${GENERATOR_ARGS[@]}"} \
    ${EXTRA_CMAKE_ARGS[@]+"${EXTRA_CMAKE_ARGS[@]}"}

echo "==> 编译 ParticleSim"
"$CMAKE_BIN" --build "$BUILD_DIR" --parallel

EXE_PATH="${BUILD_DIR}/ParticleSim"
echo "==> 构建完成: ${EXE_PATH}"

if [[ "$RUN_AFTER_BUILD" -eq 1 ]]; then
    exec "$EXE_PATH"
fi
