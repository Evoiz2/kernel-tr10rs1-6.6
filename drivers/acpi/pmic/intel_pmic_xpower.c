// SPDX-License-Identifier: GPL-2.0
/*
 * XPower AXP288 PMIC operation region driver
 *
 * Copyright (C) 2014 Intel Corporation. All rights reserved.
 */

#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/init.h>
#include <linux/mfd/axp20x.h>
#include <linux/regmap.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/platform_device.h>
#include <asm/iosf_mbi.h>
#include "intel_pmic.h"

#define XPOWER_GPADC_LOW	0x5b
#define XPOWER_GPI1_CTRL	0x92

#define GPI1_LDO_MASK		GENMASK(2, 0)
#define GPI1_LDO_ON		(3 << 0)
#define GPI1_LDO_OFF		(4 << 0)

#define AXP288_ADC_TS_CURRENT_ON_OFF_MASK		GENMASK(1, 0)
#define AXP288_ADC_TS_CURRENT_OFF			(0 << 0)
#define AXP288_ADC_TS_CURRENT_ON_WHEN_CHARGING		(1 << 0)
#define AXP288_ADC_TS_CURRENT_ON_ONDEMAND		(2 << 0)
#define AXP288_ADC_TS_CURRENT_ON			(3 << 0)

static struct pmic_table power_table[] = {
	{
		.address = 0x00,
		.reg = 0x13,
		.bit = 0x05,
	}, /* ALD1 */
	{
		.address = 0x04,
		.reg = 0x13,
		.bit = 0x06,
	}, /* ALD2 */
	{
		.address = 0x08,
		.reg = 0x13,
		.bit = 0x07,
	}, /* ALD3 */
	{
		.address = 0x0c,
		.reg = 0x12,
		.bit = 0x03,
	}, /* DLD1 */
	{
		.address = 0x10,
		.reg = 0x12,
		.bit = 0x04,
	}, /* DLD2 */
	{
		.address = 0x14,
		.reg = 0x12,
		.bit = 0x05,
	}, /* DLD3 */
	{
		.address = 0x18,
		.reg = 0x12,
		.bit = 0x06,
	}, /* DLD4 */
	{
		.address = 0x1c,
		.reg = 0x12,
		.bit = 0x00,
	}, /* ELD1 */
	{
		.address = 0x20,
		.reg = 0x12,
		.bit = 0x01,
	}, /* ELD2 */
	{
		.address = 0x24,
		.reg = 0x12,
		.bit = 0x02,
	}, /* ELD3 */
	{
		.address = 0x28,
		.reg = 0x13,
		.bit = 0x02,
	}, /* FLD1 */
	{
		.address = 0x2c,
		.reg = 0x13,
		.bit = 0x03,
	}, /* FLD2 */
	{
		.address = 0x30,
		.reg = 0x13,
		.bit = 0x04,
	}, /* FLD3 */
	{
		.address = 0x34,
		.reg = 0x10,
		.bit = 0x03,
	}, /* BUC1 */
	{
		.address = 0x38,
		.reg = 0x10,
		.bit = 0x06,
	}, /* BUC2 */
	{
		.address = 0x3c,
		.reg = 0x10,
		.bit = 0x05,
	}, /* BUC3 */
	{
		.address = 0x40,
		.reg = 0x10,
		.bit = 0x04,
	}, /* BUC4 */
	{
		.address = 0x44,
		.reg = 0x10,
		.bit = 0x01,
	}, /* BUC5 */
	{
		.address = 0x48,
		.reg = 0x10,
		.bit = 0x00
	}, /* BUC6 */
	{
		.address = 0x4c,
		.reg = 0x92,
	}, /* GPI1 */
};

/* TMP0 - TMP5 are the same, all from GPADC */
static struct pmic_table thermal_table[] = {
	{
		.address = 0x00,
		.reg = XPOWER_GPADC_LOW
	},
	{
		.address = 0x0c,
		.reg = XPOWER_GPADC_LOW
	},
	{
		.address = 0x18,
		.reg = XPOWER_GPADC_LOW
	},
	{
		.address = 0x24,
		.reg = XPOWER_GPADC_LOW
	},
	{
		.address = 0x30,
		.reg = XPOWER_GPADC_LOW
	},
	{
		.address = 0x3c,
		.reg = XPOWER_GPADC_LOW
	},
};

static int intel_xpower_pmic_get_power(struct regmap *regmap, int reg,
				       int bit, u64 *value)
{
	int data;

	if (regmap_read(regmap, reg, &data))
		return -EIO;

	/* GPIO1 LDO regulator needs special handling */
	if (reg == XPOWER_GPI1_CTRL)
		*value = ((data & GPI1_LDO_MASK) == GPI1_LDO_ON);
	else
		*value = (data & BIT(bit)) ? 1 : 0;

	return 0;
}

