### Шаг 1. Подготовка хост-системы и клонирование Buildroot

На рабочем компьютере (рекомендуется, например, Linux, Arch Linux) установите необходимые базовые инструменты ( `base-devel`, `git`, `dtc`, `u-boot-tools`).


```
# Клонирование официального репозитория Buildroot
git clone https://git.buildroot.net/buildroot
cd buildroot
```

### Шаг 2. Применение схемы платы

В Buildroot встроены готовые профили для различных устройств. Замените дефолтную конфигурацию для Lichee Pi Zero:


```
make licheepi_zero_defconfig
```

### Шаг 3. Настройка ядра и пакета (Menuconfig)

Для реализации отладочной активности (SSH через USB и TFTP) необходимо реализовать все возможные варианты:

1. **Настройка ядра Linux ( `make linux-menuconfig`):**
    
    - Включите поддержку USB-гаджетов:`Device Drivers` $\rightarrow$ `USB support` $\rightarrow$ `USB Gadget Support` $\rightarrow$ `Ethernet Gadget (with CDC Ethernet support)`.
        
    - Настройте режим MUSB-контроллера Allwinner `Gadget only`или убедитесь в корректности режима `Dual Role`.
        
2. **Настройка пользовательского окружения ( `make menuconfig`):**
    
    - `Target packages` $\rightarrow$ `Networking applications` $\rightarrow$ `dropbear`(SSH-сервер).
        
    - Включите поддержку сетевой службы (включая клиент`tftp` BusyBox через`make busybox-menuconfig` $\rightarrow$ `Networking Utilities` $\rightarrow$ `tftp`).
        

## 🔌 Сетевая инфраструктура и Автозапуск (Оверлей)

Чтобы плата сразу после загрузки подняла виртуальную сеть по USB и запустила SSH-сервер, используется механизм **Root FileSystem Overlay** .

1. создать оверлея в корне проекта:
    
    
    ```
    mkdir -p board/licheepi/rootfs_overlay/etc/init.d
    ```
    
2. Укажите путь к оверлею в основном меню Buildroot:
    
    - `System configuration` $\rightarrow$ `Root filesystem overlay directories` $\rightarrow$вписать путь`board/licheepi/rootfs_overlay` .
        

### Скрипт создания`S99sshelp`

Создайте в скрипте `board/licheepi/rootfs_overlay/etc/init.d/S99sshelp`скрипта автозапуска со следующим содержимым:


```
#!/bin/sh

case "$1" in
    start)
        echo "Starting custom networking and SSH services..."
        modprobe g_ether                    # Активация USB Gadget Ethernet драйвера
        ifconfig usb0 192.168.0.2 netmask 255.255.255.0 up # Назначение статического IP плате
        dropbear -R -B                      # Запуск SSH-сервера (Dropbear)
        ;;
    stop)
        ;;
    *)
        echo "Usage: $0 {start|stop}"
        exit 1
        ;;
esac
```

_Не забудьте выдать скрипту права на исполнение ( `chmod +x`)._

## 🔄 Настройка схем A/B обновлений и U-Boot


### 📂 Конфигурация структуры SD-карты (`genimage.cfg`)

```cfg
image sdcard.img {
    hdimage {
    }

    partition u-boot {
        in-partition-table = "no"
        image = "u-boot-sunxi-with-spl.bin"
        offset = 8K
        size = 504K
    }

    partition rootfs_A {
        partition-type = 0x83
        image = "rootfs.ext4"
        offset = 1M
        size = 256M
    }

    partition rootfs_B {
        partition-type = 0x83
        image = "rootfs.ext4"
        size = 256M
    }
}

```

#### Назначение элементов разметки:

1. **Загрузчик (`u-boot`)**:
* Записывается в «сырую» область накопителя по смещению `offset = 8K` в обход таблицы разделов (`in-partition-table = "no"`). Содержит бинарник `u-boot-sunxi-with-spl.bin`, необходимый процессору для первичной инициализации железа и оперативной памяти.


2. **Системный слот A (`rootfs_A`)**:
* Основной корневой раздел (`EXT4`, тип `0x83` — Linux Native) фиксированного размера 256 МБ. Начинается со смещения `offset = 1M`, оставляя безопасную «мертвую зону» для служебных данных и переменных окружения U-Boot.


3. **Системный слот B (`rootfs_B`)**:
* Резервный зеркальный корневой раздел (`EXT4`, размер 256 МБ). Используется агентом SWUpdate для безопасной фоновой записи новой версии прошивки в рамках A/B стратегии.

### 1. Конфигурация U-Boot Environment ( `fw_env.config`)

Для взаимодействия утилит управления окружением ( `fw_setenv`, `fw_printenv`) и SWUpdate работающего Linux создайте файл `board/licheepi/rootfs_overlay/etc/fw_env.config`:


