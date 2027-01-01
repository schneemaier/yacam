#!/bin/sh
# Shared Web UI CSS, header, system info, and navigation helpers for YaCAM admin pages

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

yacam_render_css() {
	cat <<'EOF'
    <style>
      *{box-sizing:border-box;}
      body{text-align:center;font-family:verdana,sans-serif;background:#ffffff;color:#000000;margin:0;padding:8px;}
      .wrap{text-align:left;display:block;width:100%;max-width:480px;margin:0 auto;padding:6px;}
      fieldset{background:#f2f2f2;border:1px solid #ccc;border-radius:0.3rem;margin:0 0 12px 0;padding:10px;}
      fieldset legend{font-weight:bold;padding:0 6px;}
      p{margin:0.5em 0;}
      input,select{width:100%;padding:6px;font-size:0.95em;background:#ffffff;color:#000000;border:1px solid #ccc;border-radius:0.2rem;}
      input[type=checkbox],input[type=radio]{width:1em;margin-right:6px;vertical-align:-1px;}
      textarea{resize:none;width:100%;padding:6px;overflow:auto;background:#ffffff;color:#000000;border:1px solid #ccc;border-radius:0.2rem;}
      table.cfg{width:100%;border-collapse:collapse;}
      table.cfg td{padding:4px 2px;vertical-align:middle;}
      table.cfg td:first-child{white-space:nowrap;padding-right:10px;width:48%;}
      button,a.btn{display:inline-block;border:0;border-radius:0.3rem;background:#1fa3ec;color:#ffffff;line-height:2.2rem;font-size:1.0rem;width:100%;cursor:pointer;margin:4px 0;text-align:center;text-decoration:none;font-family:inherit;padding:0 10px;}
      button:hover,a.btn:hover{background:#0e70a4;}
      button.bred,a.btn.bred{background:#d43535;}
      button.bred:hover,a.btn.bred:hover{background:#931f1f;}
      button.bgrn,a.btn.bgrn{background:#47c266;}
      button.bgrn:hover,a.btn.bgrn:hover{background:#5aaf6f;}
      button.bsm,a.btn.bsm{width:auto;padding:0 9px;line-height:1.8rem;font-size:0.85rem;margin:0;}
      .grid{display:grid;grid-template-columns:1fr 1fr;gap:6px;}
      .frow{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:6px 0;border-bottom:1px solid #ddd;flex-wrap:wrap;}
      .frow:last-child{border-bottom:0;}
      .fname{word-break:break-all;flex:1 1 130px;min-width:0;font-size:0.95em;}
      .fsize{color:#666;font-size:0.85em;}
      .factions{display:flex;gap:4px;flex-shrink:0;flex-wrap:wrap;}
      .nav{margin:8px 0 12px 0;padding:6px 0;border-top:1px solid #ddd;border-bottom:1px solid #ddd;font-size:0.95em;}
      a{color:#0e70a4;text-decoration:none;}
      a:hover{text-decoration:underline;}
      pre{background:#eee;padding:8px;overflow-x:auto;font-size:0.8em;text-align:left;border-radius:0.25rem;}
      #status{min-height:1.4em;font-weight:bold;color:#0e70a4;}
      .alert-ok{background:#e6f7ea;border:1px solid #47c266;color:#1b5e20;padding:10px;border-radius:0.3rem;margin:10px 0;}
      .alert-err{background:#fdecea;border:1px solid #d43535;color:#8a1c1c;padding:10px;border-radius:0.3rem;margin:10px 0;}
    </style>
EOF
}

yacam_render_nav() {
	active="$1"

	if [ "$active" = "main" ]; then
		nav_main="<b>main</b>"
	else
		nav_main="<a href='/cgi-bin/config'>main</a>"
	fi

	if [ "$active" = "video" ]; then
		nav_video="<b>Video</b>"
	else
		nav_video="<a href='/cgi-bin/video'>Video</a>"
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

	printf "      <p class='nav'>%s | %s | %s | %s | %s</p>\n" "$nav_main" "$nav_video" "$nav_fw" "$nav_audio" "$nav_scripts"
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
      <p style='margin:2px 0 8px 0;font-size:0.9em;'>IP Address: ${IPADDR}</p>
EOF
	yacam_render_nav "$active"
}

yacam_render_flash_ui_head() {
	cat <<'EOF'
    <style>
      .wrap{max-width:480px;margin:0 auto;display:flex;flex-direction:column;}
      #flashlog{height:auto;min-height:4em;max-height:70vh;max-height:max(220px, calc(100vh - 320px));overflow-y:auto;white-space:pre-wrap;word-break:break-word;background:#111;color:#d8ffd8;font-family:monospace;font-size:0.85em;line-height:1.35;padding:10px;margin:8px 0;border:1px solid #333;border-radius:0.3rem;}
    </style>
    <script>
      var flashLines = [], flashLastMode = '';
      function u(text, mode) {
        if (mode && mode !== 'line' && flashLastMode === mode && flashLines.length > 0) {
          flashLines[flashLines.length - 1] = text;
        } else {
          flashLines.push(text);
        }
        flashLastMode = mode || 'line';
        var el = document.getElementById('flashlog');
        if (el) {
          el.textContent = flashLines.join('\n');
          el.scrollTop = el.scrollHeight;
        }
      }
      function scrollFlashBottom() {
        var el = document.getElementById('flashlog');
        if (el) el.scrollTop = el.scrollHeight;
      }
      function confirmReboot() {
        if (confirm('Reboot camera now?')) {
          window.open('/cgi-bin/camreboot', '_self');
        }
      }
    </script>
EOF
}

yacam_stream_upgrade_log() {
	awk '
	BEGIN { RS = "\r|\n"; last_mode = ""; last_key = "" }
	length($0) == 0 { next }
	$0 ~ /^[[:space:]]*%[[:space:]]+Total[[:space:]]+%[[:space:]]+Received/ { next }
	$0 ~ /^[[:space:]]*Dload[[:space:]]+Upload[[:space:]]+Total/ { next }
	{
		line = $0
		mode = "line"
		key = ""
		if (NF == 12 && $1 ~ /^[0-9]+$/ && $3 ~ /^[0-9]+$/ && $5 ~ /^[0-9]+$/) {
			if ($2 == "0" && $4 == "0") next
			if ($1 == "100" && $11 == "--:--:--") {
				line = "Downloading: " $1 "% (" $4 " / " $2 ") | " $7 "/s | " $10
			} else {
				eta = ($11 == "--:--:--") ? "..." : $11
				line = "Downloading: " $1 "% (" $4 " / " $2 ") | " $7 "/s | ETA " eta
			}
			mode = "dl"
			key = line
		} else if (line ~ /^[# =-]+[0-9]+(\.[0-9]+)?%[[:space:]]*$/) {
			mode = "dl"
			key = line
		} else if (line ~ /^[[:space:]]*Erasing blocks?:/) {
			sub(/^[[:space:]]+/, "", line)
			mode = "erase"
			if (match(line, /[0-9]+%/)) key = substr(line, RSTART, RLENGTH)
		} else if (line ~ /^[[:space:]]*Writing (data|kb):/) {
			sub(/^[[:space:]]+/, "", line)
			mode = "write"
			if (match(line, /[0-9]+%/)) key = substr(line, RSTART, RLENGTH)
		} else if (line ~ /^[[:space:]]*Verifying (data|kb):/) {
			sub(/^[[:space:]]+/, "", line)
			mode = "verify"
			if (match(line, /[0-9]+%/)) key = substr(line, RSTART, RLENGTH)
		}
		if (mode != "line" && mode == last_mode && key != "" && key == last_key) {
			next
		}
		last_mode = mode
		last_key = key
		gsub(/\\/, "\\\\", line)
		gsub(/"/, "\\\"", line)
		gsub(/</, "\\x3c", line)
		gsub(/>/, "\\x3e", line)
		printf "<script>u(\"%s\",\"%s\");</script>\n", line, mode
		fflush()
	}'
}

