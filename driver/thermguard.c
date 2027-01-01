// SPDX-License-Identifier: GPL-2.0-only
/*
 * Thermal guard: TMP105 temperature sensor plus a cut-out output.
 *
 * The sensor is sampled periodically. When it reaches the trip point, or when
 * it stops answering, the cut-out GPIO is asserted and the load behind it is
 * switched off. The output is also asserted whenever nobody is watching the
 * temperature: before the first good sample, during system sleep and after the
 * driver is unbound.
 *
 * Mainline supports the bare sensor through lm75. This driver exists for the
 * combination of sensor and cut-out, which has to work without user space.
 */

#include <linux/bitops.h>
#include <linux/gpio/consumer.h>
#include <linux/hwmon.h>
#include <linux/i2c.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pm.h>
#include <linux/property.h>
#include <linux/workqueue.h>

#include "thermguard-core.h"

#define THERMGUARD_REG_TEMP	0x00
#define THERMGUARD_REG_CONF	0x01
#define THERMGUARD_REG_TLOW	0x02
#define THERMGUARD_REG_THIGH	0x03

#define THERMGUARD_CONF_SD	BIT(0)		/* shutdown mode */
#define THERMGUARD_CONF_RES_12B	GENMASK(6, 5)	/* 12 bit resolution */

/* Longest 12 bit conversion is 300 ms. */
#define THERMGUARD_CONVERSION_MS	300

#define THERMGUARD_DEFAULT_MAX		80000
#define THERMGUARD_DEFAULT_HYST		75000
#define THERMGUARD_DEFAULT_INTERVAL	1000
#define THERMGUARD_MIN_INTERVAL		THERMGUARD_CONVERSION_MS
#define THERMGUARD_MAX_INTERVAL		60000

struct thermguard {
	struct i2c_client *client;
	struct device *hwmon;
	struct gpio_desc *cutout;
	struct delayed_work work;
	/* Protects everything below and the order of accesses to the chip. */
	struct mutex lock;
	struct thermguard_core core;
	bool valid;
	int temp;
	unsigned int interval;
};

static int thermguard_write_limits(struct thermguard *tg, int max, int max_hyst)
{
	int ret;

	/*
	 * The chip gets the same limits, so a board that also wires its ALERT
	 * pin stays protected while the kernel is not running.
	 */
	ret = i2c_smbus_write_word_swapped(tg->client, THERMGUARD_REG_THIGH,
					   thermguard_mc_to_reg(max));
	if (ret)
		return ret;

	return i2c_smbus_write_word_swapped(tg->client, THERMGUARD_REG_TLOW,
					    thermguard_mc_to_reg(max_hyst));
}

static int thermguard_hw_init(struct thermguard *tg)
{
	int ret;

	ret = i2c_smbus_write_byte_data(tg->client, THERMGUARD_REG_CONF,
					THERMGUARD_CONF_RES_12B);
	if (ret)
		return ret;

	return thermguard_write_limits(tg, tg->core.max, tg->core.max_hyst);
}

/* Take one sample and drive the output. Sends the events user space polls on. */
static void thermguard_update(struct thermguard *tg)
{
	struct device *dev = &tg->client->dev;
	struct thermguard_core old, now;
	int ret;

	mutex_lock(&tg->lock);
	old = tg->core;

	ret = i2c_smbus_read_word_swapped(tg->client, THERMGUARD_REG_TEMP);
	if (ret < 0) {
		thermguard_core_error(&tg->core);
	} else {
		tg->temp = thermguard_reg_to_mc(ret);
		tg->valid = true;
		thermguard_core_sample(&tg->core, tg->temp);
	}

	gpiod_set_value_cansleep(tg->cutout, tg->core.tripped);

	now = tg->core;
	mutex_unlock(&tg->lock);

	if (now.fault != old.fault) {
		if (now.fault)
			dev_err(dev, "sensor lost (%d), load cut off\n", ret);
		else
			dev_info(dev, "sensor is back\n");
		hwmon_notify_event(tg->hwmon, hwmon_temp, hwmon_temp_fault, 0);
	}

	if (now.tripped != old.tripped) {
		if (!now.fault)
			dev_warn(dev, "cut-out %s\n",
				 now.tripped ? "asserted" : "released");
		hwmon_notify_event(tg->hwmon, hwmon_temp, hwmon_temp_max_alarm, 0);
	}
}

static void thermguard_work(struct work_struct *work)
{
	struct thermguard *tg = container_of(to_delayed_work(work),
					     struct thermguard, work);

	thermguard_update(tg);
	queue_delayed_work(system_freezable_wq, &tg->work,
			   msecs_to_jiffies(READ_ONCE(tg->interval)));
}

