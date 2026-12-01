#!/bin/bash
# with_audio_capture.sh OUTDIR -- COMMAND...: runs COMMAND (a with_card.sh run of pcsx2_from_title.py, say) with PCSX2
# set to record its sound alone into OUTDIR (on D:) as a WAV file, started and stopped by the virtual pad's touchpad
# (TOUCHPAD in a pad script, twice). PCSX2's output stays muted: its media capture takes the SPU2's samples itself.
# The lines changed ([Hotkeys] ToggleVideoCapture, [Folders] Videos and Snapshots: the touchpad is also Screenshot's,
# [EmuCore/GS] EnableVideoCapture, EnableAudioCapture, CaptureContainer, AudioCaptureCodec) are put back afterwards,
# whatever happens, and only they: other sessions change PCSX2's settings too. Refused while a PCSX2 runs.
set -u
mkdir -p "$1" && out=$(cd "$1" && pwd)
shift
[ "$1" = "--" ] && shift
ini="$USERPROFILE/Documents/PCSX2/inis/PCSX2.ini"
if powershell -NoProfile -Command "if (Get-Process pcsx2-qt -ErrorAction SilentlyContinue) { exit 0 } else { exit 1 }"; then
    echo "PCSX2 is running: not changing its settings" >&2
    exit 1
fi
here=$(cd "$(dirname "$0")" && pwd)
# with_card.sh's set_lines, by sourcing only that function: the same edit of those lines alone
eval "$(sed -n '/^set_lines() {/,/^}/p' "$here/with_card.sh")"
previous=""
restore() { [ -n "$previous" ] && eval "set_lines $previous" > /dev/null; }
trap restore EXIT
w=$(cygpath -w "$out")
previous=$(set_lines Hotkeys ToggleVideoCapture SDL-1/Touchpad Folders Videos "$w" Folders Snapshots "$w" \
    EmuCore/GS EnableVideoCapture false EmuCore/GS EnableAudioCapture true EmuCore/GS CaptureContainer wav \
    EmuCore/GS AudioCaptureCodec pcm_s16le) || exit 1
"$@"
