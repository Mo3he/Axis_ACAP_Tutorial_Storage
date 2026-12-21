#!/usr/bin/env sh
#
# Build every lesson for both architectures and collect the packages in ./out.
# For maintainers (releases and CI); learners use ./build.sh inside a lesson.
#
#   ./build-all.sh                     aarch64 and armv7hf
#   ARCHES=aarch64 ./build-all.sh      one architecture
#
# RUNTIME, VENDOR and VENDOR_ID are passed on to each lesson's build.sh.
# Release packages are built with the maintainer's vendor details:
#
#   VENDOR='<maintainer vendor>' VENDOR_ID=<maintainer vendorId> ./build-all.sh

set -eu

cd "$(dirname "$0")"
ARCHES=${ARCHES:-'aarch64 armv7hf'}

# Every lesson ships an identical build.sh; catch copies that drifted.
scripts=$(ls lessons/*/build.sh)
reference=$(echo "$scripts" | head -1)
for script in $scripts; do
	cmp -s "$reference" "$script" || {
		echo "Error: $script differs from $reference" >&2
		exit 1
	}
done

rm -rf out
mkdir -p out
for script in $scripts; do
	for arch in $ARCHES; do
		ARCH=$arch "$script"
		cp "$(dirname "$script")"/build/*.eap out/
	done
done

echo
echo 'Packages in ./out:'
ls -1 out
