# OS/2 Warp (PowerPC Edition) on the PowerBook 1400

IBM's OS/2 Warp for PowerPC (December 1995) was made for PReP machines only. This project makes it run on an Apple PowerBook 1400
(603e, 133 MHz, 48 MB, 800×600). It builds on [powermac-os2](https://github.com/pappadf/powermac-os2) by pappadf, which does
the same for PCI Power Macs (based on commit 8e5739e).

**There is no OS/2 in this repository**, only our own code, patches and instructions. You need your own image of the CD. The
patched CD contains IBM's files and may not be passed on; please don't ask for it.

<img src="photos/logo.jpg" width="360" alt="PowerBook 1400cs/133 showing the OS/2 Warp logo and kernel messages of the diagnosis build">

As far as it gets on the real machine: the logo, with the kernel messages of the diagnosis build behind it.

## Status, 25 December 2026

- **Emulator (MAME):** installation from CD, start from disk, the Workplace Shell in 800×600 with 256 colours, keyboard, pointer,
  clock, shutdown and restart work.
- **Real PowerBook 1400cs/133: does not work yet.** The kernel starts and the OS/2 logo appears, then it stops. The kernel's
  messages suggest that programs crash while their DLLs are being loaded. The cause is not known.
- **Not supported:** sound, PC Cards, floppy, sleep, other colour depths. DOS and Windows programs have not been tried.

**Danger:** the OS/2 installer partitions and formats disks. On a disk with other systems use only a build with a fixed range
(below), and have a backup.

## How it works

| Part | What it does |
|---|---|
| `boot/` | `os2.elf`: takes over from a BootX-like boot menu, switches to little-endian, finds the disk and the CD, loads IBM's boot loader |
| `ksvc/` | the "kernel service" in the last megabyte of RAM: keyboard and trackpad (the PMU as an 8042), disks (IDE/ATAPI behind a stand-in 53C810), PC ports, PCI configuration, clock, copying the screen |
| `patches/` | changes to the files of the CD: `57`–`59` display, `70` hooks the kernel service into the Microkernel, `80` the SCSI driver; `10`–`50`, `90` and `99` come unchanged from powermac-os2 |
| `remaster/` | powermac-os2's tool that applies the patches to the CD image (unchanged) |
| `tools/rangetest.py` | checks on a test disk that nothing outside of the OS/2 range was changed |

OS/2 does not see the last megabyte of RAM. It holds the shadow frame buffer (+0), the picture sent last (+0x78000) and the kernel
service (+0xEE000). PReP addresses of the drivers are mapped at 0x88000000 without access rights and emulated in the trap handler,
because unused addresses end in a machine check on the real machine.

## Building

Needs Podman and an image of CD 1. Ours has the SHA-256 `dd704876b696428e045c8c076ecebe1f83a5ac07389e5ef973d763f8950bc820`;
the patches check what they replace and refuse a different version.

```sh
podman build -t os2-pb1400-build tools
./build.sh                    # build/boot/os2.elf
./build-cd.sh os2-ppc-cd1.iso # build/os2pb.iso, your patched copy
```

**Fixed range.** On a shared disk, build with the first sector and the length of the partition for OS/2:

```sh
./build.sh B=../build/range RANGE='-DOS2_BASE=8225216u -DOS2_SECTORS=2260544u'
```

OS/2 then sees this range as a disk of its own. In the emulator, installation, use and shutdown changed no byte outside of it.
Without `RANGE`, a disk with an Apple partition map is not offered to OS/2 at all.

**Diagnosis.** `KSDEF=-DDIAG` shows kernel text, registers and signs of life on the screen, `-DDISK_LOG` and `-DPORT_LOG` log to
the serial port. `make` does not notice changed switches: use another `B=` directory.

`os2.elf` can be started from the
[graphical boot menu](https://github.com/huppiflupp/bootmenu-pb1400), where OS/2 has key 7.

## Things we learned

- The start-up logo and the installer accept only a 640×480×8 mode. Without one, LOGOVID still reports success and draws at
  address 0.
- READ(6) becomes READ(10) for ATAPI; the command length has to change too.
- IBM's `bbc_gettime` adds 160 instead of 100 to years below 70 (2026 becomes 2086). The clock here returns 0xC6 for 2026, which
  works until 2059.
- On the real machine the serial controller never reported that it had sent a character. A 10 ms wait for each character delayed
  the logo from 67 to 235 seconds; the port is switched off after the first timeout.
- IBM's `_start` copies the exception vectors without `dcbst`/`icbi`. The emulator does not show this.
- Three messages "duplicate IT Lev Segs for Task" followed by idling mean that processes ended while their DLLs were being
  initialised. A page of `DOSCALLS.DLL` deliberately filled with zeros gives the same picture in the emulator.

## The PowerBook 1400 projects

| Repository | What it is |
|---|---|
| [bootmenu-pb1400](https://github.com/huppiflupp/bootmenu-pb1400) | graphical boot menu that starts all of them |
| [netbsd-pb1400](https://github.com/huppiflupp/netbsd-pb1400) | NetBSD, and the MAME driver for the PowerBook 1400 |
| [beos-pb1400](https://github.com/huppiflupp/beos-pb1400) | BeOS R5 |
| [rhapsody-pb1400](https://github.com/huppiflupp/rhapsody-pb1400) | Apple Rhapsody DR2 |
| [winnt-pb1400](https://github.com/huppiflupp/winnt-pb1400) | Windows NT 4.0 |
| [aros-pb1400](https://github.com/huppiflupp/aros-pb1400) | AROS |
| **os2-pb1400** (this one) | OS/2 Warp (PowerPC Edition) |
| [adb-pico](https://github.com/huppiflupp/adb-pico) | Raspberry Pi Pico as an ADB keyboard, for remote control |

## How this was made

By its owner together with AI coding assistants (mainly Anthropic Claude): they wrote most of the new code and the texts, which
were then tested in the emulator and, as described above, on the real machine.

## License

GPL-2.0-only, like powermac-os2, see [LICENSE](LICENSE). Files taken from or derived from it say so. The font in `ksvc/font.h`
is `default8x16` from the kbd package. OS/2 is IBM's property. Not affiliated with IBM or Apple.
