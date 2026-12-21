# workerctl.sh against a fake sysfs: what a session leaves selected and running, what
# release puts back, how the next session waits for it, and the requests it refuses.
{
  runCommand,
  util-linux,
}:
runCommand "sg2k-workerctl-test" { nativeBuildInputs = [ util-linux ]; } ''
  bash ${./test.sh} ${./workerctl.sh}
  touch $out
''
