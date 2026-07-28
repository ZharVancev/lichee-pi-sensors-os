#include <linux/i2c.h>
#include <linux/iio/iio.h>
#include <linux/iio/sysfs.h>
#include <linux/init.h>
#include <linux/module.h>

#define DRIVER_NAME "tsl2591"

// Регистры и команды TSL2591
#define TSL2591_COMMAND_BIT 0xA0 // Бит команды (Transaction Control)
#define TSL2591_REG_ENABLE 0x00  // Регистр включения
#define TSL2591_REG_CHAN0_LOW                                                  \
  0x14 // Младший байт видимого + инфракрасного спектра (Ch0)

struct tsl2591_data {
  struct i2c_client *client;
};

static int tsl2591_read_raw(struct iio_dev *indio_dev,
                            struct iio_chan_spec const *chan, int *val,
                            int *val2, long mask) {
  struct tsl2591_data *data = iio_priv(indio_dev);
  int ret;

  switch (mask) {
  case IIO_CHAN_INFO_RAW:
    ret = i2c_smbus_read_word_data(data->client,
                                   TSL2591_COMMAND_BIT | TSL2591_REG_CHAN0_LOW);
    if (ret < 0)
      return -EIO;

    *val = ret;
    return IIO_VAL_INT;

  default:
    return -EINVAL;
  }
}

static const struct iio_chan_spec tsl2591_channels[] = {
    {
        .type = IIO_LIGHT,
        .indexed = 1,
        .channel = 0,
        .info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
    },
};

static const struct iio_info tsl2591_info = {
    .read_raw = tsl2591_read_raw,
};

static int tsl2591_probe(struct i2c_client *client) {
  struct iio_dev *indio_dev;
  struct tsl2591_data *data;
  int ret;

  pr_info("TSL2591: Probe started. Initializing sensor...\n");

  indio_dev = devm_iio_device_alloc(&client->dev, sizeof(struct tsl2591_data));
  if (!indio_dev)
    return -ENOMEM;

  data = iio_priv(indio_dev);
  data->client = client;
  i2c_set_clientdata(client, indio_dev);

  ret = i2c_smbus_write_byte_data(
      client, TSL2591_COMMAND_BIT | TSL2591_REG_ENABLE, 0x03);
  if (ret < 0) {
    pr_err("TSL2591: Failed to power on sensor\n");
    return ret;
  }

  indio_dev->name = DRIVER_NAME;
  indio_dev->info = &tsl2591_info;
  indio_dev->modes = INDIO_DIRECT_MODE;
  indio_dev->channels = tsl2591_channels;
  indio_dev->num_channels = ARRAY_SIZE(tsl2591_channels);

  ret = devm_iio_device_register(&client->dev, indio_dev);
  if (ret < 0) {
    pr_err("TSL2591: Failed to register IIO device\n");
    return ret;
  }

  pr_info("TSL2591: Driver successfully loaded, powered on, and listening!\n");
  return 0;
}

static const struct of_device_id tsl2591_of_match[] = {
    {.compatible = "ams,tsl2591"},
    {},
};
MODULE_DEVICE_TABLE(of, tsl2591_of_match);

static struct i2c_driver tsl2591_driver = {
    .driver =
        {
            .name = DRIVER_NAME,
            .of_match_table = tsl2591_of_match,
        },
    .probe = tsl2591_probe,
};

module_i2c_driver(tsl2591_driver);

MODULE_AUTHOR("Embedded Developer");
MODULE_DESCRIPTION("TSL2591 Light Sensor IIO Driver");
MODULE_LICENSE("GPL");
