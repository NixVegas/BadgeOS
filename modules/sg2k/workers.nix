# The C906 workers under ARM Linux (hardware.sg2k.remoteproc). The board files add the
# device tree nodes and the boot firmware's part.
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
      "rpmsg_tty"
      # Loaded at boot: udev would load it about a minute later.
      "sg2k_shared_memory"
    ]
    ++ lib.optional cfg.ledRing.littleCore "rpmsg_char";
    boot.extraModulePackages = [
      (pkgs.sg2k-shared-memory.override { kernel = config.boot.kernelPackages.kernel; })
    ];

    environment.systemPackages = [ pkgs.sg2k-workerctl ];
    hardware.firmware =
      lib.optional workers.littleCore pkgs.sg2k-worker
      ++ lib.optional workers.bigCore (
        pkgs.sg2k-worker.override {
          firmwareName = "c906b-rpmsg";
          inherit (workers) bigVector;
        }
      )
      # Linux starts the ring's program again after a session borrowed the core.
      ++ lib.optional cfg.ledRing.littleCore pkgs.sg2k-bling;

    # A program holds a worker for as long as it keeps a connection to this socket.
    systemd.sockets.sg2k-worker = {
      description = "C906 worker sessions";
      wantedBy = [ "sockets.target" ];
      socketConfig = {
        ListenStream = "/run/sg2k-worker.sock";
        SocketGroup = "dialout";
        SocketMode = "0660";
        Accept = true;
      };
    };
    systemd.services."sg2k-worker@" = {
      description = "C906 worker session";
      serviceConfig = {
        ExecStart = "${lib.getExe pkgs.sg2k-workerctl} session";
        ExecStopPost = "${lib.getExe pkgs.sg2k-workerctl} release";
        RuntimeDirectory = "sg2k-worker-%i";
        StandardInput = "socket";
        StandardOutput = "socket";
        StandardError = "journal";
      };
    };

    # Closes a crashed worker's console, then asks the kernel to restart it. The unit stays
    # active so that systemd counts its starts towards the limit.
    systemd.services."sg2k-worker-recover@" = {
      description = "Start C906 worker %i again after a crash";
      startLimitIntervalSec = 60;
      startLimitBurst = 3;
      serviceConfig = {
        Type = "oneshot";
        RemainAfterExit = true;
        ExecStart = "${lib.getExe pkgs.sg2k-workerctl} recover %i";
      };
    };

    # A fixed name for each worker's console, the shared memory's group, and the trap event.
    services.udev.extraRules = ''
      SUBSYSTEM=="tty", KERNEL=="ttyRPMSG*", ATTRS{name}=="c906[lb]", SYMLINK+="worker-$attr{name}"
      SUBSYSTEM=="misc", DRIVERS=="sg2k-shared-memory", GROUP="dialout", MODE="0660"
      SUBSYSTEM=="remoteproc", ACTION=="change", ENV{EVENT}=="trap", ATTR{name}=="c906[lb]", RUN+="${config.systemd.package}/bin/systemctl --no-block restart sg2k-worker-recover@$attr{name}.service"
    '';
  };
}
