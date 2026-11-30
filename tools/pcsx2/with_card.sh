#!/bin/bash
# with_card.sh CARD -- COMMAND...: runs COMMAND with PCSX2's memory card slot 1 the card CARD (an 8 MB card image, e.g.
# made by ps2mc.py, or a folder card), slot 2 off. PCSX2 takes cards inside its
# memory card folder, so for the run that folder is CARD's parent (on D:, as the card; no link, no copy). Afterwards,
# whatever happens, the settings changed ([Folders] MemoryCards, [MemoryCards] Slot1_Filename, Slot2_Enable, [EmuCore]
# McdFolderAutoManage, added if absent) are
# put back as they were; only those lines: other sessions change PCSX2's settings too, and theirs stay. Refused if a
# PCSX2 is already running (another session's).
set -u
card=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")  # a folder card or an 8 MB card image (.ps2)
[ -e "$card" ] || { echo "no card $1" >&2; exit 1; }
shift
[ "$1" = "--" ] && shift
ini="$USERPROFILE/Documents/PCSX2/inis/PCSX2.ini"
if powershell -NoProfile -Command "if (Get-Process pcsx2-qt -ErrorAction SilentlyContinue) { exit 0 } else { exit 1 }"; then
    echo "PCSX2 is running: not changing its memory cards" >&2
    exit 1
fi
# set_lines SECTION KEY VALUE ...: those lines set; prints what they were, as the same arguments (for a restore)
set_lines() {
    python - "$ini" "$@" <<'EOF'
import sys, shlex
ini, args = sys.argv[1], sys.argv[2:]
want = {(args[i], args[i + 1]): args[i + 2] for i in range(0, len(args), 3)}
text = open(ini, encoding='utf-8', newline='').read()
nl = '\r\n' if '\r\n' in text else '\n'
lines, section, old = text.split(nl), '', {}
for i, l in enumerate(lines):
    if l.startswith('['):
        section = l.strip()[1:-1]
        continue
    key = l.split('=', 1)[0].strip()
    if (section, key) in want and (section, key) not in old:
        old[(section, key)] = l.split('=', 1)[1].strip()
        lines[i] = key + ' = ' + want[(section, key)]
# a key absent: added after its section's header (old value <absent>); set to <absent>: its line removed
for (sec, key), value in want.items():
    if (sec, key) in old or value == '<absent>':
        continue
    at = next((i for i, l in enumerate(lines) if l.strip() == '[' + sec + ']'), None)
    if at is None:
        sys.exit(f'no [{sec}] in PCSX2.ini')
    lines.insert(at + 1, key + ' = ' + value)
    old[(sec, key)] = '<absent>'
lines = [l for l in lines if not l.endswith(' = <absent>')]
open(ini, 'w', encoding='utf-8', newline='').write(nl.join(lines))
print(' '.join(shlex.quote(x) for (s, k), v in old.items() for x in (s, k, v)))
EOF
}
previous=""
restore() { [ -n "$previous" ] && eval "set_lines $previous" > /dev/null; }
trap restore EXIT
previous=$(set_lines Folders MemoryCards "$(cygpath -w "$(dirname "$card")")" MemoryCards Slot1_Filename "$(basename "$card")" \
    MemoryCards Slot2_Enable false EmuCore McdFolderAutoManage false) || exit 1  # (the card's saves not filtered by the game's serial)
"$@"
