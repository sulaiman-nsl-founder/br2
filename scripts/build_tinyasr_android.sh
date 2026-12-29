#!/usr/bin/env bash
# Builds libtinyasr.so for Android arm64-v8a from pinned dkaraush/tinyasr source.
# Runs in GitHub Actions (ubuntu-latest) so no local Rust/NDK toolchain is required.
set -euo pipefail

TINYASR_REPO="https://github.com/dkaraush/tinyasr.git"
TINYASR_COMMIT="${TINYASR_COMMIT:-c2e03f26442ab2e4b9e14c3919a85eede2f86d84}"
NDK_VERSION="${NDK_VERSION:-28.2.13676358}"
API_LEVEL="${ANDROID_API_LEVEL:-29}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${REPO_ROOT}/app/android/app/src/main/jniLibs/arm64-v8a"
OUT_SO="${OUT_DIR}/libtinyasr.so"
WORK_DIR="${RUNNER_TEMP:-/tmp}/tinyasr-build"

if [[ -f "${OUT_SO}" ]]; then
  echo "Using existing ${OUT_SO}"
  exit 0
fi

if [[ -z "${ANDROID_NDK_HOME:-}" ]]; then
  ANDROID_NDK_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}/ndk/${NDK_VERSION}"
fi
TOOLCHAIN="${ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64"
CLANG="${TOOLCHAIN}/bin/aarch64-linux-android${API_LEVEL}-clang"
STRIP="${TOOLCHAIN}/bin/llvm-strip"
AR="${TOOLCHAIN}/bin/llvm-ar"

if [[ ! -x "${CLANG}" ]]; then
  echo "::error::Android NDK clang not found at ${CLANG}"
  exit 1
fi

rm -rf "${WORK_DIR}"
mkdir -p "${WORK_DIR}" "${OUT_DIR}"

echo "Cloning dkaraush/tinyasr @ ${TINYASR_COMMIT}"
git init "${WORK_DIR}"
git -C "${WORK_DIR}" remote add origin "${TINYASR_REPO}"
git -C "${WORK_DIR}" fetch --depth 1 origin "${TINYASR_COMMIT}"
git -C "${WORK_DIR}" checkout FETCH_HEAD

echo "Building libtinyasr.a (aarch64-linux-android, features: std,c-api)"
(
  cd "${WORK_DIR}"
  CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="${CLANG}" \
  CC_aarch64_linux_android="${CLANG}" \
  AR_aarch64_linux_android="${AR}" \
  cargo build --release --target aarch64-linux-android --features c-api
)

STATIC_LIB="${WORK_DIR}/target/aarch64-linux-android/release/libtinyasr.a"
if [[ ! -f "${STATIC_LIB}" ]]; then
  echo "::error::Expected static library not found: ${STATIC_LIB}"
  exit 1
fi

echo "Linking shared library -> ${OUT_SO}"
"${CLANG}" -shared -Wl,-soname,libtinyasr.so \
  -Wl,--whole-archive "${STATIC_LIB}" -Wl,--no-whole-archive \
  -o "${OUT_SO}" \
  -lc -lm -ldl -llog

"${STRIP}" --strip-unneeded "${OUT_SO}"
ls -lh "${OUT_SO}"
echo "TinyASR exported symbols (sample):"
"${TOOLCHAIN}/bin/llvm-nm" -D --defined-only "${OUT_SO}" | grep -E " (tinyasr_|tinylid_)" | head -n 20
