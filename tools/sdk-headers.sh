#!/usr/bin/env sh
#
# Copy the ACAP SDK's header files out of the SDK image into .sdk/<arch>/ in
# this repository, so your editor and AI assistant can read the real APIs.
#
#   tools/sdk-headers.sh                  aarch64 headers (most cameras)
#   ARCH=armv7hf tools/sdk-headers.sh     headers for older 32-bit cameras
#   RUNTIME=podman tools/sdk-headers.sh   force Docker or Podman
#
# Nothing is installed on your computer: the headers land in .sdk/, which Git
# ignores. Run it again after changing SDK_VERSION. Foundations lesson 6 explains it.

set -eu

cd "$(dirname "$0")/.."
ARCH=${ARCH:-aarch64}
SDK_VERSION=${SDK_VERSION:-12.10.0}
RUNTIME=${RUNTIME:-}

if [ -z "$RUNTIME" ]; then
	if command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1; then
		RUNTIME=docker
	elif command -v podman >/dev/null 2>&1; then
		RUNTIME=podman
	else
		echo 'Error: neither Docker nor Podman is available (see lesson 0)' >&2
		exit 1
	fi
fi

image="docker.io/axisecp/acap-native-sdk:$SDK_VERSION-$ARCH-ubuntu24.04"
sysroot="/opt/axis/acapsdk/sysroots/$ARCH/usr"
dest=".sdk/$ARCH"

echo "==> Copying SDK $SDK_VERSION headers for $ARCH into $dest with $RUNTIME"
# The SDK files are read-only; make them writable so an old copy can be removed.
[ -d "$dest" ] && chmod -R u+w "$dest"
rm -rf "$dest"
mkdir -p "$dest"
# Inside the SDK image: copy the compiler's own headers (stddef.h, stdarg.h and
# a few more) next to the SDK's, and save the macros the compiler defines by
# itself (such as __aarch64__) in gcc-include/predefined.h. Then tar packs it
# all and streams it out.
# Boost and TensorFlow are skipped: they are large (over 200 MB) and the lessons
# don't use them.
"$RUNTIME" run --rm --platform linux/amd64 "$image" sh -c '
	set -e
	. /opt/axis/acapsdk/environment-setup* >/dev/null
	cp -r "$($CC -print-file-name=include)" /tmp/gcc-include
	$CC -dM -E - </dev/null >/tmp/gcc-include/predefined.h
	tar -cf - --exclude=include/boost --exclude=include/tensorflow \
		-C "'"$sysroot"'" include lib/glib-2.0/include -C /tmp gcc-include' |
	tar -C "$dest" -xf - || true
# Check the result: some versions of tar don't fail on an empty stream.
if [ ! -f "$dest/include/glib-2.0/glib.h" ] || [ ! -f "$dest/gcc-include/predefined.h" ]; then
	echo "Error: could not copy the headers out of the SDK image; see the $RUNTIME message above." >&2
	exit 1
fi
chmod -R u+w "$dest"

echo "$SDK_VERSION" >"$dest/SDK_VERSION"
echo "Done: $(find "$dest" -type f | wc -l | tr -d ' ') files in $dest"
