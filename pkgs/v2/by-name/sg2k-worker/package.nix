# A program for a C906 worker, $out/lib/firmware/sophgo/<firmwareName>.elf: the entry
# code, linker script and rpmsg transport of firmware/ around C sources that answer
# messages (firmware/worker.h). The default program sends every message back.
{
  lib,
  buildPackages,
  firmwareName ? "c906-rpmsg",
  sources ? [ ./echo.c ],
  # null for the little core, which runs wherever the boot firmware holds it. A big-core
  # program is linked at the board's vector, hardware.sg2k.remoteproc.bigVector, and
  # agrees a session with the driver.
  bigVector ? null,
  # A big-core program that uses the memory the workers share (sg2k_shared) is built
  # with the little core's vector, hardware.sg2k.remoteproc.littleVector.
  littleVector ? null,
  # A little-core program the boot firmware copies to the vector and starts before
  # Linux, which then attaches to it: its resource table and identity word sit where
  # the driver looks for them, and it agrees a session with the driver.
  preloaded ? false,
  # The rpmsg service the program announces; Linux gives rpmsg-tty a console.
  service ? "rpmsg-tty",
  # More compiler flags for the sources, such as -D and -I.
  flags ? "",
}:
assert preloaded -> bigVector == null;
let
  # nixpkgs' RISC-V Linux cross compiler, without its C library.
  cc = buildPackages.pkgsCross.riscv64.stdenv.cc;
  inherit (import ../../firmware/dts/workers.nix) shared;
in
buildPackages.stdenvNoCC.mkDerivation {
  pname = firmwareName;
  version = "1.0";

  src = ./firmware;

  dontConfigure = true;

  buildPhase = ''
    runHook preBuild
    cc="${cc}/bin/${cc.targetPrefix}gcc"
    flags="-march=rv64imac_zicsr_zifencei -mabi=lp64 -mcmodel=medany -msmall-data-limit=0 \
      -mno-relax -ffreestanding -fno-builtin -fno-pie -fno-unwind-tables \
      -fno-asynchronous-unwind-tables -Os -Wall -Wextra -Werror \
      -DSG2K_SHARED=${shared.offset} -DSG2K_SHARED_BYTES=${shared.size} \
      -DSG2K_SERVICE_NAME=\"${service}\" \
      -DWORKER_VECTOR=${if bigVector == null then "0" else "${bigVector} -DSG2K_SESSION"} \
      ${lib.optionalString (littleVector != null) "-DSG2K_LITTLE_VECTOR=${littleVector}"} \
      ${lib.optionalString preloaded "-DSG2K_PRELOADED -DSG2K_SESSION"} ${flags}"
    $cc $flags -E -P -x assembler-with-cpp worker.lds.S -o worker.lds
    # One command compiles and links, and the names the compiler gives its intermediate
    # objects would land in the symbol table: strip it, so two builds give one program.
    $cc $flags -nostdlib -nostartfiles -static -no-pie -Wl,--build-id=none -Wl,--strip-all \
      -T worker.lds -I . \
      entry.S trap.S transport.c ${lib.concatStringsSep " " sources} -o ${firmwareName}.elf
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm644 -t $out/lib/firmware/sophgo ${firmwareName}.elf
    runHook postInstall
  '';

  dontFixup = true;

  meta = {
    description = "Program for an SG200x C906 worker, with its rpmsg transport";
    license = lib.licenses.gpl2Only;
  };
}
