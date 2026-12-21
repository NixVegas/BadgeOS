# sg2k-workerctl: lists, starts and stops the C906 workers and talks to the echo
# program, and serves the sessions in which a program holds a worker
# (include/sg2k-worker-session.h, for a C program, is passthru.include).
{
  lib,
  writeShellApplication,
  runCommandCC,
  callPackage,
  coreutils,
  systemd,
  util-linux,
}:
let
  # A worker's console is taken from its users before the kernel removes it.
  hangup = runCommandCC "sg2k-worker-hangup" { } ''
    mkdir -p $out/bin
    $CC -O2 -Wall -Wextra -Werror ${./hangup.c} -o $out/bin/sg2k-worker-hangup
  '';
in
writeShellApplication {
  name = "sg2k-workerctl";
  runtimeInputs = [
    coreutils
    hangup
    # systemctl: a service that holds a worker's devices is stopped before the worker.
    systemd
    util-linux
  ];
  # Message lengths are bytes.
  runtimeEnv.LC_ALL = "C";
  text = builtins.readFile ./workerctl.sh;
  passthru = {
    include = ./include;
    tests.session = callPackage ./test.nix { };
  };
  meta = {
    description = "Control the SG200x C906 workers through Linux remoteproc";
    platforms = lib.platforms.linux;
    mainProgram = "sg2k-workerctl";
  };
}
