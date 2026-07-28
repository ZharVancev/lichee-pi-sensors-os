#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/init.h>
#include <linux/module.h>

#define DRIVER_NAME "tea5767"

#define TEA5767_I2C_ADDR 0x60

/* Byte 1: MUTE | SEARCH | PLL[13:8] */
#define TEA5767_MUTE 0x80        // 1 = тишина (чтобы не щёлкало при скане)
#define TEA5767_SEARCH 0x40      // 1 = режим автопоиска станции
#define TEA5767_PLL_HI_MASK 0x3F // оставшиеся 6 бит — старшая часть PLL

/* Byte 3: SUD | SSL | HLSI | ... */
#define TEA5767_SEARCH_UP 0x80 // 1 = искать вверх (87.5 → 108.0 МГц)
#define TEA5767_SSL_HIGH 0x60  // порог "сильный сигнал"
#define TEA5767_SSL_MID 0x40   // порог "средний сигнал"
#define TEA5767_SSL_LOW 0x20   // порог "любой сигнал"
#define TEA5767_HLSI 0x10      // High Side Injection (влияет на формулу PLL)

/* Byte 4: XTAL | STDBY | ... */
#define TEA5767_XTAL_32768 0x10 // на модуле обычно кварц 32.768 кГц
#define TEA5767_READY_FLAG 0x80 // RF=1: поиск/настройка завершены
#define TEA5767_BAND_LIMIT 0x40 // BLF=1: уперлись в границу диапазона

#define FREQ_MIN_KHZ 87500  // 87.5 МГц
#define FREQ_MAX_KHZ 108000 // 108.0 МГц
#define IF_FREQ 225         // промежуточная частота 225 кГц

/* Порог силы сигнала (0…15). Только станции с LEV >= 8 считаем "настоящими" */
#define SIGNAL_THRESHOLD 8

struct tea5767_data {
  struct i2c_client *client;
};

/* Формула PLL: TEA5767 не понимает "МГц", он понимает 14-битное число PLL.*/
static u16 tea5767_freq_to_pll(int freq_khz) {
  return (u16)((4000 * (freq_khz + IF_FREQ) + 16384) / 32768);
}

/* Записать блок из 5 байт в TEA5767 */
static int tea5767_write_regs(struct i2c_client *client, u8 *regs) {
  return i2c_master_send(client, regs, 5);
}

/* Прочитать блок из 5 байт из TEA5767 */
static int tea5767_read_regs(struct i2c_client *client, u8 *regs) {
  return i2c_master_recv(client, regs, 5);
}

/*Сканируем эфир и считаем станции.*/
static int tea5767_count_stations(struct i2c_client *client) {
  u8 wr[5], rd[5];
  u16 pll;
  int count = 0;
  int ret, attempts, signal_level;

  /* Шаг 1: Стартуем с 87.5 МГц, включаем поиск ВВЕРХ, mute */
  pll = tea5767_freq_to_pll(FREQ_MIN_KHZ);

  wr[0] = TEA5767_MUTE | TEA5767_SEARCH | (pll >> 8);
  wr[1] = pll & 0xFF;
  wr[2] = TEA5767_HLSI | TEA5767_SSL_MID | TEA5767_SEARCH_UP;
  wr[3] = TEA5767_XTAL_32768;
  wr[4] = 0x00;

  ret = tea5767_write_regs(client, wr);
  if (ret < 0)
    return ret;

  /* Цикл сканирования */
  for (attempts = 0; attempts < 50; attempts++) {
    msleep(100); // время на настройку и стабилизацию

    ret = tea5767_read_regs(client, rd);
    if (ret < 0)
      return ret;

    /* продолжаем */
    if (!(rd[0] & TEA5767_READY_FLAG))
      continue;

    /* Проверка предела диапозона */
    if (rd[0] & TEA5767_BAND_LIMIT)
      break;

    /* Помещаем силу сигнала в переменную */
    signal_level = (rd[3] >> 4) & 0x0F;

    /* Проверка силы сигнала */
    if (signal_level >= SIGNAL_THRESHOLD)
      count++;

    /* продолжаем поиск частот*/
    pll = ((rd[0] & TEA5767_PLL_HI_MASK) << 8) | rd[1];

    wr[0] = TEA5767_MUTE | TEA5767_SEARCH | (pll >> 8);
    wr[1] = pll & 0xFF;
    /* wr[2,3,4] не меняем, это базовые настройки */

    ret = tea5767_write_regs(client, wr);
    if (ret < 0)
      return ret;
  }

  /* Возвращение к начальной точке */
  pll = tea5767_freq_to_pll(90000);
  wr[0] = TEA5767_MUTE | (pll >> 8);
  wr[1] = pll & 0xFF;
  tea5767_write_regs(client, wr);

  return count;
}

