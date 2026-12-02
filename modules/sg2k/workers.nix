# The two C906 cores as workers of Linux on the ARM core (hardware.sg2k.remoteproc): the
# remoteproc driver, and a character device for memory that a program shares with a
# worker. The board files add the device tree nodes and the boot firmware's part.
{
  config,
  lib,
  pkgs,
  ...
}:
let
  cfg = config.hardware.sg2k;
  workers = cfg.remoteproc;
in
{
  config = lib.mkIf (cfg.enable && cfg.core == "arm" && (workers.bigCore || workers.littleCore)) {
    assertions = [
      {
        assertion = !cfg.firmware.secureBoot;
        message = "hardware.sg2k.remoteproc needs unsigned boot firmware";
      }
    ];

    boot.kernelModules = [
      "cv1800_mailbox"
      "sophgo_cv1800b_c906l"
    ];
    boot.extraModulePackages = [
      (pkgs.sg2k-shared-memory.override { kernel = config.boot.kernelPackages.kernel; })
    ];

    # The shared memory is dialout's, like a serial port.
    services.udev.extraRules = ''
      SUBSYSTEM=="misc", DRIVERS=="sg2k-shared-memory", GROUP="dialout", MODE="0660"
    '';
  };
}
