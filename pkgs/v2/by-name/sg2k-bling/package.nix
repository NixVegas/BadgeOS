# The LED ring's program for the little C906, which the boot firmware starts before
# Linux. The LED service, nix-badge with ringWorker, sends it frames (ring.h).
{
  sg2k-worker,
  nix-badge,
}:
let
  inherit (import ../../firmware/dts/workers.nix) ring;
in
sg2k-worker.override {
  firmwareName = "c906-bling";
  sources = [ ./worker.c ];
  flags = "-DBLING_PAGE=${ring.offset} -I${nix-badge.src}";
  preloaded = true;
  service = "rpmsg-raw";
}
