# The addresses that the C906 workers' device tree nodes, the boot firmware and the
# worker programs have to agree on.
{
  # Where each board's firmware starts the big C906 for Linux on the ARM core.
  bigVector = {
    nix-badge = "0x90200000";
    licheerv-nano = "0x87000000";
  };
  # The LED ring's page in the little core's region: the heartbeat and one frame.
  ring = {
    offset = "0xa0000";
    size = "0x2000";
  };
  # Where each board's firmware holds the little C906: the start of its 2 MiB region.
  littleVector = {
    nix-badge = "0x9fe00000";
    licheerv-nano = "0x8fe00000";
  };
  # The window of the little core's 2 MiB region that programs share with both workers.
  shared = {
    offset = "0x140000";
    size = "0xb0000";
  };
}