```
/dev/mmcblk0 0x88000 0x20000
```

_Где `/dev/mmcblk0`— вся SD-карта целиком, `0x88000`(544 КБ) — размещение «сырой» области Environment, `0x20000`(128 КБ) — размер выделенного сектора._

### 2. Скрипт загрузки U-Boot ( `boot.cmd`)

Для реализации переключения активного раздела ( `rootfs_A`или `rootfs_B`) и защиты от зависимостей (откат) создайте файл `board/licheepi/boot.cmd`:


```
# 1. Инициализация переменных по умолчанию
if test -z "${ustate}"; then setenv ustate "A"; saveenv; fi
if test -z "${bootcount}"; then setenv bootcount 0; saveenv; fi

# 2. Инкремент счетчика попыток загрузки
setexpr bootcount ${bootcount} + 1
saveenv

# 3. Логика защиты от "окирпичивания" (Rollback при зависании)
if test ${bootcount} -gt 3; then
    echo "--- КРИТИЧЕСКАЯ ОШИБКА: Загрузка не удалась. Откат на резервный раздел! ---"
    if test "x${ustate}" = "xA"; then setenv ustate "B"; else setenv ustate "A"; fi
    setenv bootcount 0
    saveenv
    reset
fi

# 4. Выбор физического раздела на основе активного слота
if test "x${ustate}" = "xA"; then 
    setenv rootpart "1"
else 
    setenv rootpart "2"
fi

echo "--- Загрузка из слота ${ustate} (Раздел /dev/mmcblk0p${rootpart}) ---"

# 5. Параметры командной строки ядра
setenv bootargs console=ttyS0,115200 panic=5 console=tty0 rootwait root=/dev/mmcblk0p${rootpart} earlyprintk rw

# 6. Загрузка ядра и дерева устройств из корневой файловой системы ext4
ext4load mmc 0:${rootpart} 0x41000000 /boot/zImage
ext4load mmc 0:${rootpart} 0x41800000 /boot/sun8i-v3s-licheepi-zero-dock.dtb

# 7. Запуск ядра Linux
bootz 0x41000000 - 0x41800000
```

### 3. Автоматическая компиляция скрипта в`boot.scr`

U-Boot не читает `boot.cmd`напрямую — ему необходим бинарный файл `boot.scr`. Создаем скрипт `board/licheepi/post-image.sh`:


```
#!/bin/sh
BOARD_DIR="$(dirname $0)"
MKIMAGE=${HOST_DIR}/bin/mkimage
${MKIMAGE} -A arm -O linux -T script -C none -n "Lichee Pi Boot Script" -d board/sipeed/licheepi_zero/boot.cmd ${TARGET_DIR}/boot/boot.scr
```

Укажите путь к этому скрипту в `make menuconfig`:

- `System configuration` $\rightarrow$ `Custom scripts to run after creating filesystem images` $\rightarrow$Укажите путь к `board/licheepi/post-image.sh`.
    

## 📦 Сборка и прошивка базового образа

1. Запустите компиляцию проекта:
    
    
    ```
    make
    ```
    
2. После завершения сборки готовый образ `sdcard.img`создается в директории `output/images/`.
    
3. Запишите образ на SD-карту с помощью утилит `dd`(обязательно выполните `sync`перед извлечением):
    
    
    ```
    sudo dd if=output/images/sdcard.img of=/dev/sdX bs=4M status=progress conv=fsync
    ```
    

## 🔄 Создание и накатывание OTA-обновлений (.swu)

Для обновления компонентов системы без перепрошивки всей флешки используется фреймворк **SWUpdate** .

### 1. Создание манифеста`sw-description`

Создайте файловый манифест (например, для обновления файла устройства дерева или корневой файловой системы):


```
software = {
    version = "1.2";
    hardware-compatibility: [ "licheepi,licheepi-zero" ];

    files: (
        {
            filename = "sun8i-v3s-licheepi-zero-dock.dtb";
            path = "/boot/sun8i-v3s-licheepi-zero-dock.dtb";
            device = "/dev/mmcblk0p2"; 
            filesystem = "ext4";
        }
    );
};
```

### 2. Упаковка архива .swu (критическое правило порядка файлов)

Архив `.swu`собирается через `cpio`. **Строгое правило:** файл `sw-description`обязан располагаться на первом месте в архиве, иначе парсер SWUpdate отклонит пакет.


```
# Упаковка файлов в контейнер обновления
for f in sw-description sun8i-v3s-licheepi-zero-dock.dtb; do echo $f; done | cpio -ov -H newc > update.swu
```

_(Флаг `-H newc`задает обязательный формат заголовков СВР4)._

