# sg2k-workerctl: control the C906 workers through remoteproc. CORE is c906l or c906b.
# session, release and recover are run by systemd units. Paths are fixed here.
sys=/sys/class/remoteproc
dev=/dev
held=/run/sg2k-worker
yields=/etc/sg2k-worker/yield

die() {
  echo "sg2k-workerctl: $*" >&2
  exit 1
}

worker() {
  local path
  for path in "$sys"/remoteproc*; do
    if [[ -r $path/name && $(< "$path/name") == "$1" ]]; then
      echo "$path"
      return
    fi
  done
  die "there is no worker $1"
}

check_firmware() {
  [[ $1 =~ ^[A-Za-z0-9._/-]+$ && $1 != /* && $1 != *..* ]] ||
    die "FIRMWARE is a file under the firmware directory, like sophgo/c906-rpmsg.elf"
}

# Stop the services listed in $yields/CORE and wait for them, so the worker's devices are
# closed before it is reset. udev starts them again when the worker's program is back.
yield() {
  local unit
  [[ -r $yields/$1 ]] || return 0
  while read -r unit; do
    [[ -n $unit ]] || continue
    systemctl stop "$unit" || echo "sg2k-workerctl: $unit did not stop" >&2
  done < "$yields/$1"
}

# Hang the console up for every program that has it open, and block new opens, before the
# kernel removes it.
hangup() {
  # The console is already gone.
  chmod 000 "$dev/worker-$1" 2> /dev/null || return 0
  sg2k-worker-hangup "$dev/worker-$1" || echo "sg2k-workerctl: $1's console was not hung up" >&2
}

# Wait for udev to remove the old console's name, so a quick restart is not found through
# it before the new console's permissions are set.
stop() {
  local name
  name=$(< "$1/name")
  case $(< "$1/state") in
    running | attached | crashed)
      hangup "$name"
      echo stop > "$1/state"
      ;;
  esac
  for _ in $(seq 40); do
    [[ -L $dev/worker-$name ]] || break
    sleep 0.05
  done
}

# Give each held worker back its previous program and state.
release() {
  local file core firmware state path
  for file in "$RUNTIME_DIRECTORY"/*; do
    [[ -e $file ]] || continue
    core=${file##*/}
    # An incomplete record is removed too.
    if { read -r firmware && read -r state; } < "$held/$core" && path=$(worker "$core"); then
      stop "$path" || echo "sg2k-workerctl: $core did not stop" >&2
      echo "$firmware" > "$path/firmware" || echo "sg2k-workerctl: $core: cannot restore $firmware" >&2
      if [[ $state != offline ]]; then
        echo start > "$path/state" || echo "sg2k-workerctl: $core did not restart" >&2
      fi
    fi
    rm -f "$held/$core" "$file"
  done
}

command=${1:-}
case $command in
  list)
    for path in "$sys"/remoteproc*; do
      [[ -r $path/name ]] || continue
      name=$(< "$path/name")
      [[ $name == c906[lb] ]] || continue
      echo "$name $(< "$path/state") $(< "$path/firmware")"
    done
    ;;
  load)
    [[ $# == 3 ]] || die "usage: load CORE FIRMWARE"
    path=$(worker "$2")
    check_firmware "$3"
    [[ $(< "$path/state") == offline ]] || die "$2 is $(< "$path/state"); stop it first"
    echo "$3" > "$path/firmware"
    ;;
  start)
    [[ $# == 2 ]] || die "usage: start CORE"
    path=$(worker "$2")
    # The kernel counts a crashed worker as running and would ignore the start.
    if [[ $(< "$path/state") == crashed ]]; then
      yield "$2"
      stop "$path"
    fi
    [[ $(< "$path/state") == running ]] || echo start > "$path/state"
    ;;
  stop)
    [[ $# == 2 ]] || die "usage: stop CORE"
    path=$(worker "$2")
    yield "$2"
    stop "$path"
    ;;
  send)
    [[ $# == 2 || $# == 3 ]] || die "usage: send CORE [MESSAGE]"
    path=$(worker "$2")
    [[ $(< "$path/state") == running ]] || die "$2 is $(< "$path/state")"
    message=${3:-$(< /proc/sys/kernel/random/uuid)}
    ((${#message} >= 1 && ${#message} <= 240)) || die "send takes 1 to 240 bytes"
    [[ -e $dev/worker-$2 ]] || die "$2 has no console"
    exec 3<> "$dev/worker-$2"
    flock -n 3 || die "$2's console is in use"
    saved=$(stty -g <&3)
    stty raw -echo <&3
    # Drop what an earlier user left unread.
    while IFS= read -r -t 0.05 -N 240 _ <&3; do :; done
    printf '%s' "$message" >&3
    reply=
    IFS= read -r -t 3 -N "${#message}" reply <&3 || true
    # The console is gone if the message stopped the worker.
    stty "$saved" <&3 2> /dev/null || true
    [[ $reply == "$message" ]] || die "$2 did not send the message back"
    echo "$reply"
    ;;
  session)
    # On stdin and stdout: the client sends "CORE FIRMWARE", gets "held", sends "go", gets
    # "ready", and keeps the worker until it closes the connection.
    [[ $EUID == 0 && -n ${RUNTIME_DIRECTORY:-} ]] || die "session runs from sg2k-worker@.service"
    read -r -t 10 core firmware || die "no request"
    path=$(worker "$core")
    check_firmware "$firmware"
    mkdir -p "$held"
    # The lock refuses a second session. Then wait for an earlier session's release to
    # remove its record before taking the worker.
    exec 9> "$held/$core.lock"
    flock -w 0.5 9 || die "$core is in use"
    for _ in $(seq 200); do
      [[ -e $held/$core ]] || break
      sleep 0.05
    done
    state=$(< "$path/state")
    previous=$(< "$path/firmware")
    # remoteproc reports "unknown" for a program started by the boot firmware.
    if [[ $state == attached && $previous == unknown ]]; then
      IFS= read -r -d '' previous < "$path/device/of_node/firmware-name" ||
        die "cannot determine the firmware to restore on $core"
      check_firmware "$previous"
    fi
    # The unit's file comes before the record, so release still cleans up after a session
    # that dies between the two. It is removed again if another session has the record.
    : > "$RUNTIME_DIRECTORY/$core"
    if ! (
      set -o noclobber
      printf '%s\n%s\n' "$previous" "$state" > "$held/$core"
    ) 2> /dev/null; then
      rm -f "$RUNTIME_DIRECTORY/$core"
      die "$core is in use"
    fi
    yield "$core"
    stop "$path"
    echo "$firmware" > "$path/firmware"
    echo held
    read -r -t 60 word || die "the client went away"
    [[ $word == go ]] || die "expected go"
    echo start > "$path/state"
    for _ in $(seq 100); do
      [[ -e $dev/worker-$core ]] && break
      sleep 0.05
    done
    [[ -e $dev/worker-$core ]] || die "$core's console did not appear"
    echo ready
    cat > /dev/null
    ;;
  release)
    [[ $EUID == 0 && -n ${RUNTIME_DIRECTORY:-} ]] || die "release runs from sg2k-worker@.service"
    release
    ;;
  recover)
    [[ $EUID == 0 && $# == 2 ]] || die "recover runs from sg2k-worker-recover@.service"
    path=$(worker "$2")
    # The event can arrive before the state reads "crashed".
    for _ in $(seq 40); do
      [[ $(< "$path/state") == crashed ]] && break
      sleep 0.05
    done
    [[ $(< "$path/state") == crashed ]] || exit 0
    # A session holds this worker: end it, and its release restores the previous program.
    for file in "$held"-*/"$2"; do
      [[ -e $file ]] || continue
      unit=${file%/*}
      systemctl stop "sg2k-worker@${unit#"$held"-}.service"
      exit
    done
    yield "$2"
    hangup "$2"
    echo recover > "$path/recovery"
    ;;
  *)
    die "usage: list | load CORE FIRMWARE | start CORE | stop CORE | send CORE [MESSAGE]"
    ;;
esac
