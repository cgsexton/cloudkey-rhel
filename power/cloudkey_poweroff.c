// SPDX-License-Identifier: GPL-2.0-only
/*
 * Research only. Reproduces tested key timers and GPIO104 on shutdown,
 * after device_shutdown. This borrows a hog-owned GPIO and is not a driver.
 * A PoE reading cannot guarantee the supply remains present.
 */
#include <linux/device.h>
#include <linux/err.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/regmap.h>
#include <linux/reboot.h>
#include <linux/slab.h>
#include <linux/spmi.h>
#include <linux/string.h>
#include <linux/syscore_ops.h>

#define KEY_S1 0x0840
#define KEY_S2 0x0841
#define KEY_TYPE 0x0842
#define KEY_ENABLE 0x0843

static struct gpio_device *gpio_device;
static struct gpio_desc *poe, *booster, *battery;
static struct spmi_device *pmic;
static struct sys_off_handler *poweroff_handler;
static bool late_shutdown_ok;

/* The arm64 poweroff path has already stopped the other CPUs here.
 * Do not sleep or call PMIC operations from this atomic callback.
 */
static int cloudkey_poweroff(struct sys_off_data *data)
{
	if (!READ_ONCE(late_shutdown_ok))
		return NOTIFY_DONE;
	for (;;)
		cpu_relax();
}

static bool expected_owner(struct gpio_chip *chip, unsigned int offset)
{
	char *label = gpiochip_dup_line_label(chip, offset);
	bool matches;

	if (IS_ERR_OR_NULL(label))
		return false;
	matches = !strcmp(label, "bat-backup-en");
	kfree(label);
	return matches;
}

static bool expected_gpio(void)
{
	return gpiod_get_raw_value(poe) == 0 &&
	       gpiod_get_raw_value(booster) == 1 &&
	       gpiod_get_raw_value(battery) == 1;
}

static int read_key(struct regmap *map, unsigned int *s1, unsigned int *s2,
		    unsigned int *type, unsigned int *enable)
{
	int rc;

	rc = regmap_read(map, KEY_S1, s1);
	if (!rc)
		rc = regmap_read(map, KEY_S2, s2);
	if (!rc)
		rc = regmap_read(map, KEY_TYPE, type);
	if (!rc)
		rc = regmap_read(map, KEY_ENABLE, enable);
	return rc;
}

static bool baseline(unsigned int s1, unsigned int s2, unsigned int type,
		     unsigned int enable)
{
	return (s1 & 0xf) == 0xf && (s2 & 0x7) == 0x7 &&
	       (type & 0xf) == 1 && (enable & 0x80);
}

static void restore_timers(struct regmap *map)
{
	unsigned int s1, s2, type, enable;
	int r1, r2;

	r1 = read_key(map, &s1, &s2, &type, &enable);
	if (r1 || (type & 0xf) != 1 || !(enable & 0x80) ||
	    ((s1 & 0xf) != 4 && (s1 & 0xf) != 0xf) ||
	    ((s2 & 0x7) != 2 && (s2 & 0x7) != 0x7)) {
		pr_emerg("POWERED_HALT: rollback guard failed rc=%d\n", r1);
		return;
	}
	r1 = regmap_update_bits(map, KEY_S1, 0xf, 0xf);
	r2 = regmap_update_bits(map, KEY_S2, 0x7, 0x7);
	pr_emerg("POWERED_HALT: timer rollback rc=%d,%d\n", r1, r2);
}

