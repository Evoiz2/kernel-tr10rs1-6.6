// SPDX-License-Identifier: GPL-2.0-only
/*
 * extcon-axp288.c - X-Power AXP288 PMIC extcon cable detection driver
 *
 * Copyright (c) 2017-2018 Hans de Goede <hdegoede@redhat.com>
 * Copyright (C) 2015 Intel Corporation
 * Author: Ramakrishna Pallala <ramakrishna.pallala@intel.com>
 */

#include <linux/acpi.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/slab.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/property.h>
#include <linux/notifier.h>
#include <linux/extcon-provider.h>
#include <linux/regmap.h>
#include <linux/mfd/axp20x.h>
#include <linux/usb/role.h>
#include <linux/workqueue.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/dmi.h>
#include <linux/delay.h>

#include <asm/cpu_device_id.h>
#include <asm/intel-family.h>
#include <asm/iosf_mbi.h>

/* Power source status register */
#define PS_STAT_VBUS_TRIGGER		BIT(0)
#define PS_STAT_BAT_CHRG_DIR		BIT(2)
#define PS_STAT_VBUS_ABOVE_VHOLD	BIT(3)
#define PS_STAT_VBUS_VALID		BIT(4)
#define PS_STAT_VBUS_PRESENT		BIT(5)

/* BC module global register */
#define BC_GLOBAL_RUN			BIT(0)
#define BC_GLOBAL_DET_STAT		BIT(2)
#define BC_GLOBAL_DBP_TOUT		BIT(3)
#define BC_GLOBAL_VLGC_COM_SEL		BIT(4)
#define BC_GLOBAL_DCD_TOUT_MASK		(BIT(6)|BIT(5))
#define BC_GLOBAL_DCD_TOUT_300MS	0
#define BC_GLOBAL_DCD_TOUT_100MS	1
#define BC_GLOBAL_DCD_TOUT_500MS	2
#define BC_GLOBAL_DCD_TOUT_900MS	3
#define BC_GLOBAL_DCD_DET_SEL		BIT(7)

/* BC module vbus control and status register */
#define VBUS_CNTL_DPDM_PD_EN		BIT(4)
#define VBUS_CNTL_DPDM_FD_EN		BIT(5)
#define VBUS_CNTL_FIRST_PO_STAT		BIT(6)

/* BC USB status register */
#define USB_STAT_BUS_STAT_MASK		(BIT(3)|BIT(2)|BIT(1)|BIT(0))
#define USB_STAT_BUS_STAT_SHIFT		0
#define USB_STAT_BUS_STAT_ATHD		0
#define USB_STAT_BUS_STAT_CONN		1
#define USB_STAT_BUS_STAT_SUSP		2
#define USB_STAT_BUS_STAT_CONF		3
#define USB_STAT_USB_SS_MODE		BIT(4)
#define USB_STAT_DEAD_BAT_DET		BIT(6)
#define USB_STAT_DBP_UNCFG		BIT(7)

/* BC detect status register */
#define DET_STAT_MASK			(BIT(7)|BIT(6)|BIT(5))
#define DET_STAT_SHIFT			5
#define DET_STAT_SDP			1
#define DET_STAT_CDP			2
#define DET_STAT_DCP			3

enum axp288_extcon_reg {
	AXP288_PS_STAT_REG		= 0x00,
	AXP288_PS_BOOT_REASON_REG	= 0x02,
	AXP288_BC_GLOBAL_REG		= 0x2c,
	AXP288_BC_VBUS_CNTL_REG		= 0x2d,
	AXP288_BC_USB_STAT_REG		= 0x2e,
	AXP288_BC_DET_STAT_REG		= 0x2f,
};

enum axp288_extcon_irq {
	VBUS_FALLING_IRQ = 0,
	VBUS_RISING_IRQ,
	MV_CHNG_IRQ,
	BC_USB_CHNG_IRQ,
	EXTCON_IRQ_END,
};

static const unsigned int axp288_extcon_cables[] = {
	EXTCON_CHG_USB_SDP,
	EXTCON_CHG_USB_CDP,
	EXTCON_CHG_USB_DCP,
	EXTCON_USB,
	EXTCON_USB_HOST,
	EXTCON_NONE,
};

