# Полный туториал: пишем I2C-драйвер датчика освещённости TSL2591 для Linux

> **Цель:** написать модуль ядра Linux, который управляет датчиком освещённости **TSL2591** (AMS/Avago) по шине I2C, читает значение видимого + ИК-спектра через регистр Ch0 и выдаёт данные через интерфейс `sysfs` (фреймворк IIO).

---

## Содержание

1. [Что такое TSL2591 и как он работает](#1-что-такое-tsl2591)
2. [Общая архитектура Linux-драйвера](#2-архитектура-драйвера)
3. [Разбор кода: заголовки и константы](#3-заголовки-и-константы)
4. [Разбор кода: структуры данных](#4-структуры-данных)
5. [Разбор кода: SMBus-обмен по I2C](#5-smbus-обмен-по-i2c)
6. [Разбор кода: чтение данных с датчика](#6-чтение-данных-с-датчика)
7. [Разбор кода: фреймворк IIO](#7-фреймворк-iio)
8. [Разбор кода: probe — инициализация](#8-probe)
9. [Разбор кода: Device Tree и регистрация](#9-device-tree)
10. [Makefile](#10-makefile)
11. [Device Tree Overlay](#11-device-tree-overlay)
12. [Сборка, загрузка и тестирование](#12-сборка-и-тестирование)

---

## 1. Что такое TSL2591

**TSL2591** — это цифровой датчик освещённости от AMS (бывший Avago). Он измеряет интенсивность света в диапазоне видимого и инфракрасного спектра и передаёт данные по шине **I2C**.

### Ключевые особенности

- **I2C-адрес:** `0x29` (7-битный адрес, фиксированный).
- **Два фотодиода:**
  - **Ch0** — полный спектр (видимый + ИК)
  - **Ch1** — только инфракрасный спектр
- **Разрешение:** до 16 бит на канал.
- **Диапазон:** от 0 до ~88000 люкс (зависит от усиления и времени интеграции).
- **Встроенный АЦП:** данные готовы в цифровом виде, никакой аналоговой обработки не нужно.
- **Управление:** через регистры, доступные по I2C.

### Регистры TSL2591

Все регистры доступны через специальный **бит команды** (`0xA0`), который нужно устанавливать перед адресом регистра.

| Адрес | Название | Назначение |
|-------|----------|------------|
| `0x00` | `ENABLE` | Включение/выключение датчика, прерывания, ALS |
| `0x01` | `CONFIG` | Время интеграции (ITIME) и усиление (AGAIN) |
| `0x0C` | `AID` | ID датчика (для проверки подлинности) |
| `0x14` | `C0DATAL` | Младший байт канала Ch0 (видимый + ИК) |
| `0x15` | `C0DATAH` | Старший байт канала Ch0 |
| `0x16` | `C1DATAL` | Младший байт канала Ch1 (только ИК) |
| `0x17` | `C1DATAH` | Старший байт канала Ch1 |

### Бит команды (`COMMAND_BIT = 0xA0`)

TSL2591 использует особый протокол: перед адресом регистра нужно установить бит команды:

```
Адрес регистра для чтения/записи = COMMAND_BIT | адрес_регистра
```

`0xA0` в двоичном виде: `1010 0000`
- Бит 7 (`1`) — бит команды (Command Bit), всегда 1
- Бит 6 (`0`) — тип транзакции (0 = нормальная)
- Биты 5–4 (`10`) — режим (10 = повторяющееся чтение/запись)
- Биты 3–0 — адрес регистра

### Регистр ENABLE (`0x00`)

Управляет питанием и режимом работы:

| Бит | Название | Значение |
|-----|----------|----------|
| 0 | `PON` | Power ON: 1 = включить датчик |
| 1 | `AEN` | ALS Enable: 1 = включить измерение освещённости |
| 2 | `AIEN` | ALS Interrupt Enable |
| 4 | `SAI` | Sleep After Interrupt |

Для включения датчика и запуска измерений пишем `0x03`:
- Бит 0 (`PON`) = 1 → включаем питание
- Бит 1 (`AEN`) = 1 → включаем ALS
- `0x03` = `0000 0011`

### Регистр CONFIG (`0x01`)

Управляет чувствительностью:
- **AGAIN** (усиление): 1×, 25×, 428×, 9876×
- **ATIME** (время интеграции): от 100 мс до 600 мс

В нашем простом драйвере мы используем значения по умолчанию (усиление 1×, время 100 мс).

### Чтение данных

Ch0 (видимый + ИК) — 16-битное значение, хранится в двух регистрах:
- `C0DATAL` (`0x14`) — младший байт
- `C0DATAH` (`0x15`) — старший байт

Формула: `value = C0DATAH << 8 | C0DATAL`

Но `i2c_smbus_read_word_data()` делает это автоматически — читает два байта и собирает 16-битное слово.

---

## 2. Архитектура драйвера

### Общая схема

```
Пользователь
     |
     v
cat /sys/bus/iio/devices/iio:deviceX/in_illuminance_raw
     |
     v
Фреймворк IIO (ядро)
     |
     v
Наш драйвер: tsl2591_read_raw()
     |
     v
SMBus/I2C subsystem (ядро)
     |
     v
Шина I2C на плате
     |
     v
Датчик TSL2591 (железо)
```

### Отличия от TEA5767

| | TEA5767 | TSL2591 |
|---|---|---|
| **Тип устройства** | FM-тюнер | Датчик освещённости |
| **I2C-адрес** | `0x60` | `0x29` |
| **Протокол** | Raw I2C (5 байт блоками) | SMBus (регистровый доступ) |
| **Функции ядра** | `i2c_master_send/recv` | `i2c_smbus_read_word_data`, `i2c_smbus_write_byte_data` |
| **Инициализация** | Настройка частоты | Включение питания (`0x03` в ENABLE) |
| **IIO-тип** | `IIO_COUNT` | `IIO_LIGHT` |
| **Файл sysfs** | `in_count_raw` | `in_illuminance_raw` |
| **Сложность** | Сканирование эфира в цикле | Одно чтение регистра |

---

## 3. Заголовки и константы

```c
#include <linux/i2c.h>          // I2C/SMBus API
#include <linux/iio/iio.h>      // IIO API
#include <linux/iio/sysfs.h>    // Макросы sysfs для IIO
#include <linux/init.h>         // module_init, module_exit
#include <linux/module.h>       // MODULE_*
```

**Заголовки те же, что и в TEA5767**, потому что оба драйвера используют I2C + IIO. Но `linux/delay.h` здесь не нужен — TSL2591 не требует задержек в коде (время интеграции обеспечивается железом).

```c
#define DRIVER_NAME "tsl2591"
```

Имя драйвера. Используется в логах и как имя устройства в IIO.

```c
#define TSL2591_COMMAND_BIT 0xA0
```

Бит команды. Перед каждым обращением к регистру нужно объединить его с адресом регистра через `|`.

```c
#define TSL2591_REG_ENABLE 0x00
#define TSL2591_REG_CHAN0_LOW 0x14
```

- `ENABLE` — регистр управления питанием.
- `CHAN0_LOW` — младший байт канала Ch0. `i2c_smbus_read_word_data` прочитает и младший, и старший байт автоматически.

---

## 4. Структуры данных

```c
struct tsl2591_data {
    struct i2c_client *client;
};
```

Точно такая же структура, как в TEA5767. Хранит указатель на I2C-клиент для последующих обращений к датчику.

**Почему так просто?** Потому что TSL2591 не требует хранения состояния (в отличие от TEA5767, где нужно было помнить текущую частоту PLL). Всё состояние хранится в регистрах самого датчика.

---

## 5. SMBus-обмен по I2C

### SMBus vs Raw I2C

**SMBus** — это подмножество I2C со стандартизированными командами. Linux предоставляет удобные функции:

| Функция | Назначение |
|---------|------------|
| `i2c_smbus_read_byte_data(client, reg)` | Прочитать 1 байт из регистра |
| `i2c_smbus_read_word_data(client, reg)` | Прочитать 2 байта (16 бит) из регистра |
| `i2c_smbus_write_byte_data(client, reg, val)` | Записать 1 байт в регистр |
| `i2c_smbus_write_word_data(client, reg, val)` | Записать 2 байта в регистр |

В TEA5767 мы использовали `i2c_master_send/recv` — это **raw I2C**, где мы сами формируем все байты. В TSL2591 используем **SMBus** — ядро само формирует правильную последовательность байт.

### Запись в регистр ENABLE

```c
i2c_smbus_write_byte_data(client, TSL2591_COMMAND_BIT | TSL2591_REG_ENABLE, 0x03);
```

Что происходит на шине I2C:

```
[START] [ADDR+W] [COMMAND_BIT|REG] [DATA] [STOP]
[START] [0x52]   [0xA0]            [0x03] [STOP]
```

- `0x52` = `0x29 << 1` — адрес TSL2591 с битом записи.
- `0xA0` — бит команды + адрес регистра ENABLE (`0x00`).
- `0x03` — данные: включаем питание (`PON=1`) и ALS (`AEN=1`).

### Чтение слова из регистра

```c
i2c_smbus_read_word_data(client, TSL2591_COMMAND_BIT | TSL2591_REG_CHAN0_LOW);
```

Что происходит на шине:

```
[START] [ADDR+W] [COMMAND_BIT|REG] [START] [ADDR+R] [DATA_LOW] [DATA_HIGH] [STOP]
```

- Сначала пишем адрес регистра (`0xA0 | 0x14 = 0xB4`).
- Потом читаем 2 байта: младший и старший.
- Функция возвращает `data_high << 8 | data_low` — готовое 16-битное число.

**Важно:** `i2c_smbus_read_word_data` возвращает `s32` (знаковое 32-битное). Если результат отрицательный — это код ошибки. Если положительный — это прочитанное 16-битное значение.

---

## 6. Чтение данных с датчика

```c
static int tsl2591_read_raw(struct iio_dev *indio_dev,
                            struct iio_chan_spec const *chan,
                            int *val, int *val2, long mask) {
    struct tsl2591_data *data = iio_priv(indio_dev);
    int ret;
```

### Получаем указатель на наши данные

```c
    struct tsl2591_data *data = iio_priv(indio_dev);
```

То же самое, что и в TEA5767. `iio_priv()` извлекает указатель на `struct tsl2591_data`, который мы спрятали внутри IIO-устройства при создании.

### Switch по типу запроса

```c
    switch (mask) {
    case IIO_CHAN_INFO_RAW:
```

Пользователь читает «сырое» (`RAW`) значение. Для канала типа `IIO_LIGHT` IIO создаст файл `in_illuminance_raw`.

### Чтение данных

```c
        ret = i2c_smbus_read_word_data(data->client,
                                       TSL2591_COMMAND_BIT | TSL2591_REG_CHAN0_LOW);
        if (ret < 0)
            return -EIO;
```

- `data->client` — наш I2C-клиент (сохранён в `probe()`).
- `TSL2591_COMMAND_BIT | TSL2591_REG_CHAN0_LOW` = `0xA0 | 0x14` = `0xB4` — адрес регистра с установленным битом команды.
- `ret < 0` — проверка ошибки. SMBus-функции возвращают отрицательные коды ошибок (`-EIO`, `-ENODEV` и т.д.).

### Возврат значения

```c
        *val = ret;
        return IIO_VAL_INT;
```

- `*val = ret` — через указатель передаём прочитанное 16-битное значение обратно в IIO.
- `return IIO_VAL_INT` — сообщаем IIO, что вернули целое число (тип `int`).

### Обработка неизвестных запросов

```c
    default:
        return -EINVAL;
    }
}
```

Если пользователь (или IIO) запросил что-то другое (например, `IIO_CHAN_INFO_SCALE` для калибровки), возвращаем ошибку `EINVAL` (Invalid argument).

---

## 7. Фреймворк IIO

### Описание канала

```c
static const struct iio_chan_spec tsl2591_channels[] = {
    {
        .type = IIO_LIGHT,
        .indexed = 1,
        .channel = 0,
        .info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
    },
};
```

- `.type = IIO_LIGHT` — тип канала: освещённость. IIO автоматически создаст файл `in_illuminance_raw`.
- `.indexed = 1` — канал имеет индекс.
- `.channel = 0` — индекс канала (0).
- `.info_mask_separate = BIT(IIO_CHAN_INFO_RAW)` — канал поддерживает чтение только `RAW`-значения.

**Почему `IIO_LIGHT`, а не `IIO_COUNT`?**

В TEA5767 мы считали количество станций — это `IIO_COUNT` (счётчик). Здесь мы измеряем освещённость — это `IIO_LIGHT`. IIO использует тип канала для именования файла в `sysfs`:
- `IIO_COUNT` → `in_count_raw`
- `IIO_LIGHT` → `in_illuminance_raw`
- `IIO_TEMP` → `in_temp_raw`
- `IIO_VOLTAGE` → `in_voltage0_raw`

### IIO info

```c
static const struct iio_info tsl2591_info = {
    .read_raw = tsl2591_read_raw,
};
```

Структура с коллбэками. Когда пользователь читает `in_illuminance_raw`, IIO вызывает нашу `tsl2591_read_raw()`.

---

## 8. Probe — инициализация драйвера

```c
static int tsl2591_probe(struct i2c_client *client) {
    struct iio_dev *indio_dev;
    struct tsl2591_data *data;
    int ret;
```

### Создание IIO-устройства

```c
    indio_dev = devm_iio_device_alloc(&client->dev, sizeof(struct tsl2591_data));
    if (!indio_dev)
        return -ENOMEM;
```

Точно так же, как в TEA5767:
- `devm_iio_device_alloc()` — выделяет память для IIO-устройства и наших данных.
- `devm_` — managed-ресурс, автоматически освобождается при выгрузке.
- `sizeof(struct tsl2591_data)` — размер наших private-данных.

### Сохраняем указатели

```c
    data = iio_priv(indio_dev);
    data->client = client;
    i2c_set_clientdata(client, indio_dev);
```

- `data = iio_priv(indio_dev)` — получаем указатель на `struct tsl2591_data`.
- `data->client = client` — сохраняем I2C-клиент для будущих обращений.
- `i2c_set_clientdata()` — связываем I2C-клиент с IIO-устройством.

### Включение датчика

```c
    ret = i2c_smbus_write_byte_data(
        client, TSL2591_COMMAND_BIT | TSL2591_REG_ENABLE, 0x03);
    if (ret < 0) {
        pr_err("TSL2591: Failed to power on sensor\n");
        return ret;
    }
```

**Это ключевое отличие от TEA5767.** В TEA5767 мы просто настраивали частоту. Здесь мы **включаем датчик**:

- `TSL2591_COMMAND_BIT | TSL2591_REG_ENABLE` = `0xA0 | 0x00` = `0xA0` — адрес регистра ENABLE с битом команды.
- `0x03` — включаем питание (`PON=1`, бит 0) и ALS-измерение (`AEN=1`, бит 1).

Если запись не удалась — датчик не отвечает, возвращаем ошибку.

### Настройка IIO

```c
    indio_dev->name = DRIVER_NAME;
    indio_dev->info = &tsl2591_info;
    indio_dev->modes = INDIO_DIRECT_MODE;
    indio_dev->channels = tsl2591_channels;
    indio_dev->num_channels = ARRAY_SIZE(tsl2591_channels);
```

Идентично TEA5767:
- `->name` — имя устройства (`"tsl2591"`).
- `->info` — коллбэки (наша `tsl2591_read_raw`).
- `->modes = INDIO_DIRECT_MODE` — доступ через sysfs.
- `->channels` — массив каналов.
- `ARRAY_SIZE()` — количество каналов.

### Регистрация в ядре

```c
    ret = devm_iio_device_register(&client->dev, indio_dev);
    if (ret < 0) {
        pr_err("TSL2591: Failed to register IIO device\n");
        return ret;
    }
```

Регистрируем IIO-устройство. После этого в `/sys/bus/iio/devices/` появится папка `iio:deviceX` с файлом `in_illuminance_raw`.

```c
    pr_info("TSL2591: Driver successfully loaded, powered on, and listening!\n");
    return 0;
}
```

---

## 9. Device Tree и регистрация драйвера

### Device Tree match

```c
static const struct of_device_id tsl2591_of_match[] = {
    {.compatible = "ams,tsl2591"},
    {},
};
MODULE_DEVICE_TABLE(of, tsl2591_of_match);
```

- `.compatible = "ams,tsl2591"` — строка совместимости. Ядро ищет в Device Tree узел с `compatible = "ams,tsl2591"` и вызывает наш `probe()`.
- `{}` — терминатор массива.
- `MODULE_DEVICE_TABLE(of, ...)` — экспортируем таблицу для автозагрузки через `modprobe`.

### Структура драйвера

```c
static struct i2c_driver tsl2591_driver = {
    .driver = {
        .name = DRIVER_NAME,
        .of_match_table = tsl2591_of_match,
    },
    .probe = tsl2591_probe,
};
```

- `struct i2c_driver` — описание I2C-драйвера.
- `.driver.name` — имя для отображения в `lsmod`.
- `.driver.of_match_table` — таблица совместимости с Device Tree.
- `.probe` — функция инициализации.

### Регистрация

```c
module_i2c_driver(tsl2591_driver);
```

Макрос, который автоматически регистрирует драйвер при загрузке модуля и удаляет при выгрузке.

### Мета-информация

```c
MODULE_AUTHOR("Embedded Developer");
MODULE_DESCRIPTION("TSL2591 Light Sensor IIO Driver");
MODULE_LICENSE("GPL");
```

- `MODULE_LICENSE("GPL")` — **обязательно**. Без него ядро откажется загружать модуль.

---

## 10. Makefile

```makefile
obj-m += tsl2591.o

all:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean
```

Идентичен TEA5767, только имя объекта изменилось: `tsl2591.o` вместо `tea5767.o`.

---

## 11. Device Tree Overlay

Создайте файл `tsl2591.dts`:

```dts
/dts-v1/;
/plugin/;

/ {
    compatible = "brcm,bcm2835";  // Замените на вашу плату!

    fragment@0 {
        target = <&i2c1>;
        __overlay__ {
            #address-cells = <1>;
            #size-cells = <0>;

            tsl2591: tsl2591@29 {
                compatible = "ams,tsl2591";
                reg = <0x29>;
                status = "okay";
            };
        };
    };
};
```

### Разбор

- `target = <&i2c1>;` — вставляем узел в шину `i2c1`.
- `tsl2591@29` — имя узла, `@29` — I2C-адрес TSL2591 (`0x29`).
- `compatible = "ams,tsl2591";` — строка для сопоставления с драйвером.
- `reg = <0x29>;` — I2C-адрес устройства.

### Компиляция

```bash
dtc -I dts -O dtb -o tsl2591.dtbo tsl2591.dts
sudo cp tsl2591.dtbo /boot/overlays/
```

Добавьте в `/boot/config.txt`:
```
dtoverlay=tsl2591
```

---

## 12. Сборка и тестирование

### Сборка

```bash
make
```

Появится `tsl2591.ko`.

### Загрузка

```bash
sudo insmod tsl2591.ko
```

Проверьте лог:
```bash
dmesg | tail
```

Должно быть:
```
TSL2591: Probe started. Initializing sensor...
TSL2591: Driver successfully loaded, powered on, and listening!
```

### Поиск IIO-устройства

```bash
ls /sys/bus/iio/devices/
```

Увидите `iio:device0` (или другой номер).

### Чтение освещённости

```bash
cat /sys/bus/iio/devices/iio:device0/in_illuminance_raw
```

Выведет число от 0 до 65535 — сырые данные с фотодиода Ch0 (видимый + ИК спектр).

### Проверка I2C-адреса

Если драйвер не загружается:
```bash
sudo i2cdetect -y 1
```

Должны увидеть `29` в таблице — это TSL2591.

### Выгрузка

```bash
sudo rmmod tsl2591
```

---

## Частые ошибки

| Ошибка | Причина |
|--------|---------|
| `insmod: ERROR` | Нет `MODULE_LICENSE("GPL")` или не установлены `linux-headers` |
| `TSL2591: Failed to power on sensor` | Нет связи по I2C — проверьте провода, питание (`i2cdetect -y 1`) |
| Файл `in_illuminance_raw` не появляется | Device Tree не применён или `compatible` не совпадает |
| Всегда возвращает 0 | Датчик в тёмноте или не включился — проверьте `0x03` в ENABLE |
| Значения слишком малы/велики | Настройте усиление (AGAIN) и время интеграции (ATIME) через регистр CONFIG |

---

## Сравнение с TEA5767: что общее, что разное

### Общее (шаблон драйвера)

```
┌─────────────────────────────────────────┐
│  Заголовки: linux/i2c.h, linux/iio/*.h  │
│  Структура: struct xxx_data { i2c_client* }│
│  IIO: devm_iio_device_alloc()           │
│  IIO: iio_priv(), i2c_set_clientdata()  │
│  IIO: каналы, info, регистрация         │
│  DT: of_device_id, compatible           │
│  i2c_driver: .probe, .driver            │
│  module_i2c_driver()                    │
│  MODULE_LICENSE("GPL")                  │
└─────────────────────────────────────────┘
```

### Различия

| Аспект | TEA5767 | TSL2591 |
|--------|---------|---------|
| **Протокол I2C** | Raw: `i2c_master_send/recv` (5 байт) | SMBus: `i2c_smbus_read/write_*` (регистры) |
| **Инициализация** | Настройка PLL-частоты | Включение питания (`0x03` → ENABLE) |
| **Чтение данных** | Цикл сканирования (~5 сек) | Одна команда, мгновенно |
| **Сложность логики** | Высокая (автопоиск, пороги, флаги) | Низкая (прочитал регистр — готово) |
| **IIO-тип** | `IIO_COUNT` → `in_count_raw` | `IIO_LIGHT` → `in_illuminance_raw` |
| **Задержки** | `msleep(100)` в цикле | Не нужны |
| **Регистры** | Своя битовая карта (MUTE, SEARCH, PLL) | Стандартные регистры датчика |

---

## Итоговая схема работы

```
1. Пользователь: cat /sys/.../in_illuminance_raw
2. IIO вызывает tsl2591_read_raw()
3. tsl2591_read_raw():
   a. Вызывает i2c_smbus_read_word_data()
   b. SMBus: [START][ADDR+W][0xB4][START][ADDR+R][LOW][HIGH][STOP]
   c. Возвращает 16-битное значение
4. Если ret < 0 → ошибка -EIO
5. Иначе *val = ret, return IIO_VAL_INT
6. IIO передаёт число пользователю
```

