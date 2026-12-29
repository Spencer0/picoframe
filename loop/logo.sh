# On the frame, as root. Changes the power-on picture, and nothing else.
#   logo.sh check|write HEAD WANT   logo.part over the two pictures in `resource`
# HEAD is the checksum of what comes before the pictures: the hardware description U-Boot
# needs. It must be there unharmed, and is never written to. WANT is of all that plus the
# pictures in logo.part.
D=/data/local/tmp/fr
F=$D/logo.part
FIRST=211
COUNT=308
sum() { md5sum | cut -c1-32; }
fail() { echo "NOT WRITTEN: $1"; exit 1; }
first() { dd if=$P bs=512 count=$1 2>/dev/null | sum; }

L=$(ls -l /dev/block/platform/1021c000.rksdmmc/by-name/resource)
P=${L##*-> }
DEV=${P#/dev/block/}
[ -b "$P" ] || fail "cannot find the resource partition"
[ "$(cat /sys/class/block/$DEV/size)" = 32768 ] || fail "the resource partition has the wrong size"
[ "$(cat /sys/class/block/$DEV/start)" = 32768 ] || fail "the resource partition is not where the partition map says"
# checks start
[ "$(stat -c %s $F)" = $((COUNT * 512)) ] || fail "the picture has the wrong size"
[ "$(first $FIRST)" = "$2" ] || fail "the hardware description does not match the backup"
[ "$( (dd if=$P bs=512 count=$FIRST; cat $F) 2>/dev/null | sum)" = "$3" ] || fail "the picture arrived damaged"
[ "$(first $((FIRST + COUNT)))" = "$3" ] && echo "this picture is there already"
if [ "$1" != write ]; then echo "LOGO OK (checked only, nothing written)"; exit 0; fi

# This dd has no conv=notrunc. A partition cannot be cut short, so it is not needed.
dd if=$F of=$P bs=512 seek=$FIRST || fail "dd did not write"
sync
echo 3 > /proc/sys/vm/drop_caches
if [ "$(first $FIRST)" = "$2" ] && [ "$(first $((FIRST + COUNT)))" = "$3" ]; then echo "LOGO OK, written and read back"
else echo "WRITE FAILED: the resource partition does not match. Do not restart the frame; write it again."; exit 1; fi
