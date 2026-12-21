# test.sh WORKERCTL_SH: run the script with its paths pointed at a scratch directory.
# The fake sysfs keeps the last word written to a state file, so the test plays the
# kernel's part by writing the state a real worker would be in. The hangup helper is a
# fake that records the console it was given and the worker's state at that moment.
set -euo pipefail
work=$(mktemp -d)
worker=$work/sys/remoteproc0
mkdir -p "$worker" "$work/dev" "$work/held" "$work/unit-a" "$work/unit-b" "$work/bin"
cat > "$work/bin/sg2k-worker-hangup" << 'EOF'
#!/bin/sh
echo "$1 at $(cat "$FAKE_WORKER/state")" >> "$FAKE_HANGUPS"
EOF
chmod +x "$work/bin/sg2k-worker-hangup"
export FAKE_WORKER=$worker FAKE_HANGUPS=$work/hangup.log PATH=$work/bin:$PATH
sed -e "s|^sys=.*|sys=$work/sys|" -e "s|^dev=.*|dev=$work/dev|" -e "s|^held=.*|held=$work/held|" \
  -e "s|^yields=.*|yields=$work/yield|" -e 's|.EUID == 0|1 == 1|' "$1" > "$work/workerctl"
: > "$work/dev/worker-c906l"
echo c906l > "$worker/name"

ctl() {
  LC_ALL=C bash -euo pipefail "$work/workerctl" "$@"
}
fail() {
  echo "FAIL: $*" >&2
  exit 1
}
# is <file under the worker> <want>
is() {
  [[ $(< "$worker/$1") == "$2" ]] || fail "$1 is '$(< "$worker/$1")', not '$2'"
}
session() {
  printf 'c906l %s\ngo\n' "$2" | RUNTIME_DIRECTORY=$work/$1 ctl session
}

# An idle worker: held with the program selected and started. A second session is
# refused while the first lives, which the lock stands for here.
echo offline > "$worker/state"
echo sophgo/c906-rpmsg.elf > "$worker/firmware"
[[ $(ctl list) == "c906l offline sophgo/c906-rpmsg.elf" ]] || fail "list prints '$(ctl list)'"
[[ $(session unit-a sophgo/demo.elf) == $'held\nready' ]] || fail "the session did not start"
is firmware sophgo/demo.elf
is state start
exec 9> "$work/held/c906l.lock"
flock 9
if session unit-b sophgo/other.elf 2> /dev/null; then fail "a held worker was taken twice"; fi
flock -u 9
is firmware sophgo/demo.elf

# The next session waits while the first one's worker is put back: stopped, with its
# program, because it was idle before.
echo running > "$worker/state"
(
  sleep 0.3
  RUNTIME_DIRECTORY=$work/unit-a ctl release
) &
[[ $(session unit-b sophgo/other.elf) == $'held\nready' ]] || fail "a released worker was refused"
wait
[[ $(head -1 "$work/held/c906l") == sophgo/c906-rpmsg.elf ]] || fail "the wait missed the release"

# A worker that was running something else gets it back, running.
echo running > "$worker/state"
RUNTIME_DIRECTORY=$work/unit-b ctl release
echo running > "$worker/state"
session unit-a sophgo/demo.elf > /dev/null
echo running > "$worker/state"
RUNTIME_DIRECTORY=$work/unit-a ctl release
is firmware sophgo/c906-rpmsg.elf
is state start

# A program outside the firmware directories is refused.
echo offline > "$worker/state"
if session unit-a ../demo.elf 2> /dev/null; then fail "a path was accepted as a program"; fi

# A session that cannot take the record leaves no file behind for release to act on,
# so it does not put back a worker that was never its own. This one waits out the ten
# seconds a session gives a handback.
printf 'sophgo/other.elf\noffline\n' > "$work/held/c906l"
if session unit-b sophgo/demo.elf 2> /dev/null; then fail "a recorded worker was taken twice"; fi
[[ -z $(ls -A "$work/unit-b") ]] || fail "a refused session left $(ls -A "$work/unit-b")"
rm -f "$work/held/c906l"

# A program the boot firmware started and Linux attached to, like the LED ring's, is
# started again from its file when the session ends.
echo attached > "$worker/state"
echo unknown > "$worker/firmware"
mkdir -p "$worker/device/of_node"
printf 'sophgo/c906-bling.elf\0' > "$worker/device/of_node/firmware-name"
[[ $(session unit-a sophgo/demo.elf) == $'held\nready' ]] || fail "an attached worker was not taken"
echo running > "$worker/state"
RUNTIME_DIRECTORY=$work/unit-a ctl release
is firmware sophgo/c906-bling.elf
is state start

# A service that holds the worker's devices is stopped before the worker is, which
# the recorded state at the time of the call stands for.
mkdir -p "$work/yield"
echo ring.service > "$work/yield/c906l"
cat > "$work/bin/systemctl" << 'EOF'
#!/bin/sh
echo "$* at $(cat "$FAKE_WORKER/state")" >> "$FAKE_LOG"
EOF
chmod +x "$work/bin/systemctl"
export FAKE_LOG=$work/systemctl.log
echo attached > "$worker/state"
echo sophgo/c906-bling.elf > "$worker/firmware"
session unit-a sophgo/demo.elf > /dev/null
[[ $(< "$work/systemctl.log") == "stop ring.service at attached" ]] ||
  fail "the ring's service was not stopped before the worker: '$(< "$work/systemctl.log")'"
echo running > "$worker/state"
RUNTIME_DIRECTORY=$work/unit-a ctl release
is firmware sophgo/c906-bling.elf

# A worker's console is taken from its users before the worker is stopped.
: > "$work/hangup.log"
echo running > "$worker/state"
ctl stop c906l
[[ $(< "$work/hangup.log") == "$work/dev/worker-c906l at running" ]] ||
  fail "the console was not hung up before the stop: '$(< "$work/hangup.log")'"
is state stop

# A crashed worker is recovered once the service that holds its devices has stopped and
# its console is hung up.
: > "$work/systemctl.log"
: > "$work/hangup.log"
echo crashed > "$worker/state"
ctl recover c906l
[[ $(< "$work/systemctl.log") == "stop ring.service at crashed" ]] ||
  fail "the ring's service was not stopped before the recovery: '$(< "$work/systemctl.log")'"
[[ $(< "$work/hangup.log") == "$work/dev/worker-c906l at crashed" ]] ||
  fail "the console was not hung up before the recovery: '$(< "$work/hangup.log")'"
is recovery recover

# A crashed worker that a program holds is left to its session: ending the session puts
# back what the worker ran before.
mkdir "$work/held-7"
: > "$work/held-7/c906l"
: > "$work/systemctl.log"
rm "$worker/recovery"
ctl recover c906l
[[ $(< "$work/systemctl.log") == "stop sg2k-worker@7.service at crashed" ]] ||
  fail "the session was not ended: '$(< "$work/systemctl.log")'"
[[ ! -e $worker/recovery ]] || fail "a held worker was recovered under its session"
rm -r "$work/held-7"

# An event for a worker that has not crashed does nothing.
echo running > "$worker/state"
ctl recover c906l
[[ ! -e $worker/recovery ]] || fail "a running worker was recovered"

# The kernel counts a crashed worker as started, so starting one stops it first.
: > "$work/hangup.log"
echo crashed > "$worker/state"
ctl start c906l
[[ $(< "$work/hangup.log") == "$work/dev/worker-c906l at crashed" ]] ||
  fail "a crashed worker was not stopped before its start"
is state start
