#!/usr/bin/env bash
#
# Device-test the lesson packages: install each one on real cameras, run it,
# and check that it does what its lesson says. Writes device-tests.json in the
# format ../acap-sign.sh expects before it publishes a release.
#
#   tools/devtest.sh out/ CAM1 [CAM2 ...]
#
# Each CAM is user:password@address, optionally https://user:password@address.
# The apps use the SD card with their default settings; lesson 3 only reads the
# camera's recordings.
# Packages for an architecture none of the cameras has are recorded as built
# but not device-tested (static_only).

set -uo pipefail
export CAM_QUIET=1 # cam.sh: no request echo in test output

[ $# -ge 2 ] || {
	sed -n '3,12p' "$0" | sed 's/^# \{0,1\}//'
	exit 1
}
DIR=$1
shift
CAMS=("$@")
FAILURES=()
DEVICES='[]'

sha256_of() { shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1 || sha256sum "$1" | cut -d' ' -f1; }

check() {
	local label=$1
	shift
	if "$@"; then
		echo "    ok   $label"
	else
		echo "    FAIL $label"
		FAILURES+=("$CAM_NAME: $label")
	fi
}

camera() {
	local spec=$1 scheme=http
	case "$spec" in https://*)
		scheme=https
		spec=${spec#https://}
		;;
	esac
	export CAM_SCHEME=$scheme CAM_INSECURE=1
	export CAM_USER=${spec%%:*}
	local rest=${spec#*:}
	export CAM_PASS=${rest%@*} CAM=${rest##*@}
}

cam() { "$(dirname "$0")/cam.sh" "$@"; }
api() {
	local p=$1
	shift
	curl -sk --anyauth -u "$CAM_USER:$CAM_PASS" "$@" "$CAM_SCHEME://$CAM$p"
}

# The app's own log lines, newest last.
app_log() { cam logs "$1" 2000 | grep -F "$1["; }

# Remembers the app's newest log line, so log_has only looks at what comes after.
mark_log() { MARK=$(app_log "$1" | tail -1); }

# Waits up to $3 seconds for a new line of the app's log to match $2.
log_has() {
	local app=$1 pattern=$2 wait=${3:-20} i
	for ((i = 0; i < wait; i += 3)); do
		app_log "$app" | awk -v mark="$MARK" 'mark == "" || seen { print } $0 == mark { seen = 1 }' |
			grep -q -- "$pattern" && return 0
		sleep 3
	done
	return 1
}

# True when the camera lists an event declared by app $1.
event_declared() {
	api /vapix/services -H 'Content-Type: application/soap+xml' \
		-d '<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope"><s:Body><GetEventInstances xmlns="http://www.axis.com/vapix/ws/event1"/></s:Body></s:Envelope>' |
		grep -q "<$1"
}

tested_archs=()
for spec in "${CAMS[@]}"; do
	camera "$spec"
	info=$(cam info) || {
		FAILURES+=("$CAM: cannot reach the camera")
		continue
	}
	arch=$(sed -n 's/.*Architecture=//p' <<<"$info")
	model=$(sed -n 's/.*ProdFullName=//p' <<<"$info")
	firmware=$(sed -n 's/.*Firmware.Version=//p' <<<"$info")
	soc=$(sed -n 's/.*Soc=//p' <<<"$info")
	CAM_NAME="$model ($soc, AXIS OS $firmware)"
	tested_archs+=("$arch")
	echo "== $CAM_NAME"

	for eap in "$DIR"/*_"$arch".eap; do
		[ -f "$eap" ] || continue
		app=$(tar xzf "$eap" -O manifest.json | sed -n 's/.*"appName": *"\([^"]*\)".*/\1/p' | head -1)
		echo "  -- $(basename "$eap") ($app)"
		# A copy with other vendor details can't be upgraded in place.
		cam remove "$app" >/dev/null 2>&1
		mark_log "$app"
		check installs sh -c "'$(dirname "$0")/cam.sh' install '$eap' | grep -q ': OK'"
		check starts sh -c "'$(dirname "$0")/cam.sh' start '$app' | grep -q ': OK'"
		case "$app" in
		sto_files)
			check 'gets a folder on the disk' log_has sto_files 'Our folder is '
			check 'writes a line' log_has sto_files 'Wrote line'
			;;
		sto_tidy)
			check 'gets a folder on the disk' log_has sto_tidy 'Our folder is '
			;;
		sto_recordings)
			check 'gets a folder on the disk' log_has sto_recordings 'Our folder is '
			check 'reads the list of recordings' log_has sto_recordings 'ecording'
			;;
		esac
		# Files stay on the disk when an app is removed: let it delete them.
		cam set "$app" KeepFiles no >/dev/null 2>&1
		cam stop "$app" >/dev/null 2>&1
	done
	DEVICES=$(jq --arg m "$model" --arg s "$soc" --arg f "$firmware" --arg a "$arch" \
		'. + [{model: $m, soc: $s, firmware: $f, arch: $a}]' <<<"$DEVICES")
done

static_only=()
for eap in "$DIR"/*.eap; do
	arch=${eap%.eap}
	arch=${arch##*_}
	[[ " ${tested_archs[*]} " == *" $arch "* ]] || static_only+=("$(basename "$eap")")
done

packages=$(for f in "$DIR"/*.eap; do jq -n --arg n "$(basename "$f")" --arg s "$(sha256_of "$f")" '{name: $n, sha256: $s}'; done | jq -s .)
failures=$(printf '%s\n' "${FAILURES[@]+"${FAILURES[@]}"}" | jq -R . | jq -s 'map(select(length > 0))')
jq -n --argjson packages "$packages" --argjson devices "$DEVICES" --argjson failures "$failures" \
	--arg static "${static_only[*]+"no test device for: ${static_only[*]}"}" \
	--arg at "$(date -u +%FT%TZ)" --arg host "$(hostname)" \
	'{repo: "Axis_ACAP_Tutorial_Storage", passed: ($failures | length == 0), tested_at: $at, host: $host,
	  packages: $packages, devices: $devices, failures: $failures, static_only: $static}' >"$DIR/device-tests.json"

echo
if [ ${#FAILURES[@]} -eq 0 ]; then
	echo "PASSED: $DIR/device-tests.json"
else
	printf 'FAILED:\n'
	printf '  %s\n' "${FAILURES[@]}"
	exit 1
fi
