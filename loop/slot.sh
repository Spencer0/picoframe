# On the frame, as root: slot.sh check|write MD5. Puts slot.img in the recovery
# slot, which Frameo does not need to start. Never touches any other partition.
D=/data/local/tmp/fr
F=$D/slot.img
sum() { md5sum | cut -c1-32; }
fail() { echo "NOT WRITTEN: $1"; exit 1; }

# Numbers differ: recovery is p6 under Frameo but p7 in our OS, where p6 is Frameo's
# own slot. So go by name, then check that the place on the storage chip is right.
L=$(ls -l /dev/block/platform/1021c000.rksdmmc/by-name/recovery)
P=${L##*-> }
DEV=${P#/dev/block/}
[ -b "$P" ] || fail "cannot find the recovery slot"
[ "$(cat /sys/class/block/$DEV/size)" = 65536 ] || fail "the slot is not 32 MB"
[ "$(cat /sys/class/block/$DEV/start)" = 114688 ] || fail "the slot is not where the partition map says"
[ "$(cat $F | sum)" = "$2" ] || fail "the image arrived damaged"
[ "$(dd if=$F bs=8 count=1 2>/dev/null)" = "ANDROID!" ] || fail "not a startup image"
N=$(($(stat -c %s $F) / 16384))
[ $N -gt 100 ] && [ $N -le 2048 ] || fail "wrong size"
echo "slot now holds $(dd if=$P bs=16384 count=$N 2>/dev/null | sum), image is $2, $N blocks"
# Frameo puts the original recovery back at startup. Let it finish first.
i=0
while [ "$(getprop init.svc.flash_recovery)" = running ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
[ $i -lt 60 ] || fail "Frameo is still busy with the recovery slot"
if [ "$1" != write ]; then echo "SLOT OK (checked only, nothing written)"; exit 0; fi

dd if=$F of=$P bs=16384 2>/dev/null
sync
echo 3 > /proc/sys/vm/drop_caches
if [ "$(dd if=$P bs=16384 count=$N 2>/dev/null | sum)" = "$2" ]; then echo "SLOT OK, written and read back"
else echo "WRITE FAILED: the slot does not match. Frameo still starts normally."; exit 1; fi
