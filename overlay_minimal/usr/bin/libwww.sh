#!/bin/sh
# Shared Web UI header, system info, and navigation menu helpers for YaCAM admin pages

yacam_load_sysinfo() {
	if [ -f /etc/yacam.conf ]; then
		. /etc/yacam.conf
	fi

	HOSTNAME_VAL="${HOSTNAME:-}"
	if [ -z "$HOSTNAME_VAL" ] && [ -f /etc/hostname ]; then
		HOSTNAME_VAL=$(cat /etc/hostname 2>/dev/null)
	fi
	[ -z "$HOSTNAME_VAL" ] && HOSTNAME_VAL="yacam"
	HOSTNAME="$HOSTNAME_VAL"

	if [ -f /etc/MODEL ]; then
		MODEL=$(cat /etc/MODEL 2>/dev/null)
	elif [ "${WIFI_MODULE:-}" = "8189es" ]; then
		MODEL="YaCAM PAN"
	else
		MODEL="YaCAM 128 MB"
	fi

	VERSION=$(cat /etc/VERSION 2>/dev/null || echo "unknown")
	GITVERSION=$(cat /etc/GITVERSION 2>/dev/null || echo "unknown")
	BUILDDATE=$(cat /etc/BUILDDATE 2>/dev/null || echo "unknown")
	MAC=$(cat /sys/class/net/wlan0/address 2>/dev/null || echo "N/A")
	IPADDR=$(ip -4 addr show dev wlan0 2>/dev/null | awk '/inet /{sub(/\/.*/, "", $2); print $2; exit}')
	[ -z "$IPADDR" ] && IPADDR="N/A"
}

yacam_render_nav() {
	active="$1"

	if [ "$active" = "main" ]; then
		nav_main="<b>main</b>"
	else
		nav_main="<a href='/cgi-bin/config'>main</a>"
	fi

	if [ "$active" = "firmware" ]; then
		nav_fw="<b>Firmware update</b>"
	else
		nav_fw="<a href='/cgi-bin/firmware'>Firmware update</a>"
	fi

	if [ "$active" = "audio" ]; then
		nav_audio="<b>Audio playback</b>"
	else
		nav_audio="<a href='/cgi-bin/audio'>Audio playback</a>"
	fi

	if [ "$active" = "scripts" ]; then
		nav_scripts="<b>Custom scripts</b>"
	else
		nav_scripts="<a href='/cgi-bin/scripts'>Custom scripts</a>"
	fi

	printf "<p class='nav'>%s | %s | %s | %s</p>\n" "$nav_main" "$nav_fw" "$nav_audio" "$nav_scripts"
}

yacam_render_header() {
	active="$1"
	cat <<EOF
      <h1 style='margin:0 0 2px 0;'>${HOSTNAME}</h1>
      <p style='margin:0 0 10px 0;font-size:1.1em;font-weight:bold;color:#555;'>${MODEL}</p>
      <p style='margin:2px 0;font-size:0.9em;'>Version: ${VERSION}</p>
      <p style='margin:2px 0;font-size:0.9em;'>Git Version: ${GITVERSION}</p>
      <p style='margin:2px 0;font-size:0.9em;'>Build date: ${BUILDDATE}</p>
      <p style='margin:2px 0;font-size:0.9em;'>MAC Address: ${MAC}</p>
      <p style='margin:2px 0 10px 0;font-size:0.9em;'>IP Address: ${IPADDR}</p>
EOF
	yacam_render_nav "$active"
}