static umode_t thermguard_is_visible(const void *data,
				     enum hwmon_sensor_types type,
				     u32 attr, int channel)
{
	switch (type) {
	case hwmon_chip:
		return attr == hwmon_chip_update_interval ? 0644 : 0;
	case hwmon_temp:
		switch (attr) {
		case hwmon_temp_max:
		case hwmon_temp_max_hyst:
			return 0644;
		case hwmon_temp_input:
		case hwmon_temp_max_alarm:
		case hwmon_temp_fault:
			return 0444;
		default:
			return 0;
		}
	default:
		return 0;
	}
}

static int thermguard_read(struct device *dev, enum hwmon_sensor_types type,
			   u32 attr, int channel, long *val)
{
	struct thermguard *tg = dev_get_drvdata(dev);
	int ret = 0;

	mutex_lock(&tg->lock);

	if (type == hwmon_chip && attr == hwmon_chip_update_interval) {
		*val = tg->interval;
	} else if (type == hwmon_temp) {
		switch (attr) {
		case hwmon_temp_input:
			/* An old reading must not pass for a current one. */
			if (!tg->valid || tg->core.errors)
				ret = -ENODATA;
			else
				*val = tg->temp;
			break;
		case hwmon_temp_max:
			*val = tg->core.max;
			break;
		case hwmon_temp_max_hyst:
			*val = tg->core.max_hyst;
			break;
		case hwmon_temp_max_alarm:
			*val = tg->core.tripped;
			break;
		case hwmon_temp_fault:
			*val = tg->core.fault;
			break;
		default:
			ret = -EOPNOTSUPP;
		}
	} else {
		ret = -EOPNOTSUPP;
	}

	mutex_unlock(&tg->lock);

	return ret;
}

static int thermguard_set_limit(struct thermguard *tg, u32 attr, long val)
{
	int max, max_hyst, ret;

	if (val < THERMGUARD_TEMP_MIN || val > THERMGUARD_TEMP_MAX)
		return -EINVAL;

	mutex_lock(&tg->lock);

	max = attr == hwmon_temp_max ? val : tg->core.max;
	max_hyst = attr == hwmon_temp_max_hyst ? val : tg->core.max_hyst;

	if (!thermguard_limits_valid(max, max_hyst)) {
		ret = -EINVAL;
		goto unlock;
	}

	ret = thermguard_write_limits(tg, max, max_hyst);
	if (ret)
		goto unlock;

	tg->core.max = max;
	tg->core.max_hyst = max_hyst;
unlock:
	mutex_unlock(&tg->lock);

	return ret;
}

static int thermguard_write(struct device *dev, enum hwmon_sensor_types type,
			    u32 attr, int channel, long val)
{
	struct thermguard *tg = dev_get_drvdata(dev);
	int ret = 0;

	if (type == hwmon_chip && attr == hwmon_chip_update_interval)
		WRITE_ONCE(tg->interval, clamp_val(val, THERMGUARD_MIN_INTERVAL,
						   THERMGUARD_MAX_INTERVAL));
	else if (type == hwmon_temp)
		ret = thermguard_set_limit(tg, attr, val);
	else
		ret = -EOPNOTSUPP;

	/* Apply new settings now and not at the end of a long interval. */
	if (!ret)
		mod_delayed_work(system_freezable_wq, &tg->work, 0);

	return ret;
}

static const struct hwmon_ops thermguard_hwmon_ops = {
	.is_visible = thermguard_is_visible,
	.read = thermguard_read,
	.write = thermguard_write,
};

static const struct hwmon_channel_info * const thermguard_info[] = {
	HWMON_CHANNEL_INFO(chip, HWMON_C_UPDATE_INTERVAL),
	HWMON_CHANNEL_INFO(temp, HWMON_T_INPUT | HWMON_T_MAX | HWMON_T_MAX_HYST |
				 HWMON_T_MAX_ALARM | HWMON_T_FAULT),
	NULL
};

static const struct hwmon_chip_info thermguard_chip_info = {
	.ops = &thermguard_hwmon_ops,
	.info = thermguard_info,
};

static void thermguard_stop(void *data)
{
	struct thermguard *tg = data;

	/*
	 * Disabled, not only cancelled: the hwmon attributes still exist here
	 * and a write to one of them must not queue the work again.
	 */
	disable_delayed_work_sync(&tg->work);
	gpiod_set_value_cansleep(tg->cutout, 1);
}

