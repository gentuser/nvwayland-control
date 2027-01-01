#!/usr/bin/env bash
# Build an amd64 .deb for Ubuntu/Debian from the CMake install rules.
# Usage: ./scripts/build-deb.sh [version]   (default: version from CMakeLists.txt)
set -euo pipefail

cd "$(dirname "$0")/.."

VERSION="${1:-$(grep -m1 '^project(' CMakeLists.txt | sed -E 's/.*VERSION ([0-9.]+).*/\1/')}"
ARCH="${ARCH:-amd64}"
BUILD_DIR="build-deb"
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT

cmake -B "$BUILD_DIR" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build "$BUILD_DIR" -j"$(nproc)"
DESTDIR="$STAGE" cmake --install "$BUILD_DIR" --prefix /usr

mkdir -p "$STAGE/DEBIAN"
cat > "$STAGE/DEBIAN/control" <<EOF
Package: nvwayland-control
Version: $VERSION
Section: utils
Priority: optional
Architecture: $ARCH
Maintainer: $(git config user.name) <$(git config user.email)>
Depends: libc6 (>= 2.17), libqt6core6t64, libqt6dbus6, libqt6gui6, libqt6opengl6, libqt6openglwidgets6, libqt6widgets6, libqt6charts6
Recommends: polkitd, libkscreen-bin, libkf6config-bin
Description: NVIDIA GPU control for KDE Plasma 6 / Wayland
 Lightweight native C++20 / Qt6 desktop utility for monitoring and
 controlling NVIDIA GPUs on Linux Wayland, without legacy X11
 nvidia-settings. Talks directly to NVML (libnvidia-ml.so) and
 sysfs to expose telemetry, fan curves, clock offsets and
 performance modes, plus KDE display / Night Light settings.
 Requires an NVIDIA proprietary driver (which provides
 libnvidia-ml.so.1). Display and Night Light pages degrade
 gracefully when kscreen-doctor / kwriteconfig6 are absent;
 write operations use pkexec (polkit) for elevation.
EOF

OUT="nvwayland-control_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$STAGE" "$OUT"
echo "Built $OUT"
dpkg-deb --info "$OUT"
