#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Creates a VirtualBox VM for Auroura. The disk MUST be on the IDE controller.
ISO=${ISO:-../../Boot/Images/Auroura0.5.iso}
VM=Auroura
VBoxManage createvm --name $VM --ostype Other --register
VBoxManage modifyvm $VM --memory 128 --vram 16 --firmware bios --boot1 dvd --boot2 disk --ioapic off --mouse ps2 --nic1 nat --nictype1 82540EM --cableconnected1 on --keyboard ps2 --graphicscontroller vboxvga
# Boot log from the kernel on COM1 goes to serial.log (read it if Auroura does not start):
VBoxManage modifyvm $VM --uart1 0x3F8 4 --uartmode1 file "$PWD/serial.log"
VBoxManage storagectl $VM --name IDE --add ide --controller PIIX4
VBoxManage createmedium disk --filename $VM.vdi --size 2048
VBoxManage storageattach $VM --storagectl IDE --port 0 --device 0 --type hdd --medium $VM.vdi
VBoxManage storageattach $VM --storagectl IDE --port 1 --device 0 --type dvddrive --medium "$ISO"
echo "Start the VM, run Setup, then remove the ISO."
