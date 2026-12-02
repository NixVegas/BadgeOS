# badge-mandelbrot: one Mandelbrot frame drawn by one, two or three cores, in a window.
# It runs a worker program on each C906 (passthru.workers, for hardware.firmware) and
# shares the picture with them through /dev/worker-memory.
{
  lib,
  stdenv,
  pkg-config,
  sdl3,
  sg2k-worker,
  sg2k-workerctl,
}:
let
  worker = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./worker.c
      ./frame.h
    ];
  };
in
stdenv.mkDerivation {
  pname = "badge-mandelbrot";
  version = "1.0";

  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./mandelbrot.c
      ./frame.h
    ];
  };

  strictDeps = true;
  nativeBuildInputs = [ pkg-config ];
  buildInputs = [ sdl3 ];

  buildPhase = ''
    runHook preBuild
    $CC -O2 -Wall -Wextra -Werror -I${sg2k-workerctl.include} $($PKG_CONFIG --cflags sdl3) \
      mandelbrot.c -o badge-mandelbrot $($PKG_CONFIG --libs sdl3)
    runHook postBuild
  '';

  installPhase = ''
    runHook preInstall
    install -Dm755 -t $out/bin badge-mandelbrot
    runHook postInstall
  '';

  passthru = {
    # The two workers' programs; bigVector and littleVector are hardware.sg2k.remoteproc's.
    workers =
      { bigVector, littleVector }:
      [
        (sg2k-worker.override {
          firmwareName = "mandelbrot-c906l";
          sources = [ "${worker}/worker.c" ];
        })
        (sg2k-worker.override {
          firmwareName = "mandelbrot-c906b";
          sources = [ "${worker}/worker.c" ];
          inherit bigVector littleVector;
        })
      ];
  };

  meta = {
    description = "Mandelbrot demo drawn by the A53 and the two C906 workers";
    license = lib.licenses.gpl2Only;
    mainProgram = "badge-mandelbrot";
    platforms = lib.platforms.linux;
  };
}
