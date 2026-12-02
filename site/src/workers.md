# Running programs on the RISC-V cores

Under ARM Linux, the SG2000's two RISC-V cores sit idle: the big C906, which otherwise
runs Linux itself (see [Switching CPU cores](cores.md)), and the little C906. BadgeOS can
run a program on each of them as a worker:

```nix
hardware.sg2k.remoteproc.bigCore = true;
hardware.sg2k.remoteproc.littleCore = true;
```

Both options change the device tree and the boot firmware, so update the firmware together
with the system. On a RISC-V boot they do nothing.

With both workers on, `/dev/worker-memory` maps 704 KiB that all three cores share, open
to the `dialout` group.
