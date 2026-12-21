#!/usr/bin/env sh
#
# Talk to an Axis device over VAPIX with curl: install apps, start and stop
# them, read their logs and change their settings. Works the same on Linux,
# macOS and Windows (inside WSL).
#
#   export CAM=192.168.0.90 CAM_USER=root CAM_PASS=secret
#   cam.sh info
#   cam.sh allow-unsigned
#   cam.sh install build/Tutorial_Hello_1_0_0_aarch64.eap
#   cam.sh start tut_hello
#   cam.sh logs tut_hello
#   cam.sh set tut_hello Threshold 60
#
# Before each request it prints the curl command it runs (password hidden),
# so you can see the VAPIX API behind every command. CAM_QUIET=1 hides them.

set -eu

: "${CAM:?Set CAM to the camera address, for example export CAM=192.168.0.90}"
: "${CAM_USER:?Set CAM_USER to an administrator account on the camera}"
: "${CAM_PASS:?Set CAM_PASS to the password for CAM_USER}"
SCHEME=${CAM_SCHEME:-http}
BASE="$SCHEME://$CAM"

# Prints a command the way you'd type it, quoting arguments that need it.
show() {
	printf '$'
	for arg in "$@"; do
		case "$arg" in
		*[!A-Za-z0-9_./:=@%+,-]*) printf " '%s'" "$(printf '%s' "$arg" | sed "s/'/'\\\\''/g")" ;;
		*) printf ' %s' "$arg" ;;
		esac
	done
	printf '\n'
}

api() {
	# --anyauth picks Digest or Basic, whichever the camera offers.
	# -k (CAM_INSECURE=1) accepts a self-signed HTTPS certificate (development only).
	if [ "${CAM_INSECURE:-0}" = 1 ]; then
		set -- -k "$@"
	fi
	# Show the real request, so you can learn the API and run it yourself.
	# The password is hidden. CAM_QUIET=1 turns this off.
	if [ "${CAM_QUIET:-0}" != 1 ]; then
		show curl -sS --fail --anyauth -u "$CAM_USER:****" "$@" >&2
	fi
	curl -sS --fail --anyauth -u "$CAM_USER:$CAM_PASS" "$@"
}

usage() {
	sed -n '3,16p' "$0" | sed 's/^# \{0,1\}//'
	cat <<'EOF'

Commands:
  info                      camera model, AXIS OS version, chip and architecture
  devmode-info              serial number and OAK for requesting Developer Mode (AXIS OS 13)
  allow-unsigned            allow unsigned apps on AXIS OS 11 and 12 (13: use Developer Mode)
  list                      installed apps and whether they run
  install <file.eap>        upload and install a package
  start|stop|restart <app>  control an app (use the appName, e.g. cv_classify)
  remove <app>              uninstall an app
  logs <app> [lines]        recent log lines from one app (default 40)
  follow <app>              print new log lines as they arrive (Ctrl+C to stop)
  params <app>              list the app's settings
  set <app> <name> <value>  change one setting
EOF
}

usage_error() {
	usage >&2
	exit 1
}

fail() {
	echo "$1" >&2
	exit 1
}

control() {
	result=$(api "$BASE/axis-cgi/applications/control.cgi?action=$1&package=$2")
	case "$result" in
	*'Error: 4'*) result="$result (no app called '$2' is installed; use the appName from manifest.json)" ;;
	*'Error: 6'*) result="$result (it is already running)" ;;
	*'Error: 7'*) result="$result (it is not running)" ;;
	esac
	echo "$1 $2: $result"
}

logs() {
	# Keep every line that mentions the app, in any case: its own messages
	# plus what the system says about it (crashes from the kernel, restarts
	# from systemd, settings from parhand). Core dump IDs name only the camera
	# and process ID, so keep those too.
	api "$BASE/axis-cgi/admin/systemlog.cgi" | grep -i -E -- "$1|Core dump ID" || true
}

