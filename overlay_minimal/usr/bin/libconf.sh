#!/bin/sh
# Shared helper functions for safe CGI parameter parsing and yacam.conf updates

# Return 0 if URL-encoded form/query string contains exact key, 1 otherwise
has_form_param() {
	printf '%s' "$1" | awk -v key="$2" -F'&' '
		BEGIN { found = 0 }
		{
			for (i = 1; i <= NF; i++) {
				eq = index($i, "=")
				if (eq > 0 && substr($i, 1, eq - 1) == key) {
					found = 1
					exit
				}
			}
		}
		END { exit (found ? 0 : 1) }
	'
}

# Extract and URL-decode a single parameter by exact name from URL-encoded data
get_form_param() {
	raw_val=$(printf '%s' "$1" | awk -v key="$2" -F'&' '{
		for (i = 1; i <= NF; i++) {
			eq = index($i, "=")
			if (eq > 0 && substr($i, 1, eq - 1) == key) {
				print substr($i, eq + 1)
				exit
			}
		}
	}')
	if [ -n "$raw_val" ]; then
		httpd -d "$raw_val" | tr -d '\r\n'
	fi
}

# Safely update or append KEY=VALUE in a shell-sourced config file (e.g. /etc/yacam.conf)
# Usage: set_conf_value <file> <key> <value> [quoted: 1|0]
set_conf_value() {
	conf_file="$1"
	conf_key="$2"
	conf_val=$(printf '%s' "$3" | tr -d '\r\n')
	conf_quoted="${4:-0}"

	if [ "$conf_quoted" = "1" ]; then
		# Escape backslash, double quote, dollar sign, and backtick for double-quoted sh assignment
		escaped_val=$(printf '%s' "$conf_val" | awk '{
			gsub(/\\/, "\\\\")
			gsub(/"/, "\\\"")
			gsub(/\$/, "\\$")
			gsub(/`/, "\\`")
			printf "%s", $0
		}')
		new_line="${conf_key}=\"${escaped_val}\""
	else
		new_line="${conf_key}=${conf_val}"
	fi

	tmp_file="/tmp/yacam_conf.$$.tmp"
	CONF_REPL="$new_line" awk -v key="$conf_key" '
		BEGIN { updated = 0; prefix = key "="; plen = length(prefix); repl = ENVIRON["CONF_REPL"] }
		{
			if (!updated && substr($0, 1, plen) == prefix) {
				print repl
				updated = 1
			} else {
				print $0
			}
		}
		END {
			if (!updated) {
				print repl
			}
		}
	' "$conf_file" > "$tmp_file" && cat "$tmp_file" > "$conf_file"
	rm -f "$tmp_file"
}
