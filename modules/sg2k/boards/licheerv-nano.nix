# The Sipeed LicheeRV Nano (SG2002, 256 MiB): SD card, Ethernet, the AIC8800D80 WiFi.
{
  config,
  lib,
  pkgs,
  ...
}:
let
  inherit (lib) mkDefault;
  cfg = config.hardware.sg2k;
  workers = cfg.remoteproc;
  arm = cfg.core == "arm";
in
{
  config = lib.mkIf (cfg.enable && cfg.board == "licheerv-nano") {
    hardware.sg2k = {
      soc = mkDefault "sg2002";
      cores = mkDefault (import ./table.nix).licheerv-nano.cores;
      memory.sizeMiB = mkDefault 256;
      dtb.name = mkDefault "sophgo/sg2002-licheerv-nano.dtb";
      dtb.package = mkDefault (
        pkgs.sg2k-dtb.override {
          board = "licheerv-nano";
          inherit (cfg) core;
          dtsFragments =
            lib.optional (arm && workers.littleCore) "sg200x-c906l-worker.dtsi"
            ++ lib.optional (arm && workers.bigCore) "sg200x-c906b-worker.dtsi"
            ++ lib.optional (arm && workers.bigCore && workers.littleCore) "sg200x-c906-worker-pair.dtsi"
            ++ lib.optional (!cfg.wifi.enable) "licheerv-nano-no-wifi.dtsi"
            ++ lib.optional (!cfg.ethernet.enable) "licheerv-nano-no-ethernet.dtsi"
            ++ lib.optional cfg.dsiPanel.enable "licheerv-nano-dsi-panel.dtsi"
            ++ lib.optional cfg.camera.enable "licheerv-nano-camera.dtsi"
            ++ lib.optional (cfg.display.rotation != 0) "soph-rotation.dtsi"
            ++ lib.optional (
              cfg.dsiPanel.enable && config.badge.graphics.enable && config.badge.graphics.cube
            ) "licheerv-nano-codec.dtsi";
        }
      );
      firmware.fips = mkDefault (
        pkgs.buildPackages.sg2k-fips-licheerv-nano.override {
          touchPads = cfg.dsiPanel.enable;
          coreTransfer = cfg.coreSelect.enable && cfg.coreSelect.backend == "software";
          inherit (workers) bigCore littleCore;
        }
      );

      ethernet.enable = mkDefault true;
      wifi.enable = mkDefault true;
      wifi.bluetooth = mkDefault "none";
      remoteproc.bigVector = mkDefault (import ../../../pkgs/v2/firmware/dts/workers.nix)
        .bigVector.licheerv-nano;
      remoteproc.littleVector = mkDefault (import ../../../pkgs/v2/firmware/dts/workers.nix)
        .littleVector.licheerv-nano;
      usb.gadget.product = mkDefault "LicheeRV Nano (NCM)";
    };
  };
}
