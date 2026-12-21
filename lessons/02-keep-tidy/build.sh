#!/usr/bin/env sh
#
# Build this lesson's app into an installable .eap package in ./build.
#
#   ./build.sh                       build for aarch64 (most cameras)
#   ARCH=armv7hf ./build.sh          build for older 32-bit cameras
#   VENDOR_ID=0123abcdef ./build.sh  your vendor ID (AXIS OS 13: from your Developer Mode app)
#   VENDOR="Your Company" ./build.sh your name or company, shown in the camera's app list
#   RUNTIME=podman ./build.sh        force Docker or Podman (default: whichever works)
#
# It runs the same two commands the lesson shows, with Docker or Podman.
# Every lesson has an identical copy of this file.

set -eu

cd "$(dirname "$0")"
ARCH=${ARCH:-aarch64}
VENDOR=${VENDOR:-}
VENDOR_ID=${VENDOR_ID:-}
RUNTIME=${RUNTIME:-}

if [ -z "$RUNTIME" ]; then
	if command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
		RUNTIME=docker
	elif command -v podman >/dev/null 2>&1; then
		RUNTIME=podman
	elif command -v docker >/dev/null 2>&1; then
		echo 'Error: Docker is installed but not running. Start Docker Desktop (or the Docker service), then try again.' >&2
		exit 1
	else
		echo 'Error: neither Docker nor Podman is available (see lesson 0)' >&2
		exit 1
	fi
fi

# The image is named after the lesson folder, e.g. acap-tutorial-01-hello-aarch64.
image="acap-tutorial-$(basename "$PWD")-$ARCH"

echo "==> Building $(basename "$PWD") for $ARCH with $RUNTIME"
# The SDK image only exists for x86-64; ARM computers run it through emulation.
"$RUNTIME" build --platform linux/amd64 \
	--build-arg ARCH="$ARCH" --build-arg VENDOR="$VENDOR" --build-arg VENDOR_ID="$VENDOR_ID" \
	--tag "$image" .

# Copy the result (/opt/app in the image) out of a temporary container.
rm -rf build
container=$("$RUNTIME" create --platform linux/amd64 "$image")
"$RUNTIME" cp "$container:/opt/app" ./build
"$RUNTIME" rm "$container" >/dev/null

echo
echo 'Package:'
ls -1 build/*.eap
