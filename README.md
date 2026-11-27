# UTMS7

UTMS7 is a hybrid operating system for x86-64 computers.
The kernel runs in ring 0.
User programs run in ring 3.
The project uses Multiboot2 and GRUB for boot.

## License

UTMS7 uses the UTMS Open Publishing License (UOPL) 1.6.4 revision A.
See `LICENSE` for the full text.

## Current Scope

This repository contains kernel code, user programs, build scripts, and documentation.
The project is under active development.
Some features are incomplete or experimental.
See `ROADMAP.md` for current work and known issues.

## Main Components

### Kernel

- Multiboot2 boot entry.
- GDT, IDT, IRQ handling, and paging.
- Physical memory management and kernel heap.
- Preemptive scheduler for kernel threads and user processes.
- System call entry with `syscall` and `sysret`.
- ELF64 loader and binary format loader.
- VFS layer with mount support.
- Kernel module loader for ELF relocatable `.ko` files and P46 `.wexp` files.

### Drivers

- Graphics: DRM device, framebuffer console, i915, amdgpu, nouveau, virtio-gpu support code.
- Input: PS/2 keyboard and mouse, USB HID, evdev support.
- Storage: disk, AHCI, MBR, GPT, udisk support.
- PCI and USB core support (xHCI; EHCI/OHCI/UHCI options exist in config).
- Network: e1000 and RTL8139 drivers.
- Sound: sound, HDA, and AC97 detection/configuration code.

### File Systems

- UFS: read and write support in kernel.
- FAT and FAT32: kernel support present.
- ext4: kernel code present; support is limited.
- procfs and devfs: kernel virtual file systems.

### Network

- User-space network stack code exists under `apps/net/stack`.
- The stack includes Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP, DNS, and HTTP code.
- `netd` and `ping` are user programs built from this code.

### User Programs

The `UMK` build file builds these user binaries:

- `init.bin`: first user process. It prepares runtime directories, registers UFS, starts `netd`, and starts `sfsh`.
- `sfsh.bin`: shell.
- Core tools: `ls`, `mkdir`, `touch`, `cat`, `cp`, `mk`, `hex`, `test_libc`, `chroot`.
- Disk tools: `udisk`, `lsblk`, `mount`, `umount`, `mkfs`.
- Network tools: `netd`, `ping`.

The repository also contains other application sources under `apps/`, including tests and experimental tools.
Not every file in `apps/` is part of the default `UMK` build target.

## Repository Layout

- `adders/`: early boot and system initialization code (`ski`).
- `apps/`: user-space programs and libraries.
- `build/`: build output (generated).
- `include/`: shared headers.
- `iso/`: ISO staging directory (generated).
- `kernel/`: kernel source.
- `kernel/arch/x86_64/`: x86-64 architecture code.
- `kernel/core/`: core kernel subsystems.
- `kernel/drivers/`: kernel drivers.
- `kernel/fs/`: kernel file systems.
- `lib/`: shared C library code and user CRT.
- `linux_compat/`: Linux compatibility layer code.
- `modules/`: kernel module objects (generated or local).
- `tests/`: test assets.
- `tools/`: host tools and smoke-test scripts.
- `usb/`, `video/`: additional source directories.

## Build Requirements

The build uses the `UMK` file in the repository root.
`UMK` uses these tools:

- `nasm`
- `gcc`
- `ld`
- `grub-mkrescue`
- `xorriso`
- `qemu-system-x86_64` (for run targets)
- `wand2c` at `/usr/bin/wand2c` (for `.w` sources)

Install the required packages on your host system before you build.

## Build And Run

Run commands from the repository root.

- `umk build`: build kernel objects, user binaries, and modules.
- `umk iso`: build `utms.iso`.
- `umk run`: build the ISO and start QEMU with the default configuration.
- `umk runD`: build the ISO and start QEMU with interrupt and CPU reset logs in `qemu.log`.
- `umk debug`: build the ISO and start QEMU with GDB stub (`-s -S`).
- `umk run-serial`: build the ISO and start QEMU with serial output on stdio.
- `umk run-e1000`: build the ISO and start QEMU with an e1000 network device.
- `umk run-disk`: start QEMU from `build/kernel.bin` and `disk1g.img`.
- `umk clean`: remove build output, modules, ISO staging, and `utms.iso`.

`UMK` also defines `disk1g.img` as a target.
This target creates a 1 GB raw disk image with `dd`.

Note: `ROADMAP.md` reports a known build issue.
`umk` may not relink `build/kernel.bin` after object changes.
Use `umk clean` before `umk iso` when you need a fresh kernel build.

## QEMU Run Configuration

The default `umk run` target uses QEMU with:

- 512 MB RAM
- `utms.iso` as CD-ROM
- `disk1g.img` as AHCI disk
- RTL8139 network device
- GTK display
- virtio-gpu PCI device
- serial stdio

Other run targets use different display or network settings.
Check `UMK` for exact arguments.

## Install Notes

`INSTALL.md` describes manual installation steps.
UTMS7 does not provide an automatic installer.

The documented generic layout is:

- ESP/boot partition (FAT32): GRUB, `/boot/kernel.bin`, and `/modules/*`.
- Root partition (UFS): UTMS7 root file system.

`INSTALL.md` also describes a legacy flow.
In that flow, GRUB boots from ISO or flash media, and the kernel mounts a UFS root partition.

Disk partitioning and formatting commands can destroy data.
Identify disks before you run disk commands.

## User ABI Notes

- System call arguments use `rax`, `rdi`, `rsi`, `rdx`, `r10`, `r8`, and `r9`.
- The kernel returns system call results in `rax`.
- User programs are linked at `0x40000000` by `user.ld`.
- The kernel uses a user stack top at `0x0000004000000000`.
- System call numbers are defined in `include/syscall.h` and `kernel/core/syscall.h`.

## Kernel Module Notes

- The kernel loader supports ELF relocatable object modules (`.ko`).
- The kernel loader also supports P46 `.wexp` modules.
- The default `kom` target copies `mbr.o` and `gpt.o` to `modules/mbr.ko` and `modules/gpt.ko`.
- The ISO build copies `modules/*.ko` into `iso/modules/`.

## Development Constraints

- The project follows a Wand-first development direction.
- Use C only where C is unavoidable.
- The build already compiles selected `.w` files with `wand2c`.

## Known Limitations

- The project is not a complete general-purpose OS.
- Some subsystems are stubs or partial implementations.
- `ext4` support is limited.
- Dynamic Linux binary support is incomplete.
- Hardware support depends on implemented drivers.
- Installation is manual.
- Booting only from a hard disk is not fully supported in the documented legacy flow.
- Some files in the repository are generated artifacts, local images, logs, or experimental code.