static int intel_xpower_pmic_update_power(struct regmap *regmap, int reg,
					  int bit, bool on)
{
	int data, ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;

	/* GPIO1 LDO regulator needs special handling */
	if (reg == XPOWER_GPI1_CTRL) {
		ret = regmap_update_bits(regmap, reg, GPI1_LDO_MASK,
					 on ? GPI1_LDO_ON : GPI1_LDO_OFF);
		goto out;
	}

	if (regmap_read(regmap, reg, &data)) {
		ret = -EIO;
		goto out;
	}

	if (on)
		data |= BIT(bit);
	else
		data &= ~BIT(bit);

	if (regmap_write(regmap, reg, data))
		ret = -EIO;
out:
	iosf_mbi_unblock_punit_i2c_access();

	return ret;
}

/**
 * intel_xpower_pmic_get_raw_temp(): Get raw temperature reading from the PMIC
 *
 * @regmap: regmap of the PMIC device
 * @reg: register to get the reading
 *
 * Return a positive value on success, errno on failure.
 */
static int intel_xpower_pmic_get_raw_temp(struct regmap *regmap, int reg)
{
	int ret, adc_ts_pin_ctrl;
	u8 buf[2];

	/*
	 * The current-source used for the battery temp-sensor (TS) is shared
	 * with the GPADC. For proper fuel-gauge and charger operation the TS
	 * current-source needs to be permanently on. But to read the GPADC we
	 * need to temporary switch the TS current-source to ondemand, so that
	 * the GPADC can use it, otherwise we will always read an all 0 value.
	 *
	 * Note that the switching from on to on-ondemand is not necessary
	 * when the TS current-source is off (this happens on devices which
	 * do not use the TS-pin).
	 */
	ret = regmap_read(regmap, AXP288_ADC_TS_PIN_CTRL, &adc_ts_pin_ctrl);
	if (ret)
		return ret;

	if (adc_ts_pin_ctrl & AXP288_ADC_TS_CURRENT_ON_OFF_MASK) {
		/*
		 * AXP288_ADC_TS_PIN_CTRL reads are cached by the regmap, so
		 * this does to a single I2C-transfer, and thus there is no
		 * need to explicitly call iosf_mbi_block_punit_i2c_access().
		 */
		ret = regmap_update_bits(regmap, AXP288_ADC_TS_PIN_CTRL,
					 AXP288_ADC_TS_CURRENT_ON_OFF_MASK,
					 AXP288_ADC_TS_CURRENT_ON_ONDEMAND);
		if (ret)
			return ret;

		/* Wait a bit after switching the current-source */
		usleep_range(6000, 10000);
	}

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;

	ret = regmap_bulk_read(regmap, AXP288_GP_ADC_H, buf, 2);
	if (ret == 0)
		ret = (buf[0] << 4) + ((buf[1] >> 4) & 0x0f);

	if (adc_ts_pin_ctrl & AXP288_ADC_TS_CURRENT_ON_OFF_MASK) {
		regmap_update_bits(regmap, AXP288_ADC_TS_PIN_CTRL,
				   AXP288_ADC_TS_CURRENT_ON_OFF_MASK,
				   AXP288_ADC_TS_CURRENT_ON);
	}

	iosf_mbi_unblock_punit_i2c_access();

	return ret;
}

static int intel_xpower_exec_mipi_pmic_seq_element(struct regmap *regmap,
						   u16 i2c_address, u32 reg_address,
						   u32 value, u32 mask)
{
	int ret;

	if (i2c_address != 0x34) {
		pr_err("%s: Unexpected i2c-addr: 0x%02x (reg-addr 0x%x value 0x%x mask 0x%x)\n",
		       __func__, i2c_address, reg_address, value, mask);
		return -ENXIO;
	}

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;

	ret = regmap_update_bits(regmap, reg_address, mask, value);

	iosf_mbi_unblock_punit_i2c_access();

	return ret;
}

static int intel_xpower_lpat_raw_to_temp(struct acpi_lpat_conversion_table *lpat_table,
					 int raw)
{
	struct acpi_lpat first = lpat_table->lpat[0];
	struct acpi_lpat last = lpat_table->lpat[lpat_table->lpat_count - 1];

	/*
	 * Some LPAT tables in the ACPI Device for the AXP288 PMIC for some
	 * reason only describe a small temperature range, e.g. 27° - 37°
	 * Celcius. Resulting in errors when the tablet is idle in a cool room.
	 *
	 * To avoid these errors clamp the raw value to be inside the LPAT.
	 */
	if (first.raw < last.raw)
		raw = clamp(raw, first.raw, last.raw);
	else
		raw = clamp(raw, last.raw, first.raw);

	return acpi_lpat_raw_to_temp(lpat_table, raw);
}