static void powered_halt(void *data)
{
	struct device *dev = &pmic->dev;
	struct regmap *map;
	unsigned int s1, s2, type, enable;
	int rc, value;

	if (system_state != SYSTEM_HALT && system_state != SYSTEM_POWER_OFF)
		return;
	pr_emerg("POWERED_HALT: entered after device_shutdown\n");
	if (!expected_gpio() || !device_trylock(dev)) {
		pr_emerg("POWERED_HALT: GPIO mismatch or PMIC busy; no write\n");
		return;
	}
	map = dev_get_regmap(dev, NULL);
	rc = map ? read_key(map, &s1, &s2, &type, &enable) : -ENODEV;
	if (rc || !baseline(s1, s2, type, enable)) {
		pr_emerg("POWERED_HALT: PMIC mismatch rc=%d; no write\n", rc);
		goto out_unlock;
	}
	pr_emerg("POWERED_HALT: requesting S1=4 S2=2\n");
	rc = regmap_update_bits(map, KEY_S1, 0xf, 4);
	if (!rc)
		rc = regmap_update_bits(map, KEY_S2, 0x7, 2);
	if (!rc)
		rc = read_key(map, &s1, &s2, &type, &enable);
	if (rc || (s1 & 0xf) != 4 || (s2 & 0x7) != 2 ||
	    (type & 0xf) != 1 || !(enable & 0x80)) {
		pr_emerg("POWERED_HALT: timer write/readback failed rc=%d\n", rc);
		restore_timers(map);
		goto out_unlock;
	}
	pr_emerg("POWERED_HALT: S1=%x S2=%x type=%x enable=%x\n",
		 s1, s2, type, enable);
	if (!expected_gpio()) {
		pr_emerg("POWERED_HALT: GPIO changed; skipping GPIO write\n");
		restore_timers(map);
		goto out_unlock;
	}
	pr_emerg("POWERED_HALT: requesting GPIO104 low\n");
	rc = gpiod_set_raw_value(battery, 0);
	value = gpiod_get_raw_value(battery);
	pr_emerg("POWERED_HALT: GPIO104 write_rc=%d raw=%d\n", rc, value);
	if (rc || value != 0)
		restore_timers(map);
	else
		WRITE_ONCE(late_shutdown_ok, true);
out_unlock:
	device_unlock(dev);
}

static const struct syscore_ops halt_ops = {
	.shutdown = powered_halt,
};
static struct syscore halt_syscore = {
	.ops = &halt_ops,
};

static int __init powered_halt_init(void)
{
	struct gpio_chip *chip;
	struct device_node *node;
	struct regmap *map;
	unsigned int revision, subtype, s1, s2, type, enable;
	int rc;

	node = of_find_node_by_path("/soc@0/spmi@200f000/pmic@0");
	if (!node)
		return -ENODEV;
	pmic = spmi_find_device_by_of_node(node);
	of_node_put(node);
	if (!pmic)
		return -ENODEV;
	device_lock(&pmic->dev);
	map = dev_get_regmap(&pmic->dev, NULL);
	rc = map ? regmap_read(map, 0x0801, &revision) : -ENODEV;
	if (!rc)
		rc = regmap_read(map, 0x0805, &subtype);
	if (!rc)
		rc = read_key(map, &s1, &s2, &type, &enable);
	device_unlock(&pmic->dev);
	if (rc || revision != 4 || subtype != 1 ||
	    !baseline(s1, s2, type, enable)) {
		rc = -EINVAL;
		goto out_pmic;
	}
	gpio_device = gpio_device_find_by_label("1000000.pinctrl");
	if (!gpio_device) {
		rc = -ENODEV;
		goto out_pmic;
	}
	chip = gpio_device_get_chip(gpio_device);
	if (!chip || chip->ngpio <= 104 || chip->can_sleep ||
	    !chip->get || !chip->set || !expected_owner(chip, 103) ||
	    !expected_owner(chip, 104)) {
		rc = -EINVAL;
		goto out_gpio;
	}
	poe = gpio_device_get_desc(gpio_device, 94);
	booster = gpio_device_get_desc(gpio_device, 103);
	battery = gpio_device_get_desc(gpio_device, 104);
	if (IS_ERR_OR_NULL(poe) || IS_ERR_OR_NULL(booster) ||
	    IS_ERR_OR_NULL(battery) || gpiod_cansleep(poe) ||
	    gpiod_cansleep(booster) || gpiod_cansleep(battery) ||
	    gpiod_get_direction(poe) != 1 ||
	    gpiod_get_direction(booster) != 0 ||
	    gpiod_get_direction(battery) != 0 || !expected_gpio()) {
		rc = -EINVAL;
		goto out_gpio;
	}
	poweroff_handler = register_sys_off_handler(SYS_OFF_MODE_POWER_OFF,
						 255, cloudkey_poweroff, NULL);
	if (IS_ERR(poweroff_handler)) {
		rc = PTR_ERR(poweroff_handler);
		goto out_gpio;
	}
	register_syscore(&halt_syscore);
	pr_info("POWERED_HALT: registered; hardware unchanged\n");
	return 0;
out_gpio:
	gpio_device_put(gpio_device);
out_pmic:
	put_device(&pmic->dev);
	return rc;
}

static void __exit powered_halt_exit(void)
{
	unregister_syscore(&halt_syscore);
	unregister_sys_off_handler(poweroff_handler);
	gpio_device_put(gpio_device);
	put_device(&pmic->dev);
}
module_init(powered_halt_init);
module_exit(powered_halt_exit);
MODULE_DESCRIPTION("Experimental Cloud Key powered shutdown integration");
MODULE_LICENSE("GPL");