struct axp288_extcon_info {
	struct device *dev;
	struct regmap *regmap;
	struct regmap_irq_chip_data *regmap_irqc;
	struct usb_role_switch *role_sw;
	struct work_struct role_work;
	int irq[EXTCON_IRQ_END];
	struct extcon_dev *edev;
	struct extcon_dev *id_extcon;
	struct notifier_block id_nb;
	unsigned int previous_cable;
	bool vbus_attach;
	/* TR10RS1_USB_OTG_HOST: SUS1 D+/D- mux, SUS18 ID pin, NCORE15 5V VBUS boost, SUS26 red CHG LED gate */
	struct gpio_desc *otg_mux;
	struct gpio_desc *otg_id;
	struct gpio_desc *otg_vbus;
	struct gpio_desc *chg_led_off;
	int otg_id_irq;
	bool otg_host_active;
	struct delayed_work mux_check_work;
	struct delayed_work otg_id_work;
};

static struct gpiod_lookup_table tr10rs1_usb_mux_gpio_table = {
	.dev_id = "axp288_extcon",
	.table = {
		GPIO_LOOKUP("INT33FC:02", 1, "otg-mux", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("INT33FC:02", 18, "otg-id", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("INT33FC:01", 15, "otg-vbus", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("INT33FC:02", 26, "chg-led-off", GPIO_ACTIVE_HIGH),
		{}
	},
};
static bool tr10rs1_usb_mux_table_added;

static const struct x86_cpu_id cherry_trail_cpu_ids[] = {
	X86_MATCH_INTEL_FAM6_MODEL(ATOM_AIRMONT,	NULL),
	{}
};

/* Power up/down reason string array */
static const char * const axp288_pwr_up_down_info[] = {
	"Last wake caused by user pressing the power button",
	"Last wake caused by a charger insertion",
	"Last wake caused by a battery insertion",
	"Last wake caused by SOC initiated global reset",
	"Last wake caused by cold reset",
	"Last shutdown caused by PMIC UVLO threshold",
	"Last shutdown caused by SOC initiated cold off",
	"Last shutdown caused by user pressing the power button",
};

/*
 * Decode and log the given "reset source indicator" (rsi)
 * register and then clear it.
 */
static void axp288_extcon_log_rsi(struct axp288_extcon_info *info)
{
	unsigned int val, i, clear_mask = 0;
	unsigned long bits;
	int ret;

	ret = regmap_read(info->regmap, AXP288_PS_BOOT_REASON_REG, &val);
	if (ret < 0) {
		dev_err(info->dev, "failed to read reset source indicator\n");
		return;
	}

	bits = val & GENMASK(ARRAY_SIZE(axp288_pwr_up_down_info) - 1, 0);
	for_each_set_bit(i, &bits, ARRAY_SIZE(axp288_pwr_up_down_info))
		dev_dbg(info->dev, "%s\n", axp288_pwr_up_down_info[i]);
	clear_mask = bits;

	/* Clear the register value for next reboot (write 1 to clear bit) */
	regmap_write(info->regmap, AXP288_PS_BOOT_REASON_REG, clear_mask);
}

/*
 * The below code to control the USB role-switch on devices with an AXP288
 * may seem out of place, but there are 2 reasons why this is the best place
 * to control the USB role-switch on such devices:
 * 1) On many devices the USB role is controlled by AML code, but the AML code
 *    only switches between the host and none roles, because of Windows not
 *    really using device mode. To make device mode work we need to toggle
 *    between the none/device roles based on Vbus presence, and this driver
 *    gets interrupts on Vbus insertion / removal.
 * 2) In order for our BC1.2 charger detection to work properly the role
 *    mux must be properly set to device mode before we do the detection.
 */

/* Returns the id-pin value, note pulled low / false == host-mode */
static bool axp288_get_id_pin(struct axp288_extcon_info *info)
{
	enum usb_role role;

	if (info->id_extcon)
		return extcon_get_state(info->id_extcon, EXTCON_USB_HOST) <= 0;

	/* We cannot access the id-pin, see what mode the AML code has set */
	role = usb_role_switch_get_role(info->role_sw);
	return role != USB_ROLE_HOST;
}

static void axp288_usb_role_work(struct work_struct *work)
{
	struct axp288_extcon_info *info =
		container_of(work, struct axp288_extcon_info, role_work);
	enum usb_role role;
	bool id_pin;
	int ret;

	id_pin = axp288_get_id_pin(info);
	if (!id_pin)
		role = USB_ROLE_HOST;
	else if (info->vbus_attach)
		role = USB_ROLE_DEVICE;
	else
		role = USB_ROLE_NONE;

	ret = usb_role_switch_set_role(info->role_sw, role);
	if (ret)
		dev_err(info->dev, "failed to set role: %d\n", ret);
}

static bool axp288_get_vbus_attach(struct axp288_extcon_info *info)
{
	int ret, pwr_stat;

	ret = regmap_read(info->regmap, AXP288_PS_STAT_REG, &pwr_stat);
	if (ret < 0) {
		dev_err(info->dev, "failed to read vbus status\n");
		return false;
	}

	return !!(pwr_stat & PS_STAT_VBUS_VALID);
}

static int axp288_handle_chrg_det_event(struct axp288_extcon_info *info)
{
	int ret, stat, cfg;
	u8 chrg_type;
	unsigned int cable = info->previous_cable;
	bool vbus_attach = false;

	if (info->otg_host_active)
		return 0;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret < 0)
		return ret;

	vbus_attach = axp288_get_vbus_attach(info);
	if (!vbus_attach)
		goto no_vbus;

	/* Check charger detection completion status */
	ret = regmap_read(info->regmap, AXP288_BC_GLOBAL_REG, &cfg);
	if (ret < 0)
		goto dev_det_ret;
	if (cfg & BC_GLOBAL_DET_STAT) {
		dev_dbg(info->dev, "can't complete the charger detection\n");
		goto dev_det_ret;
	}

	ret = regmap_read(info->regmap, AXP288_BC_DET_STAT_REG, &stat);
	if (ret < 0)
		goto dev_det_ret;

	chrg_type = (stat & DET_STAT_MASK) >> DET_STAT_SHIFT;

	switch (chrg_type) {
	case DET_STAT_SDP:
		dev_dbg(info->dev, "sdp cable is connected\n");
		cable = EXTCON_CHG_USB_SDP;
		break;
	case DET_STAT_CDP:
		dev_dbg(info->dev, "cdp cable is connected\n");
		cable = EXTCON_CHG_USB_CDP;
		break;
	case DET_STAT_DCP:
		dev_dbg(info->dev, "dcp cable is connected\n");
		cable = EXTCON_CHG_USB_DCP;
		break;
	default:
		dev_warn(info->dev, "unknown (reserved) bc detect result\n");
		cable = EXTCON_CHG_USB_SDP;
	}

no_vbus:
	iosf_mbi_unblock_punit_i2c_access();

	extcon_set_state_sync(info->edev, info->previous_cable, false);
	if (info->previous_cable == EXTCON_CHG_USB_SDP)
		extcon_set_state_sync(info->edev, EXTCON_USB, false);

	if (vbus_attach) {
		extcon_set_state_sync(info->edev, cable, vbus_attach);
		if (cable == EXTCON_CHG_USB_SDP)
			extcon_set_state_sync(info->edev, EXTCON_USB,
						vbus_attach);

		info->previous_cable = cable;
	}

	if (info->otg_mux && !info->otg_host_active) {
		if (!vbus_attach) {
			gpiod_set_value_cansleep(info->otg_mux, 0);
			pm_relax(info->dev);
			dev_info(info->dev, "TR10RS1: USB detached, MUX (SUS pin 1) -> PMIC (0)\n");
		} else if (cable == EXTCON_CHG_USB_SDP || cable == EXTCON_CHG_USB_CDP) {
			gpiod_set_value_cansleep(info->otg_mux, 1);
			pm_stay_awake(info->dev);
			dev_info(info->dev, "TR10RS1: USB %s attached, MUX (SUS pin 1) -> DWC3 (1), stay_awake\n",
				 cable == EXTCON_CHG_USB_CDP ? "CDP" : "SDP");
		} else {
			gpiod_set_value_cansleep(info->otg_mux, 0);
			pm_relax(info->dev);
		}
	}

	if (info->role_sw && info->vbus_attach != vbus_attach) {
		info->vbus_attach = vbus_attach;
		/* Setting the role can take a while */
		queue_work(system_long_wq, &info->role_work);
	}

	return 0;

dev_det_ret:
	iosf_mbi_unblock_punit_i2c_access();

	if (ret < 0)
		dev_err(info->dev, "failed to detect BC Mod\n");

	return ret;
}

static int axp288_extcon_id_evt(struct notifier_block *nb,
				unsigned long event, void *param)
{
	struct axp288_extcon_info *info =
		container_of(nb, struct axp288_extcon_info, id_nb);

	/* We may not sleep and setting the role can take a while */
	queue_work(system_long_wq, &info->role_work);

	return NOTIFY_OK;
}

static irqreturn_t axp288_extcon_isr(int irq, void *data)
{
	struct axp288_extcon_info *info = data;
	int ret;

	/* TR10RS1: keep system awake 3s on VBUS/BC1.2 IRQ so DCP 2A charger enable finishes across s2idle */
	pm_wakeup_event(info->dev, 3000);
	ret = axp288_handle_chrg_det_event(info);
	if (ret < 0)
		dev_err(info->dev, "failed to handle the interrupt\n");

	return IRQ_HANDLED;
}

static int axp288_extcon_enable(struct axp288_extcon_info *info)
{
	int ret = 0;

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret < 0)
		return ret;

	regmap_update_bits(info->regmap, AXP288_BC_GLOBAL_REG,
						BC_GLOBAL_RUN, 0);
	/* Enable the charger detection logic */
	regmap_update_bits(info->regmap, AXP288_BC_GLOBAL_REG,
					BC_GLOBAL_RUN, BC_GLOBAL_RUN);

	iosf_mbi_unblock_punit_i2c_access();

	return ret;
}

static void axp288_otg_id_update(struct axp288_extcon_info *info)
{
	int id_val;

	if (!info->otg_id)
		return;

	id_val = gpiod_get_value_cansleep(info->otg_id);
	if (id_val < 0)
		return;

	if (id_val == 0) {
		if (!info->otg_host_active) {
			info->otg_host_active = true;
			if (info->previous_cable != EXTCON_NONE) {
				extcon_set_state_sync(info->edev, info->previous_cable, false);
				extcon_set_state_sync(info->edev, EXTCON_USB, false);
				info->previous_cable = EXTCON_NONE;
			}
			pm_relax(info->dev);
			/* TR10RS1: pull SUS GPIO 26 (charging_status_pin, active-LOW) HIGH before 5V boost so red LED stays OFF */
			if (info->chg_led_off)
				gpiod_set_value_cansleep(info->chg_led_off, 1);
			if (!iosf_mbi_block_punit_i2c_access()) {
				/* TR10RS1: disconnect VBUS path & disable charger while 5V OTG boost is active */
				regmap_update_bits(info->regmap, AXP20X_VBUS_IPSOUT_MGMT, BIT(7), BIT(7));
				regmap_update_bits(info->regmap, AXP20X_CHRG_CTRL1, BIT(7), 0);
				iosf_mbi_unblock_punit_i2c_access();
			}
			if (info->otg_mux)
				gpiod_set_value_cansleep(info->otg_mux, 0);
			if (info->otg_vbus)
				gpiod_set_value_cansleep(info->otg_vbus, 1);
			usleep_range(15000, 20000);
			extcon_set_state_sync(info->edev, EXTCON_USB_HOST, true);
			dev_info(info->dev, "TR10RS1: OTG Host attached (SUS18=0) -> MUX=0 (xHCI), 5V VBUS ON, red LED OFF (SUS26=1)\n");
		} else {
			if (info->chg_led_off)
				gpiod_set_value_cansleep(info->chg_led_off, 1);
			if (info->otg_mux)
				gpiod_set_value_cansleep(info->otg_mux, 0);
			if (info->otg_vbus)
				gpiod_set_value_cansleep(info->otg_vbus, 1);
		}
	} else if (info->otg_host_active) {
		extcon_set_state_sync(info->edev, EXTCON_USB_HOST, false);
		if (info->otg_vbus)
			gpiod_set_value_cansleep(info->otg_vbus, 0);
		msleep(50);
		if (!iosf_mbi_block_punit_i2c_access()) {
			/* TR10RS1: restore VBUS path & re-enable charger after 5V OTG boost turns off */
			regmap_update_bits(info->regmap, AXP20X_VBUS_IPSOUT_MGMT, BIT(7), 0);
			regmap_update_bits(info->regmap, AXP20X_CHRG_CTRL1, BIT(7), BIT(7));
			iosf_mbi_unblock_punit_i2c_access();
		}
		if (info->chg_led_off)
			gpiod_set_value_cansleep(info->chg_led_off, 0);
		info->otg_host_active = false;
		if (info->otg_mux)
			gpiod_set_value_cansleep(info->otg_mux, 0);
		dev_info(info->dev, "TR10RS1: OTG Host detached (SUS18=1) -> 5V VBUS OFF, red LED auto (SUS26=0)\n");
		schedule_delayed_work(&info->mux_check_work, msecs_to_jiffies(300));
	}
}

static void axp288_otg_id_work(struct work_struct *work)
{
	struct axp288_extcon_info *info =
		container_of(work, struct axp288_extcon_info, otg_id_work.work);

	axp288_otg_id_update(info);
}

static irqreturn_t axp288_otg_id_isr(int irq, void *data)
{
	struct axp288_extcon_info *info = data;

	mod_delayed_work(system_long_wq, &info->otg_id_work, msecs_to_jiffies(50));
	return IRQ_HANDLED;
}

static void axp288_mux_check_work(struct work_struct *work)
{
	struct axp288_extcon_info *info =
		container_of(work, struct axp288_extcon_info, mux_check_work.work);
	bool vbus = false;

	if (info->otg_host_active)
		return;
	if (!iosf_mbi_block_punit_i2c_access()) {
		vbus = axp288_get_vbus_attach(info);
		iosf_mbi_unblock_punit_i2c_access();
	}
	if (vbus && info->previous_cable == EXTCON_NONE)
		axp288_handle_chrg_det_event(info);
}

static void axp288_cancel_mux_work(void *data)
{
	struct axp288_extcon_info *info = data;

	cancel_delayed_work_sync(&info->mux_check_work);
	cancel_delayed_work_sync(&info->otg_id_work);
	if (info->otg_vbus)
		gpiod_set_value_cansleep(info->otg_vbus, 0);
	if (info->chg_led_off)
		gpiod_set_value_cansleep(info->chg_led_off, 0);
	if (info->otg_host_active && !iosf_mbi_block_punit_i2c_access()) {
		regmap_update_bits(info->regmap, AXP20X_VBUS_IPSOUT_MGMT, BIT(7), 0);
		regmap_update_bits(info->regmap, AXP20X_CHRG_CTRL1, BIT(7), BIT(7));
		iosf_mbi_unblock_punit_i2c_access();
	}
}

static void axp288_put_role_sw(void *data)
{
	struct axp288_extcon_info *info = data;

	cancel_work_sync(&info->role_work);
	usb_role_switch_put(info->role_sw);
}

static int axp288_extcon_find_role_sw(struct axp288_extcon_info *info)
{
	const struct software_node *swnode;
	struct fwnode_handle *fwnode;

	if (!x86_match_cpu(cherry_trail_cpu_ids))
		return 0;

	swnode = software_node_find_by_name(NULL, "intel-xhci-usb-sw");
	if (!swnode)
		return -EPROBE_DEFER;

	fwnode = software_node_fwnode(swnode);
	info->role_sw = usb_role_switch_find_by_fwnode(fwnode);
	fwnode_handle_put(fwnode);

	return info->role_sw ? 0 : -EPROBE_DEFER;
}

static int axp288_extcon_probe(struct platform_device *pdev)
{
	struct axp288_extcon_info *info;
	struct axp20x_dev *axp20x = dev_get_drvdata(pdev->dev.parent);
	struct device *dev = &pdev->dev;
	struct acpi_device *adev;
	int ret, i, pirq;

	info = devm_kzalloc(&pdev->dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;

	info->dev = &pdev->dev;
	info->regmap = axp20x->regmap;
	info->regmap_irqc = axp20x->regmap_irqc;
	info->previous_cable = EXTCON_NONE;
	INIT_WORK(&info->role_work, axp288_usb_role_work);
	info->id_nb.notifier_call = axp288_extcon_id_evt;

	platform_set_drvdata(pdev, info);

	ret = axp288_extcon_find_role_sw(info);
	if (ret)
		return ret;

	if (info->role_sw) {
		ret = devm_add_action_or_reset(dev, axp288_put_role_sw, info);
		if (ret)
			return ret;

		adev = acpi_dev_get_first_match_dev("INT3496", NULL, -1);
		if (adev) {
			info->id_extcon = extcon_get_extcon_dev(acpi_dev_name(adev));
			acpi_dev_put(adev);
			if (IS_ERR(info->id_extcon))
				return PTR_ERR(info->id_extcon);

			dev_info(dev, "controlling USB role\n");
		} else {
			dev_info(dev, "controlling USB role based on Vbus presence\n");
		}
	}

	INIT_DELAYED_WORK(&info->mux_check_work, axp288_mux_check_work);
	INIT_DELAYED_WORK(&info->otg_id_work, axp288_otg_id_work);
	ret = devm_add_action_or_reset(dev, axp288_cancel_mux_work, info);
	if (ret)
		return ret;

	if (dmi_match(DMI_BIOS_VERSION, "FHBYT10A.86A.0044 X64")) {
		if (!tr10rs1_usb_mux_table_added) {
			gpiod_add_lookup_table(&tr10rs1_usb_mux_gpio_table);
			tr10rs1_usb_mux_table_added = true;
		}
		info->otg_mux = devm_gpiod_get_optional(dev, "otg-mux", GPIOD_OUT_LOW);
		if (IS_ERR(info->otg_mux)) {
			if (PTR_ERR(info->otg_mux) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			dev_warn(dev, "TR10RS1: otg-mux unavailable (%ld)\n", PTR_ERR(info->otg_mux));
			info->otg_mux = NULL;
		}
		info->otg_id = devm_gpiod_get_optional(dev, "otg-id", GPIOD_IN);
		if (IS_ERR(info->otg_id)) {
			if (PTR_ERR(info->otg_id) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			dev_warn(dev, "TR10RS1: otg-id unavailable (%ld)\n", PTR_ERR(info->otg_id));
			info->otg_id = NULL;
		}
		info->otg_vbus = devm_gpiod_get_optional(dev, "otg-vbus", GPIOD_OUT_LOW);
		if (IS_ERR(info->otg_vbus)) {
			if (PTR_ERR(info->otg_vbus) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			dev_warn(dev, "TR10RS1: otg-vbus unavailable (%ld)\n", PTR_ERR(info->otg_vbus));
			info->otg_vbus = NULL;
		}
		info->chg_led_off = devm_gpiod_get_optional(dev, "chg-led-off", GPIOD_OUT_LOW);
		if (IS_ERR(info->chg_led_off)) {
			if (PTR_ERR(info->chg_led_off) == -EPROBE_DEFER)
				return -EPROBE_DEFER;
			dev_warn(dev, "TR10RS1: chg-led-off (SUS26) unavailable (%ld)\n", PTR_ERR(info->chg_led_off));
			info->chg_led_off = NULL;
		}
		if (info->otg_mux)
			dev_info(dev, "TR10RS1: USB MUX (SUS1) ok, OTG ID (SUS18)=%s, 5V VBUS (NCORE15)=%s, LED gate (SUS26)=%s\n",
				 info->otg_id ? "ok" : "none", info->otg_vbus ? "ok" : "none",
				 info->chg_led_off ? "ok" : "none");
	}

	ret = iosf_mbi_block_punit_i2c_access();
	if (ret < 0)
		return ret;

	info->vbus_attach = axp288_get_vbus_attach(info);

	axp288_extcon_log_rsi(info);

	iosf_mbi_unblock_punit_i2c_access();

	/* Initialize extcon device */
	info->edev = devm_extcon_dev_allocate(&pdev->dev,
					      axp288_extcon_cables);
	if (IS_ERR(info->edev)) {
		dev_err(&pdev->dev, "failed to allocate memory for extcon\n");
		return PTR_ERR(info->edev);
	}

	/* Register extcon device */
	ret = devm_extcon_dev_register(&pdev->dev, info->edev);
	if (ret) {
		dev_err(&pdev->dev, "failed to register extcon device\n");
		return ret;
	}

	for (i = 0; i < EXTCON_IRQ_END; i++) {
		pirq = platform_get_irq(pdev, i);
		if (pirq < 0)
			return pirq;

		info->irq[i] = regmap_irq_get_virq(info->regmap_irqc, pirq);
		if (info->irq[i] < 0) {
			dev_err(&pdev->dev,
				"failed to get virtual interrupt=%d\n", pirq);
			ret = info->irq[i];
			return ret;
		}

		ret = devm_request_threaded_irq(&pdev->dev, info->irq[i],
				NULL, axp288_extcon_isr,
				IRQF_ONESHOT | IRQF_NO_SUSPEND,
				pdev->name, info);
		if (ret) {
			dev_err(&pdev->dev, "failed to request interrupt=%d\n",
							info->irq[i]);
			return ret;
		}
	}

	if (info->id_extcon) {
		ret = devm_extcon_register_notifier_all(dev, info->id_extcon,
							&info->id_nb);
		if (ret)
			return ret;
	}

	/* Make sure the role-sw is set correctly before doing BC detection */
	if (info->role_sw) {
		queue_work(system_long_wq, &info->role_work);
		flush_work(&info->role_work);
	}

	/* Start charger cable type detection */
	ret = axp288_extcon_enable(info);
	if (ret < 0)
		return ret;

	device_init_wakeup(dev, true);
	platform_set_drvdata(pdev, info);

	if (info->otg_id) {
		info->otg_id_irq = gpiod_to_irq(info->otg_id);
		if (info->otg_id_irq > 0) {
			ret = devm_request_threaded_irq(dev, info->otg_id_irq,
					NULL, axp288_otg_id_isr,
					IRQF_TRIGGER_RISING | IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
					"tr10rs1-otg-id", info);
			if (ret)
				dev_warn(dev, "TR10RS1: OTG ID IRQ %d failed: %d\n", info->otg_id_irq, ret);
		}
		axp288_otg_id_update(info);
	}
	if (info->otg_mux && !info->otg_host_active)
		schedule_delayed_work(&info->mux_check_work, msecs_to_jiffies(1500));

	return 0;
}

static int __maybe_unused axp288_extcon_suspend(struct device *dev)
{
	struct axp288_extcon_info *info = dev_get_drvdata(dev);

	if (device_may_wakeup(dev)) {
		enable_irq_wake(info->irq[VBUS_RISING_IRQ]);
		enable_irq_wake(info->irq[BC_USB_CHNG_IRQ]);
	}

	return 0;
}

static int __maybe_unused axp288_extcon_resume(struct device *dev)
{
	struct axp288_extcon_info *info = dev_get_drvdata(dev);

	/*
	 * Wakeup when a charger is connected to do charger-type
	 * connection and generate an extcon event which makes the
	 * axp288 charger driver set the input current limit.
	 */
	if (device_may_wakeup(dev)) {
		disable_irq_wake(info->irq[BC_USB_CHNG_IRQ]);
		disable_irq_wake(info->irq[VBUS_RISING_IRQ]);
	}

	if (info && info->otg_id)
		mod_delayed_work(system_long_wq, &info->otg_id_work, msecs_to_jiffies(100));
	if (info && info->otg_mux && !info->otg_host_active) {
		info->previous_cable = EXTCON_NONE;
		schedule_delayed_work(&info->mux_check_work, msecs_to_jiffies(300));
	}

	return 0;
}

static SIMPLE_DEV_PM_OPS(axp288_extcon_pm_ops, axp288_extcon_suspend,
			 axp288_extcon_resume);

static const struct platform_device_id axp288_extcon_table[] = {
	{ .name = "axp288_extcon" },
	{},
};
MODULE_DEVICE_TABLE(platform, axp288_extcon_table);

static struct platform_driver axp288_extcon_driver = {
	.probe = axp288_extcon_probe,
	.id_table = axp288_extcon_table,
	.driver = {
		.name = "axp288_extcon",
		.pm = &axp288_extcon_pm_ops,
	},
};
module_platform_driver(axp288_extcon_driver);

MODULE_AUTHOR("Ramakrishna Pallala <ramakrishna.pallala@intel.com>");
MODULE_AUTHOR("Hans de Goede <hdegoede@redhat.com>");
MODULE_DESCRIPTION("X-Powers AXP288 extcon driver");
MODULE_LICENSE("GPL v2");