### 3. Передача и установка на плате.

1. Поместите файл `update.swu`в корневую папку TFTP-сервера на хосте (обычно `/srv/tftp/`).
    
2. На плате (подключившись по SSH или UART) скачайте файл во временную память ( `/tmp`):
    
    
    ```
    cd /tmp
    tftp -g -r update.swu 192.168.0.1
    ```
    
3. Запустите процесс установки:
    
    
    ```
    swupdate -i update.swu -v
    ```
    

## 💡 Полезные команды (Шпаргалка)

### На хост-компьютере (Arch Linux):

- **`ip link show`**— просмотр доступных сетевых интерфейсов.
    
- **`lsblk`**— определение имени подключенной SD-карты перед прошивкой.
    
- **`ssh root@192.168.0.2`**— подключение к плате по SSH.
    
- **`ssh-keygen -R 192.168.0.2`**— очистка старого ключа хоста по SSH после перепрошивки флешки.
    

### В консоли платы (UART/SSH):

- **`picocom -b 115200 /dev/ttyUSB0`**— подключение к отладочному UART-порту платы.
    
- **`fw_printenv`/ `fw_setenv`**— чтение и запись приложения окружения U-Boot из работающего Linux.
    
- **`tftp -g -r <файл> 192.168.0.1`**— скачивание файла с хоста по протоколу TFTP.


## 📡 Работа с I2C-шиной и периферией

Проект переходит к этапу интеграции внешних I2C-модулей. Ниже — архитектурное разделение подходов: датчики освещённости и радио реализуются через **самописные драйверы ядра** на базе подсистемы **IIO** (Industrial I/O), а OLED-экран управляется из пользовательского пространства готовым приложением.

### 🔌 Перечень I2C-модулей и подходы

| Модуль      | Адрес  | Назначение          | Реализация                                                                                                        |
| ----------- | ------ | ------------------- | ----------------------------------------------------------------------------------------------------------------- |
| **SSD1306** | `0x3C` | OLED-дисплей 128×64 | **Userspace**: приложение [`ssd1306_linux`](https://github.com/armlabs/ssd1306_linux) напрямую через `/dev/i2c-0` |
| **TSL2591** | `0x29` | Датчик освещённости | **Kernelspace**: самописный драйвер на базе **IIO**                                                               |
| **TEA5767** | `0x60` | FM-радио тюнер      | **Kernelspace**: самописный драйвер на базе **IIO**                                                               |

---

### ⚙️ 1. Активация I2C в Buildroot

#### 1.1 Настройка ядра (`make linux-menuconfig`)

Необходимо включить поддержку I2C-контроллера Allwinner и драйверы устройств:


Device Drivers
├── I2C support
   ├── I2C device interface  ---> [*]
   ├── I2C bus multiplexing support  ---> [*]
   └── I2C Hardware Bus support
      ├── <*> Marvell mv64xxx I2C Controller
      └── <*> Allwinner sun6i internal P2WI controller





#### 1.2 Пользовательское окружение (`make menuconfig`)

Добавьте утилиты для работы с I2C:


Target packages
└── Hardware handling
   └── [*] i2c-tools



### 🌳 2. Инициализация в дереве устройств (Device Tree)

Отредактируем дерево устройств и добавим в него, наши датчики 

#### 2.1 Фрагмент Device Tree (`sun8i-v3s-licheepi-zero-dock.dts`)

```dts
&i2c0 {
	status = "okay";

	light_sensor@29 {
		compatible = "zha,tsl2591";
		reg = <0x29>;
    };
    	tea5767@60 {
        compatible = "zha,tea5767";
        reg = <0x60>;
    };
};

```



---

### 🔧 3. Сборка и проверка

1. Пересоберите образ:
   ```bash
	make
   ```
   (или `make` если менялись только конфиги ядра).

2. После загрузки платы проверьте наличие шины:
   ```bash
   ls /dev/i2c-0

   ```

3. Сканируйте шину I2C0 на предмет подключённых устройств:
   ```bash
   i2cdetect -y 0
   ```
   Вы должны увидеть метки `3c`, `29` и `60` в соответствующих ячейках сетки.


---

### 📋 Полезные команды (шпаргалка по I2C)

| Команда | Описание |
|---------|----------|
| `i2cdetect -y 1` | Сканирование шины I2C1 |
| `i2cdump -y 1 0x3c` | Дамп регистров устройства `0x3C` |
| `i2cget -y 1 0x29 0x00` | Чтение регистра `0x00` с TSL2591 |
| `i2cset -y 1 0x60 0x00 0x01` | Запись в регистр TEA5767 |
| `dmesg \| grep i2c` | Проверка инициализации шины и драйверов |