/* Часть с ii0, чтение из sysfs*/
static int tea5767_read_raw(struct iio_dev *indio_dev,
                            struct iio_chan_spec const *chan, int *val,
                            int *val2, long mask) {
  struct tea5767_data *data = iio_priv(indio_dev);
  int ret;

  switch (mask) {
  case IIO_CHAN_INFO_RAW:
    /* Запускк сканирования */
    ret = tea5767_count_stations(data->client);
    if (ret < 0)
      return -EIO;

    *val = ret;
    return IIO_VAL_INT;

  default:
    return -EINVAL;
  }
}

/* Канал выдает количество(IIO_COUNT) */
static const struct iio_chan_spec tea5767_channels[] = {
    {
        .type = IIO_COUNT,
        .indexed = 1,
        .channel = 0,
        .info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
    },
};

static const struct iio_info tea5767_info = {
    .read_raw = tea5767_read_raw,
};

static int tea5767_probe(struct i2c_client *client) {
  struct iio_dev *indio_dev;
  struct tea5767_data *data;
  u8 init_regs[5];
  u16 pll;
  int ret;

  pr_info("TEA5767:Initializing FM tuner....\n");

  indio_dev = devm_iio_device_alloc(&client->dev, sizeof(struct tea5767_data));
  if (!indio_dev)
    return -ENOMEM;

  data = iio_priv(indio_dev);
  data->client = client;
  i2c_set_clientdata(client, indio_dev);

  /* Инициализируем FM модуль */
  pll = tea5767_freq_to_pll(90000);
  init_regs[0] = TEA5767_MUTE | (pll >> 8);
  init_regs[1] = pll & 0xFF;
  init_regs[2] = TEA5767_HLSI | TEA5767_SSL_MID;
  init_regs[3] = TEA5767_XTAL_32768;
  init_regs[4] = 0x00;

  ret = tea5767_write_regs(client, init_regs);
  if (ret < 0) {
    pr_err("TEA5767: Failed to initialize\n");
    return ret;
  }
  /*настройки IIO*/
  indio_dev->name = DRIVER_NAME;
  indio_dev->info = &tea5767_info;
  indio_dev->modes = INDIO_DIRECT_MODE;
  indio_dev->channels = tea5767_channels;
  indio_dev->num_channels = ARRAY_SIZE(tea5767_channels);

  ret = devm_iio_device_register(&client->dev, indio_dev);
  if (ret < 0) {
    pr_err("TEA5767: Failed to register IIO device\n");
    return ret;
  }

  pr_info("TEA5767: FM tuner ready.\n");
  return 0;
}

static const struct of_device_id tea5767_of_match[] = {
    {.compatible = "nxp,tea5767"},
    {},
};
MODULE_DEVICE_TABLE(of, tea5767_of_match);

static struct i2c_driver tea5767_driver = {
    .driver =
        {
            .name = DRIVER_NAME,
            .of_match_table = tea5767_of_match,
        },
    .probe = tea5767_probe,
};

module_i2c_driver(tea5767_driver);

MODULE_AUTHOR("Embedded Developer");
MODULE_DESCRIPTION("TEA5767 FM Tuner Station Counter IIO Driver");
MODULE_LICENSE("GPL");
