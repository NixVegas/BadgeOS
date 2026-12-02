# The NixVegas badge: a Milk-V Duo Module 01 (SG2000) on the NixVegas carrier.
{
  config,
  lib,
  pkgs,
  ...
}:
let
  inherit (lib) mkDefault;
  workers = config.hardware.sg2k.remoteproc;
  arm = config.hardware.sg2k.core == "arm";
  ring = config.hardware.sg2k.ledRing.littleCore;
in
{
  config = lib.mkIf (config.hardware.sg2k.enable && config.hardware.sg2k.board == "nix-badge") {
    hardware.sg2k = {
      soc = mkDefault "sg2000";
      cores = mkDefault (import ./table.nix).nix-badge.cores;
      memory.sizeMiB = mkDefault 512;
      dtb.name = mkDefault "sophgo/sg2000-nix-badge.dtb";
      dtb.package = mkDefault (
        pkgs.sg2k-dtb.override {
          board = "nix-badge";
          inherit (config.hardware.sg2k) core;
          dtsFragments =
            lib.optional (arm && workers.littleCore) "sg200x-c906l-worker.dtsi"
            ++ lib.optional (arm && workers.bigCore) "sg200x-c906b-worker.dtsi"
            ++ lib.optional (arm && workers.bigCore && workers.littleCore) "sg200x-c906-worker-pair.dtsi"
            ++ lib.optional (arm && ring) "sg2000-c906l-bling.dtsi";
        }
      );
      firmware.fips = mkDefault (
        pkgs.buildPackages.nix-badge-fips {
          secureUboot = config.hardware.sg2k.secureBoot;
          fitKeyCert = config.hardware.sg2k.fitKeyCert;
          coreTransfer =
            config.hardware.sg2k.coreSelect.enable && config.hardware.sg2k.coreSelect.backend == "software";
          inherit (workers) bigCore littleCore;
          littleCoreImage =
            if ring then "${pkgs.sg2k-bling}/lib/firmware/sophgo/${pkgs.sg2k-bling.pname}.elf" else null;
        }
      );

      emmc.enable = mkDefault true;
      ethernet.enable = mkDefault true;
      wifi.enable = mkDefault true;
      wifi.bluetooth = mkDefault "sdio";
      hdmi.enable = mkDefault true;
      ledRing.enable = mkDefault true;
      oled.enable = mkDefault true;
      sharpPanel.enable = mkDefault true;
      coreSelect.enable = mkDefault true;
      remoteproc.bigVector = mkDefault (import ../../../pkgs/v2/firmware/dts/workers.nix)
        .bigVector.nix-badge;
      remoteproc.littleVector = mkDefault (import ../../../pkgs/v2/firmware/dts/workers.nix)
        .littleVector.nix-badge;

      display.drmDevice = mkDefault "/dev/dri/badge-hdmi";
      hdmi.audio = mkDefault true;
      usb.gadget.product = mkDefault "Milk-V Duo S badge (NCM)";
    };

    # 24 WS2812 LEDs on SPI3 MOSI (header pin 19), and the 64-row OLED.
    badge.bling.count = mkDefault 24;
    badge.oled.height = mkDefault 64;

    # The badge routes for its wired ports out over WiFi.
    badge.router.enable = mkDefault (
      config.hardware.sg2k.ethernet.enable && config.hardware.sg2k.wifi.enable
    );
  };
}
