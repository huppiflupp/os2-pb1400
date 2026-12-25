# SPDX-License-Identifier: GPL-2.0-only
CLANG ?= clang
LE = --target=powerpcle-unknown-linux-gnu -mcpu=603e
BE = --target=powerpc-unknown-linux-gnu -mcpu=603e
CFLAGS = $(LE) -O2 -Wall -Wextra -ffreestanding -fno-builtin -fno-pic -fno-pie -msoft-float -fno-asynchronous-unwind-tables \
 -fno-stack-protector -fno-jump-tables -mno-altivec -I. -mllvm -combiner-store-merging=false
B ?= ../build/boot
all: $(B)/os2.elf
$(B)/ldrsvc.bin: ldrsvc.c ide.c pb.h loader-svc.h ldrsvc.ld
	mkdir -p $(B)
	$(CLANG) $(CFLAGS) $(RANGE) -c ldrsvc.c -o $(B)/ldrsvc.o
	ld.lld -T ldrsvc.ld -static -nostdlib -o $(B)/ldrsvc.elf $(B)/ldrsvc.o
	llvm-objcopy -O binary $(B)/ldrsvc.elf $@
KS = ../ksvc/main.c ../ksvc/kbd.c ../ksvc/disk.c ../ksvc/diag.c
$(B)/ksvc.bin: $(KS) ../ksvc/entry.S ../ksvc/ksvc.h ../ksvc/dev.h ../ksvc/font.h ../ksvc/ksvc.ld drive.h
	mkdir -p $(B)/ks
	$(CLANG) $(LE) -x assembler-with-cpp -c ../ksvc/entry.S -o $(B)/ks/entry.o
	for f in $(KS); do $(CLANG) $(CFLAGS) $(KSDEF) -Os -c $$f -o $(B)/ks/$$(basename $$f .c).o || exit 1; done
	ld.lld -T ../ksvc/ksvc.ld -e ks_init -static -nostdlib -o $(B)/ksvc.elf $(B)/ks/entry.o $(B)/ks/main.o $(B)/ks/kbd.o $(B)/ks/disk.o $(B)/ks/diag.o
	llvm-objcopy -O binary $(B)/ksvc.elf $@
$(B)/shim.bin: $(B)/ksvc.bin shim.c ide.c start.S pb.h prep-residual.h loader-svc.h ldrsvc_blob.S $(B)/ldrsvc.bin
	$(CLANG) $(LE) -x assembler-with-cpp -c start.S -o $(B)/start.o
	$(CLANG) $(LE) -c -DBLOB=\"$(B)/ldrsvc.bin\" -DKBLOB=\"$(B)/ksvc.bin\" ldrsvc_blob.S -o $(B)/blob.o
	$(CLANG) $(CFLAGS) $(RANGE) -c shim.c -o $(B)/shim.o
	ld.lld -T shim.ld -static -nostdlib -o $(B)/shim.elf $(B)/start.o $(B)/shim.o $(B)/blob.o
	llvm-objcopy -O binary $(B)/shim.elf $@
$(B)/os2.elf: stage0.S stage0.ld $(B)/shim.bin
	$(CLANG) $(BE) -x assembler-with-cpp -c -DPAYLOAD=\"$(B)/shim.bin\" stage0.S -o $(B)/stage0.o
	ld.lld -T stage0.ld -static -nostdlib -o $@ $(B)/stage0.o