static const struct intel_pmic_opregion_data intel_xpower_pmic_opregion_data = {
	.get_power = intel_xpower_pmic_get_power,
	.update_power = intel_xpower_pmic_update_power,
	.get_raw_temp = intel_xpower_pmic_get_raw_temp,
	.exec_mipi_pmic_seq_element = intel_xpower_exec_mipi_pmic_seq_element,
	.lpat_raw_to_temp = intel_xpower_lpat_raw_to_temp,
	.power_table = power_table,
	.power_table_count = ARRAY_SIZE(power_table),
	.thermal_table = thermal_table,
	.thermal_table_count = ARRAY_SIZE(thermal_table),
	.pmic_i2c_address = 0x34,
};

static acpi_status intel_xpower_pmic_gpio_handler(u32 function,
		acpi_physical_address address, u32 bit_width, u64 *value,
		void *handler_context, void *region_context)
{
	return AE_OK;
}

#if IS_ENABLED(CONFIG_REGULATOR)
/*
 * TR10RS1_AXP288_SD_REGULATORS:
 * On Canaima / ECS TR10RS1 (Bay Trail + AXP288), the MicroSD controller
 * (80860F14:01) requires AXP288 DLDO2 (0x16 / 0x12 bit 4) as vmmc and
 * AXP288 GPIO1LDO (0x93 / 0x92 0x03=ON, 0x04=OFF) as vqmmc (3.3V / 1.8V).
 * All I2C accesses are wrapped in iosf_mbi_block_punit_i2c_access() to stay
 * 100% safe on the shared Bay Trail P-Unit I2C bus.
 */
static int tr10rs1_axp288_reg_enable(struct regulator_dev *rdev)
{
	struct regmap *regmap = rdev_get_regmap(rdev);
	const struct regulator_desc *desc = rdev->desc;
	int ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, desc->enable_reg, desc->enable_mask,
				 desc->enable_val);
	iosf_mbi_unblock_punit_i2c_access();
	return ret;
}

static int tr10rs1_axp288_reg_disable(struct regulator_dev *rdev)
{
	struct regmap *regmap = rdev_get_regmap(rdev);
	const struct regulator_desc *desc = rdev->desc;
	int ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, desc->enable_reg, desc->enable_mask,
				 desc->disable_val);
	iosf_mbi_unblock_punit_i2c_access();
	return ret;
}

static int tr10rs1_axp288_reg_is_enabled(struct regulator_dev *rdev)
{
	struct regmap *regmap = rdev_get_regmap(rdev);
	const struct regulator_desc *desc = rdev->desc;
	unsigned int val;
	int ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;
	ret = regmap_read(regmap, desc->enable_reg, &val);
	iosf_mbi_unblock_punit_i2c_access();
	if (ret)
		return ret;
	return (val & desc->enable_mask) == desc->enable_val;
}

static int tr10rs1_axp288_reg_set_voltage_sel(struct regulator_dev *rdev,
					      unsigned int sel)
{
	struct regmap *regmap = rdev_get_regmap(rdev);
	const struct regulator_desc *desc = rdev->desc;
	int ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;
	ret = regmap_update_bits(regmap, desc->vsel_reg, desc->vsel_mask, sel);
	iosf_mbi_unblock_punit_i2c_access();
	return ret;
}

static int tr10rs1_axp288_reg_get_voltage_sel(struct regulator_dev *rdev)
{
	struct regmap *regmap = rdev_get_regmap(rdev);
	const struct regulator_desc *desc = rdev->desc;
	unsigned int val;
	int ret;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret)
		return ret;
	ret = regmap_read(regmap, desc->vsel_reg, &val);
	iosf_mbi_unblock_punit_i2c_access();
	if (ret)
		return ret;
	val &= desc->vsel_mask;
	if (val >= desc->n_voltages)
		val = desc->n_voltages - 1;
	return val;
}

static const struct regulator_ops tr10rs1_axp288_reg_ops = {
	.list_voltage		= regulator_list_voltage_linear,
	.map_voltage		= regulator_map_voltage_linear,
	.set_voltage_sel	= tr10rs1_axp288_reg_set_voltage_sel,
	.get_voltage_sel	= tr10rs1_axp288_reg_get_voltage_sel,
	.enable			= tr10rs1_axp288_reg_enable,
	.disable		= tr10rs1_axp288_reg_disable,
	.is_enabled		= tr10rs1_axp288_reg_is_enabled,
};

static struct regulator_consumer_supply tr10rs1_dldo2_supplies[] = {
	REGULATOR_SUPPLY("vmmc", "80860F14:01"),
};

static struct regulator_consumer_supply tr10rs1_gpio1ldo_supplies[] = {
	REGULATOR_SUPPLY("vqmmc", "80860F14:01"),
};

