# One character device for each memory region the device tree marks
# "badge,shared-memory", out of tree: a program maps it to share memory with a C906
# worker.
{
  pkgs,
  kernel,
}:
pkgs.stdenv.mkDerivation {
  pname = "sg2k-shared-memory";
  version = "1.0-${kernel.version}";

  src = ./sg2k-shared-memory;

  nativeBuildInputs = kernel.moduleBuildDependencies;

  makeFlags = [
    "-C"
    "${kernel.dev}/lib/modules/${kernel.modDirVersion}/build"
    "M=$(PWD)"
    "ARCH=${pkgs.stdenv.hostPlatform.linuxArch}"
    "CROSS_COMPILE=${pkgs.stdenv.cc.targetPrefix}"
    "modules"
  ];

  installPhase = ''
    runHook preInstall
    instdir="$out/lib/modules/${kernel.modDirVersion}/kernel/drivers/misc"
    mkdir -p "$instdir"
    install -p -m 0644 sg2k-shared-memory.ko "$instdir/"
    ${pkgs.buildPackages.removeReferencesTo}/bin/remove-references-to -t ${kernel.dev} "$instdir/sg2k-shared-memory.ko"
    runHook postInstall
  '';

  dontStrip = true;

  meta = {
    description = "Character devices for memory shared with the SG200x C906 workers";
    license = pkgs.lib.licenses.gpl2Only;
  };
}
