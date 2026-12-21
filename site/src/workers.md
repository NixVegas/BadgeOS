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

## The workers from a shell

Each worker comes with a program that sends back whatever it is sent:

```console
$ sg2k-workerctl list
c906l offline sophgo/c906-rpmsg.elf
c906b offline sophgo/c906b-rpmsg.elf
$ sudo sg2k-workerctl start c906l
$ sg2k-workerctl send c906l hello
hello
$ sudo sg2k-workerctl stop c906l
```

`sudo sg2k-workerctl load c906l sophgo/other.elf` selects another installed program for a
stopped worker. A running worker's console is `/dev/worker-c906l` or `/dev/worker-c906b`,
open to the `dialout` group. A crashed worker restarts by itself once its console is
closed, and the kernel log names the cause. After a fourth crash within a minute it stays
`crashed` until it is stopped or started by hand.
With the LED ring on the little core
([LED ring and OLED screens](bling.md#the-ring-on-the-little-risc-v-core)), `c906l` is
`attached` from boot.

## The Mandelbrot demo

With both workers on, `badge-mandelbrot` (**Demos → Mandelbrot** on the touch menu) draws
a Mandelbrot on one, two or three cores, each core's tiles in its own tint. A tap or Space
changes the number of cores, and Escape quits. The Core page shows how many workers run.

## Writing a program

`pkgs.sg2k-worker` builds a program from C sources that define `sg2k_worker_message` (see
its `worker.h`), which gets each message written to the console and returns the reply:

```nix
hardware.firmware = [
  (pkgs.sg2k-worker.override {
    firmwareName = "my-worker";
    sources = [ ./my-worker.c ];
  })
];
```

A program for the big core also takes `inherit (config.hardware.sg2k.remoteproc)
bigVector;`. Programs run without an operating system, and with the data cache off unless
they turn it on.

A program on the ARM core takes a worker for itself with `sg2k-worker-session.h`, in
`pkgs.sg2k-workerctl.include`: `sg2k_worker_hold` stops the worker and selects a program,
and `sg2k_worker_start` runs it. Other programs are refused until it exits, and the worker
then gets its previous program back.

With both workers on, `/dev/worker-memory` (group `dialout`) maps 704 KiB that all three
cores share. A worker program gets the same memory from `sg2k_shared()`; on the big core
it also has to be built with `littleVector`.