static const struct regulator_init_data tr10rs1_dldo2_init = {
	.constraints = {
		.name = "axp288-dldo2",
		.min_uV = 1800000,
		.max_uV = 3300000,
		.valid_ops_mask = REGULATOR_CHANGE_VOLTAGE |
				  REGULATOR_CHANGE_STATUS,
	},
	.num_consumer_supplies = ARRAY_SIZE(tr10rs1_dldo2_supplies),
	.consumer_supplies = tr10rs1_dldo2_supplies,
};

static const struct regulator_init_data tr10rs1_gpio1ldo_init = {
	.constraints = {
		.name = "axp288-gpio1ldo",
		.min_uV = 1800000,
		.max_uV = 3300000,
		.valid_ops_mask = REGULATOR_CHANGE_VOLTAGE |
				  REGULATOR_CHANGE_STATUS,
	},
	.num_consumer_supplies = ARRAY_SIZE(tr10rs1_gpio1ldo_supplies),
	.consumer_supplies = tr10rs1_gpio1ldo_supplies,
};

static const struct regulator_desc tr10rs1_sd_reg_descs[] = {
	{
		.name		= "axp288-dldo2",
		.id		= 0,
		.type		= REGULATOR_VOLTAGE,
		.ops		= &tr10rs1_axp288_reg_ops,
		.min_uV		= 700000,
		.uV_step	= 100000,
		.n_voltages	= 27,
		.vsel_reg	= 0x16,
		.vsel_mask	= 0x1f,
		.enable_reg	= 0x12,
		.enable_mask	= BIT(4),
		.enable_val	= BIT(4),
		.disable_val	= 0,
		.enable_time	= 2000,
	}, {
		.name		= "axp288-gpio1ldo",
		.id		= 1,
		.type		= REGULATOR_VOLTAGE,
		.ops		= &tr10rs1_axp288_reg_ops,
		.min_uV		= 700000,
		.uV_step	= 100000,
		.n_voltages	= 27,
		.vsel_reg	= 0x93,
		.vsel_mask	= 0x1f,
		.enable_reg	= XPOWER_GPI1_CTRL,
		.enable_mask	= GPI1_LDO_MASK,
		.enable_val	= GPI1_LDO_ON,
		.disable_val	= GPI1_LDO_OFF,
		.enable_time	= 2000,
	},
};

static void tr10rs1_register_sd_regulators(struct device *dev,
					   struct regmap *regmap)
{
	const struct regulator_init_data *inits[2] = {
		&tr10rs1_dldo2_init,
		&tr10rs1_gpio1ldo_init,
	};
	int i;

	if (!dmi_match(DMI_BIOS_VERSION, "FHBYT10A.86A.0044 X64"))
		return;

	for (i = 0; i < ARRAY_SIZE(tr10rs1_sd_reg_descs); i++) {
		struct regulator_config cfg = {
			.dev = dev,
			.init_data = inits[i],
			.regmap = regmap,
		};
		struct regulator_dev *rdev;

		rdev = devm_regulator_register(dev, &tr10rs1_sd_reg_descs[i],
					       &cfg);
		if (IS_ERR(rdev))
			dev_err(dev, "TR10RS1: failed to register %s: %ld\n",
				tr10rs1_sd_reg_descs[i].name, PTR_ERR(rdev));
	}
	dev_info(dev, "TR10RS1: registered AXP288 DLDO2 (vmmc) & GPIO1LDO (vqmmc) for 80860F14:01\n");
}
#else
static inline void tr10rs1_register_sd_regulators(struct device *dev,
						  struct regmap *regmap)
{
}
#endif

static int intel_xpower_pmic_opregion_probe(struct platform_device *pdev)
{
	struct device *parent = pdev->dev.parent;
	struct axp20x_dev *axp20x = dev_get_drvdata(parent);
	acpi_status status;
	int result;

	status = acpi_install_address_space_handler(ACPI_HANDLE(parent),
			ACPI_ADR_SPACE_GPIO, intel_xpower_pmic_gpio_handler,
			NULL, NULL);
	if (ACPI_FAILURE(status))
		return -ENODEV;

	result = intel_pmic_install_opregion_handler(&pdev->dev,
					ACPI_HANDLE(parent), axp20x->regmap,
					&intel_xpower_pmic_opregion_data);
	if (result) {
		acpi_remove_address_space_handler(ACPI_HANDLE(parent),
						  ACPI_ADR_SPACE_GPIO,
						  intel_xpower_pmic_gpio_handler);
		return result;
	}

	tr10rs1_register_sd_regulators(&pdev->dev, axp20x->regmap);

	return 0;
}

static struct platform_driver intel_xpower_pmic_opregion_driver = {
	.probe = intel_xpower_pmic_opregion_probe,
	.driver = {
		.name = "axp288_pmic_acpi",
	},
};
builtin_platform_driver(intel_xpower_pmic_opregion_driver);