static int thermguard_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct thermguard *tg;
	u32 val;
	int ret;

	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_BYTE_DATA |
				     I2C_FUNC_SMBUS_WORD_DATA))
		return -EOPNOTSUPP;

	tg = devm_kzalloc(dev, sizeof(*tg), GFP_KERNEL);
	if (!tg)
		return -ENOMEM;

	tg->client = client;
	tg->core.max = THERMGUARD_DEFAULT_MAX;
	tg->core.max_hyst = THERMGUARD_DEFAULT_HYST;
	tg->core.tripped = true;
	tg->interval = THERMGUARD_DEFAULT_INTERVAL;
	i2c_set_clientdata(client, tg);

	ret = devm_mutex_init(dev, &tg->lock);
	if (ret)
		return ret;

	/* No sampling before tg->hwmon is set, see enable_delayed_work() below. */
	INIT_DELAYED_WORK(&tg->work, thermguard_work);
	disable_delayed_work(&tg->work);

	if (!device_property_read_u32(dev, "itopall,trip-millicelsius", &val))
		tg->core.max = (int)val;
	if (!device_property_read_u32(dev, "itopall,release-millicelsius", &val))
		tg->core.max_hyst = (int)val;
	if (!device_property_read_u32(dev, "itopall,poll-interval-ms", &val))
		tg->interval = clamp(val, THERMGUARD_MIN_INTERVAL,
				     THERMGUARD_MAX_INTERVAL);

	if (!thermguard_limits_valid(tg->core.max, tg->core.max_hyst))
		return dev_err_probe(dev, -EINVAL, "invalid limits %d/%d\n",
				     tg->core.max, tg->core.max_hyst);

	/* Asserted from the start. Only a good sample releases it. */
	tg->cutout = devm_gpiod_get(dev, "cutout", GPIOD_OUT_HIGH);
	if (IS_ERR(tg->cutout))
		return dev_err_probe(dev, PTR_ERR(tg->cutout),
				     "no cut-out GPIO\n");

	ret = thermguard_hw_init(tg);
	if (ret)
		return dev_err_probe(dev, ret, "sensor does not answer\n");

	tg->hwmon = devm_hwmon_device_register_with_info(dev, "thermguard", tg,
							 &thermguard_chip_info,
							 NULL);
	if (IS_ERR(tg->hwmon))
		return PTR_ERR(tg->hwmon);

	ret = devm_add_action_or_reset(dev, thermguard_stop, tg);
	if (ret)
		return ret;

	enable_delayed_work(&tg->work);
	queue_delayed_work(system_freezable_wq, &tg->work,
			   msecs_to_jiffies(THERMGUARD_CONVERSION_MS));

	dev_info(dev, "trip %d, release %d mC, every %u ms\n",
		 tg->core.max, tg->core.max_hyst, tg->interval);

	return 0;
}

static int thermguard_suspend(struct device *dev)
{
	struct thermguard *tg = dev_get_drvdata(dev);
	int ret;

	cancel_delayed_work_sync(&tg->work);
	gpiod_set_value_cansleep(tg->cutout, 1);

	/*
	 * Only saves power, so a failure is not returned: that would abort the
	 * sleep without a call to resume, and sampling would never restart.
	 */
	ret = i2c_smbus_write_byte_data(tg->client, THERMGUARD_REG_CONF,
					THERMGUARD_CONF_RES_12B |
					THERMGUARD_CONF_SD);
	if (ret)
		dev_warn(dev, "sensor shutdown failed: %d\n", ret);

	return 0;
}

static int thermguard_resume(struct device *dev)
{
	struct thermguard *tg = dev_get_drvdata(dev);
	int ret;

	/* The sensor may have lost power. */
	mutex_lock(&tg->lock);
	ret = thermguard_hw_init(tg);
	mutex_unlock(&tg->lock);
	if (ret)
		dev_err(dev, "sensor setup after resume failed: %d\n", ret);

	/*
	 * Sample in any case: if the sensor is gone, the work reports it. The
	 * output stays asserted until the first new reading.
	 */
	queue_delayed_work(system_freezable_wq, &tg->work,
			   msecs_to_jiffies(THERMGUARD_CONVERSION_MS));

	return 0;
}

static DEFINE_SIMPLE_DEV_PM_OPS(thermguard_pm_ops, thermguard_suspend,
				thermguard_resume);

static const struct of_device_id thermguard_of_match[] = {
	{ .compatible = "itopall,thermguard" },
	{ }
};
MODULE_DEVICE_TABLE(of, thermguard_of_match);

static const struct i2c_device_id thermguard_id[] = {
	{ "thermguard" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, thermguard_id);

static struct i2c_driver thermguard_driver = {
	.driver = {
		.name = "thermguard",
		.of_match_table = thermguard_of_match,
		.pm = pm_sleep_ptr(&thermguard_pm_ops),
	},
	.probe = thermguard_probe,
	.id_table = thermguard_id,
};
module_i2c_driver(thermguard_driver);

MODULE_AUTHOR("Ilker Topal");
MODULE_DESCRIPTION("TMP105 thermal guard with cut-out output");
MODULE_LICENSE("GPL");