cmd=${1:-help}
[ $# -gt 0 ] && shift

case "$cmd" in
info)
	api "$BASE/axis-cgi/param.cgi?action=list&group=Brand.ProdFullName,Properties.Firmware.Version,Properties.System.Soc,Properties.System.Architecture,Properties.EmbeddedDevelopment.EmbeddedDevelopment"
	;;
devmode-info)
	# What the Developer Mode request form on axis.com asks for (AXIS OS 13+).
	echo 'Serial number:'
	api "$BASE/axis-cgi/param.cgi?action=list&group=Properties.System.SerialNumber" | sed 's/.*=/  /'
	echo 'Owner Authentication Key (OAK), keep it private:'
	api -H 'Content-Type: application/json' \
		-d '{"apiVersion":"1.0","method":"getOAK"}' \
		"$BASE/axis-cgi/oak.cgi" | sed -n 's/.*"oak" *: *"\([^"]*\)".*/  \1/p'
	echo
	echo 'The camera needs direct internet access (no proxy) to return the OAK.'
	;;
allow-unsigned)
	api "$BASE/axis-cgi/applications/config.cgi?action=set&name=AllowUnsigned&value=true"
	echo
	;;
list)
	api "$BASE/axis-cgi/applications/list.cgi" |
		grep -o '<application [^>]*>' |
		sed -E 's/.* Name="([^"]*)".* NiceName="([^"]*)".* Status="([^"]*)".*/\1  [\3]  \2/' || true
	;;
install)
	[ $# -eq 1 ] || usage_error
	[ -f "$1" ] || fail "No such file: $1"
	result=$(api -F "packfil=@$1" "$BASE/axis-cgi/applications/upload.cgi")
	case "$(printf '%s' "$result" | sed -n 's/.*Error: \([0-9]*\).*/\1/p' | head -1)" in
	2) result="$result (the package is unsigned: allow unsigned apps on AXIS OS 11 and 12, or turn on Developer Mode on AXIS OS 13)" ;;
	5) result="$result (the package doesn't fit this camera: check the architecture and AXIS OS version with cam.sh info)" ;;
	10) result="$result (unspecified error: check the architecture with cam.sh info, and the camera's log with cam.sh logs)" ;;
	27) result="$result (an app with the same appName but another vendorId is installed; remove it first with: cam.sh remove <appName>)" ;;
	29) result="$result (the manifest.json in the package is not valid)" ;;
	53) result="$result (the app's vendorId doesn't match Developer Mode: set VENDOR_ID in camera.env and build again)" ;;
	54) result="$result (Developer Mode doesn't allow something in this app's manifest)" ;;
	esac
	echo "install $(basename "$1"): $result"
	case "$result" in OK*) ;; *) exit 1 ;; esac
	;;
start | stop | restart | remove)
	[ $# -eq 1 ] || usage_error
	control "$cmd" "$1"
	;;
logs)
	[ $# -ge 1 ] || usage_error
	logs "$1" | tail -n "${2:-40}"
	;;
follow)
	[ $# -eq 1 ] || usage_error
	seen=''
	while true; do
		current=$(logs "$1")
		CAM_QUIET=1 # the request is the same every time: show it once
		if [ -n "$seen" ]; then
			printf '%s\n' "$current" | grep -vxF -- "$seen" || true
		else
			printf '%s\n' "$current" | tail -n 20
		fi
		seen=$current
		sleep 2
	done
	;;
params)
	[ $# -eq 1 ] || usage_error
	api "$BASE/axis-cgi/param.cgi?action=list&group=root.$1"
	;;
set)
	[ $# -eq 3 ] || usage_error
	api --get --data-urlencode "root.$1.$2=$3" "$BASE/axis-cgi/param.cgi?action=update"
	echo
	;;
help | -h | --help)
	usage
	;;
*)
	echo "Unknown command: $cmd" >&2
	usage >&2
	exit 1
	;;
esac
