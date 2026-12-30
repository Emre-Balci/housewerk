#!/bin/sh
# Runs inside a disposable container, as root (never on a developer's machine: it deletes files). Plants files for a
# user, cleans them with the static housewerk-light as root, and checks what must be gone and what must still be there.
#   docker run --rm -v "$PWD:/w" <image> sh /w/tests/containers/run.sh /w/housewerk-light
set -eu

program="$1"
fail() { echo "FAIL: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || fail "run as root in a disposable container"
[ -f /.dockerenv ] || [ -f /run/.containerenv ] || fail "refusing to run outside a container"
[ -x "$program" ] || fail "no program at $program"

# A person (uid 1000 or the next free one) with a home.
if command -v useradd >/dev/null 2>&1; then
    useradd --create-home --shell /bin/sh ana
else
    adduser -D -s /bin/sh ana
fi
home=$(grep '^ana:' /etc/passwd | cut -d: -f6)
[ -n "$home" ] || fail "the account ana has no home"
# Acting as ana: runuser or su where they exist, else coreutils' chroot (Fedora's minimal image has neither).
as_ana() {
    if command -v runuser >/dev/null 2>&1; then
        runuser -u ana -- sh -c "$1"
    elif command -v su >/dev/null 2>&1; then
        su ana -s /bin/sh -c "$1"
    else
        chroot --userspec=ana:ana / sh -c "cd '$home' && $1"
    fi
}

# The folders root makes are open to every account, whatever root's umask, so runs as ana can read the system's
# policy (a 0700 /etc/housewerk made every run but root's fail).
[ ! -e /etc/housewerk ] || fail "/etc/housewerk existed before the test"
(umask 077 && "$program" exclusions add /srv </dev/null) || fail "exclusions add exited $?"
[ "$(stat -c %a /etc/housewerk)" = 755 ] || fail "/etc/housewerk was made $(stat -c %a /etc/housewerk), not 755"

# What a clean may remove: ana's thumbnails, and a link planted to redirect the delete into /etc.
as_ana "mkdir -p '$home/.cache/thumbnails/large' && echo picture > '$home/.cache/thumbnails/large/a.png'"
as_ana "ln -s /etc '$home/.cache/thumbnails/evil'"
# What must survive: ana's documents, the system, and other files of the cache folder.
as_ana "mkdir -p '$home/Documents' && echo keep > '$home/Documents/keep.txt' && echo keep > '$home/.cache/keep.txt'"
sum_before=$(cat /etc/passwd /etc/group | cksum)

# Scan and plan only read.
"$program" scan --json --user=ana >/tmp/scan.json || fail "scan exited $?"
grep -q '"user.cache.thumbnails@ana"' /tmp/scan.json || fail "the thumbnails of ana were not found"
"$program" plan --user=ana --item=user.cache.thumbnails@ana </dev/null || fail "plan exited $?"
[ -f "$home/.cache/thumbnails/large/a.png" ] || fail "planning changed something"

# Without a terminal and without --yes nothing happens (exit 3).
set +e
"$program" clean --user=ana --item=user.cache.thumbnails@ana </dev/null
code=$?
set -e
[ "$code" = 3 ] || fail "clean without --yes exited $code, not 3"
[ -f "$home/.cache/thumbnails/large/a.png" ] || fail "clean without --yes deleted something"

# The clean, as root: ana's files go through the worker running as ana.
"$program" clean --user=ana --item=user.cache.thumbnails@ana --yes </dev/null || fail "clean exited $?"
[ ! -e "$home/.cache/thumbnails/large" ] || fail "the thumbnails were not deleted"
[ -d "$home/.cache/thumbnails" ] || fail "delete-contents removed the folder itself"
[ ! -e "$home/.cache/thumbnails/evil" ] || fail "the planted link is still there"
[ "$(cat /etc/passwd /etc/group | cksum)" = "$sum_before" ] || fail "/etc changed"
[ -f /etc/passwd ] || fail "/etc/passwd is gone"
[ -f "$home/Documents/keep.txt" ] || fail "a document was deleted"
[ -f "$home/.cache/keep.txt" ] || fail "a file next to the item was deleted"
[ "$(stat -c %U "$home/.cache/thumbnails")" = ana ] || fail "the folder changed owner"
[ "$(stat -c %a /var/lib/housewerk)" = 755 ] || fail "/var/lib/housewerk was made $(stat -c %a /var/lib/housewerk), not 755"

# Protected places are refused even when an item names them: a custom item emptying the home deletes nothing (it
# is not even made for ana, and the guards would refuse the root anyway).
mkdir -p /etc/housewerk
printf '%s\n' '{"items": [{"id": "custom.home", "name": "Home", "group": "safe", "action": "delete-contents", "paths": ["~"]}]}' \
    > /etc/housewerk/custom-items.json
"$program" clean --user=ana --item=custom.home@ana --yes </dev/null || true
[ -f "$home/Documents/keep.txt" ] || fail "a custom item emptied the home"
[ -f "$home/.cache/keep.txt" ] || fail "a custom item emptied the home"
rm /etc/housewerk/custom-items.json

# The history recorded the clean.
"$program" history --json | grep -q '"entries"' || fail "no history"
echo "OK: $(grep '^PRETTY_NAME=' /etc/os-release | cut -d= -f2)"
