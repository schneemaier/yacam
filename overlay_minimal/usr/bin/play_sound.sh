#!/bin/sh
# play_sound.sh - Unified CLI/API helper for YaCAM speaker audio playback
#
# Usage:
#   play_sound.sh chime <boot|wifi|ap|ok|ding|alert|beep> [volume]
#   play_sound.sh event <boot|wifi|ap|ok|ding|alert|beep>
#   play_sound.sh tone <freq_hz> <duration_ms> [volume]
#   play_sound.sh file <path> [volume]
#   play_sound.sh url <http://...|https://...> [volume]
#   play_sound.sh stop

set -e

if [ -f /etc/yacam.conf ]; then
	. /etc/yacam.conf
fi

VOL_DEFAULT="${SPEAKER_VOLUME:-70}"
EVENT_ENABLED="${ENABLE_EVENT_SOUNDS:-1}"

validate_vol() {
	v="$1"
	case "$v" in
		''|*[!0-9]*)
			echo "$VOL_DEFAULT"
			return
			;;
	esac
	if [ "$v" -lt 0 ]; then
		v=0
	elif [ "$v" -gt 100 ]; then
		v=100
	fi
	echo "$v"
}

is_wav_file() {
	f="$1"
	magic=$(dd if="$f" bs=1 count=4 2>/dev/null)
	wave=$(dd if="$f" bs=1 skip=8 count=4 2>/dev/null)
	[ "$magic" = "RIFF" ] && [ "$wave" = "WAVE" ]
}

play_local_file() {
	path="$1"
	vol=$(validate_vol "${2:-$VOL_DEFAULT}")

	if [ ! -f "$path" ] || [ ! -s "$path" ]; then
		echo "Audio file not found or empty: $path" >&2
		return 1
	fi
	if [ "$vol" = "0" ]; then
		return 0
	fi

	if is_wav_file "$path"; then
		/usr/bin/audioplay -i -v "$vol" "$path"
		return $?
	fi

	if [ -x /usr/bin/ffmpeg ]; then
		ERR_LOG="/tmp/yacam_ffmpeg_err_$$.log"
		/usr/bin/ffmpeg -nostdin -hide_banner -loglevel error -i "$path" \
			-vn -f s16le -acodec pcm_s16le -ac 1 -ar 16000 pipe:1 2>"$ERR_LOG" \
			| /usr/bin/audioplay -i -v "$vol" --raw -r 16000 -c 1 -f s16le -
		rc=$?
		if [ -s "$ERR_LOG" ]; then
			logger -t play_sound "$(cat "$ERR_LOG")" 2>/dev/null || cat "$ERR_LOG" >&2
		fi
		rm -f "$ERR_LOG"
		return $rc
	fi

	echo "Unsupported non-WAV audio format and ffmpeg not available" >&2
	return 1
}

CMD="${1:-}"
case "$CMD" in
	chime)
		NAME="${2:-ding}"
		VOL=$(validate_vol "${3:-$VOL_DEFAULT}")
		if [ "$VOL" = "0" ]; then
			exit 0
		fi
		exec /usr/bin/audioplay -i -v "$VOL" --chime "$NAME"
		;;
	event)
		if [ "$EVENT_ENABLED" != "1" ]; then
			exit 0
		fi
		NAME="${2:-boot}"
		VOL=$(validate_vol "$VOL_DEFAULT")
		if [ "$VOL" = "0" ]; then
			exit 0
		fi
		exec /usr/bin/audioplay -v "$VOL" --chime "$NAME"
		;;
	tone)
		FREQ="${2:-880}"
		MS="${3:-200}"
		VOL=$(validate_vol "${4:-$VOL_DEFAULT}")
		if [ "$VOL" = "0" ]; then
			exit 0
		fi
		exec /usr/bin/audioplay -i -v "$VOL" --tone "$FREQ" "$MS"
		;;
	file)
		PATH_ARG="${2:-}"
		VOL="${3:-$VOL_DEFAULT}"
		play_local_file "$PATH_ARG" "$VOL"
		;;
	url)
		URL_ARG="${2:-}"
		VOL=$(validate_vol "${3:-$VOL_DEFAULT}")
		case "$URL_ARG" in
			http://*|https://*)
				;;
			*)
				echo "URL must start with http:// or https://" >&2
				exit 1
				;;
		esac
		if [ "$VOL" = "0" ]; then
			exit 0
		fi
		TMP_DL="/tmp/yacam_audio_dl_$$.bin"
		trap 'rm -f "$TMP_DL"' EXIT INT TERM
		if ! curl -fsSL --connect-timeout 10 --max-time 30 --max-filesize 5242880 \
			-o "$TMP_DL" "$URL_ARG"; then
			echo "Failed to download audio from URL" >&2
			exit 1
		fi
		play_local_file "$TMP_DL" "$VOL"
		;;
	stop)
		exec /usr/bin/audioplay --stop
		;;
	*)
		echo "Usage: play_sound.sh <chime|event|tone|file|url|stop> [args...]" >&2
		exit 1
		;;
esac
