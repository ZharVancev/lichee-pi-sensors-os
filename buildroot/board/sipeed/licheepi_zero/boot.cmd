if test -z "${ustate}"; then setenv ustate "A"; saveenv; fi
if test -z "${bootcount}"; then setenv bootcount 0; saveenv; fi

setexpr bootcount ${bootcount} + 1
saveenv

if test ${bootcount} -gt 3; then
    echo "--- КРИТИЧЕСКАЯ ОШИБКА: Загрузка сорвалась. Откат на другой раздел! ---"
    if test "x${ustate}" = "xA"; then setenv ustate "B"; else setenv ustate "A"; fi
    setenv bootcount 0
    saveenv
    reset
fi

if test "x${ustate}" = "xA"; then
    setenv rootpart "1"
else
    setenv rootpart "2"
fi

echo "--- Загрузка из слота ${ustate} (Раздел /dev/mmcblk0p${rootpart}) ---"

setenv bootargs console=ttyS0,115200 panic=5 console=tty0 rootwait root=/dev/mmcblk0p${rootpart} earlyprintk rw

ext4load mmc 0:${rootpart} 0x41000000 /boot/zImage
ext4load mmc 0:${rootpart} 0x41800000 /boot/sun8i-v3s-licheepi-zero-dock.dtb

bootz 0x41000000 - 0x41800000
