// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * DMI based code to deal with broken DSDTs on X86 tablets which ship with
 * Android as (part of) the factory image. The factory kernels shipped on these
 * devices typically have a bunch of things hardcoded, rather than specified
 * in their DSDT.
 *
 * Copyright (C) 2021-2023 Hans de Goede <hdegoede@redhat.com>
 */

#include <linux/acpi.h>
#include <linux/gpio/machine.h>
#include <linux/input.h>
#include <linux/clk.h>
#include <linux/clkdev.h>
#include <linux/pci.h>
#include <linux/platform_device.h>
#include <media/v4l2-fwnode.h>

#include "shared-psy-info.h"
#include "x86-android-tablets.h"

/* Acer Iconia One 7 B1-750 has an Android factory img with everything hardcoded */
static const char * const acer_b1_750_mount_matrix[] = {
	"-1", "0", "0",
	"0", "1", "0",
	"0", "0", "1"
};

static const struct property_entry acer_b1_750_bma250e_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", acer_b1_750_mount_matrix),
	{ }
};

static const struct software_node acer_b1_750_bma250e_node = {
	.properties = acer_b1_750_bma250e_props,
};

static const struct x86_i2c_client_info acer_b1_750_i2c_clients[] __initconst = {
	{
		/* Novatek NVT-ts touchscreen */
		.board_info = {
			.type = "NVT-ts",
			.addr = 0x34,
			.dev_name = "NVT-ts",
		},
		.adapter_path = "\\_SB_.I2C4",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FC:02",
			.index = 3,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_LOW,
		},
	}, {
		/* BMA250E accelerometer */
		.board_info = {
			.type = "bma250e",
			.addr = 0x18,
			.swnode = &acer_b1_750_bma250e_node,
		},
		.adapter_path = "\\_SB_.I2C3",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FC:02",
			.index = 25,
			.trigger = ACPI_LEVEL_SENSITIVE,
			.polarity = ACPI_ACTIVE_HIGH,
		},
	},
};

static struct gpiod_lookup_table acer_b1_750_nvt_ts_gpios = {
	.dev_id = "i2c-NVT-ts",
	.table = {
		GPIO_LOOKUP("INT33FC:01", 26, "reset", GPIO_ACTIVE_LOW),
		{ }
	},
};

static struct gpiod_lookup_table * const acer_b1_750_gpios[] = {
	&acer_b1_750_nvt_ts_gpios,
	&int3496_reference_gpios,
	NULL
};

const struct x86_dev_info acer_b1_750_info __initconst = {
	.i2c_client_info = acer_b1_750_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(acer_b1_750_i2c_clients),
	.pdev_info = int3496_pdevs,
	.pdev_count = 1,
	.gpiod_lookup_tables = acer_b1_750_gpios,
};

/*
 * Advantech MICA-071
 * This is a standard Windows tablet, but it has an extra "quick launch" button
 * which is not described in the ACPI tables in anyway.
 * Use the x86-android-tablets infra to create a gpio-button device for this.
 */
static const struct x86_gpio_button advantech_mica_071_button __initconst = {
	.button = {
		.code = KEY_PROG1,
		.active_low = true,
		.desc = "prog1_key",
		.type = EV_KEY,
		.wakeup = false,
		.debounce_interval = 50,
	},
	.chip = "INT33FC:00",
	.pin = 2,
};

const struct x86_dev_info advantech_mica_071_info __initconst = {
	.gpio_button = &advantech_mica_071_button,
	.gpio_button_count = 1,
};

/*
 * When booted with the BIOS set to Android mode the Chuwi Hi8 (CWI509) DSDT
 * contains a whole bunch of bogus ACPI I2C devices and is missing entries
 * for the touchscreen and the accelerometer.
 */
static const struct property_entry chuwi_hi8_gsl1680_props[] = {
	PROPERTY_ENTRY_U32("touchscreen-size-x", 1665),
	PROPERTY_ENTRY_U32("touchscreen-size-y", 1140),
	PROPERTY_ENTRY_BOOL("touchscreen-swapped-x-y"),
	PROPERTY_ENTRY_BOOL("silead,home-button"),
	PROPERTY_ENTRY_STRING("firmware-name", "gsl1680-chuwi-hi8.fw"),
	{ }
};

static const struct software_node chuwi_hi8_gsl1680_node = {
	.properties = chuwi_hi8_gsl1680_props,
};

static const char * const chuwi_hi8_mount_matrix[] = {
	"1", "0", "0",
	"0", "-1", "0",
	"0", "0", "1"
};

static const struct property_entry chuwi_hi8_bma250e_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", chuwi_hi8_mount_matrix),
	{ }
};

static const struct software_node chuwi_hi8_bma250e_node = {
	.properties = chuwi_hi8_bma250e_props,
};

static const struct x86_i2c_client_info chuwi_hi8_i2c_clients[] __initconst = {
	{
		/* Silead touchscreen */
		.board_info = {
			.type = "gsl1680",
			.addr = 0x40,
			.swnode = &chuwi_hi8_gsl1680_node,
		},
		.adapter_path = "\\_SB_.I2C4",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_APIC,
			.index = 0x44,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_HIGH,
		},
	}, {
		/* BMA250E accelerometer */
		.board_info = {
			.type = "bma250e",
			.addr = 0x18,
			.swnode = &chuwi_hi8_bma250e_node,
		},
		.adapter_path = "\\_SB_.I2C3",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FC:02",
			.index = 23,
			.trigger = ACPI_LEVEL_SENSITIVE,
			.polarity = ACPI_ACTIVE_HIGH,
		},
	},
};

static int __init chuwi_hi8_init(void)
{
	/*
	 * Avoid the acpi_unregister_gsi() call in x86_acpi_irq_helper_get()
	 * breaking the touchscreen + logging various errors when the Windows
	 * BIOS is used.
	 */
	if (acpi_dev_present("MSSL0001", NULL, 1))
		return -ENODEV;

	return 0;
}

const struct x86_dev_info chuwi_hi8_info __initconst = {
	.i2c_client_info = chuwi_hi8_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(chuwi_hi8_i2c_clients),
	.init = chuwi_hi8_init,
};

/*
 * Cyberbook T116 Android version
 * This comes in both Windows and Android versions and even on Android
 * the DSDT is mostly sane. This tablet has 2 extra general purpose buttons
 * in the button row with the power + volume-buttons labeled P and F.
 * Use the x86-android-tablets infra to create a gpio-button device for these.
 */
static const struct x86_gpio_button cyberbook_t116_buttons[] __initconst = {
	{
		.button = {
			.code = KEY_PROG1,
			.active_low = true,
			.desc = "prog1_key",
			.type = EV_KEY,
			.wakeup = false,
			.debounce_interval = 50,
		},
		.chip = "INT33FF:00",
		.pin = 30,
	},
	{
		.button = {
			.code = KEY_PROG2,
			.active_low = true,
			.desc = "prog2_key",
			.type = EV_KEY,
			.wakeup = false,
			.debounce_interval = 50,
		},
		.chip = "INT33FF:03",
		.pin = 48,
	},
};

const struct x86_dev_info cyberbook_t116_info __initconst = {
	.gpio_button = cyberbook_t116_buttons,
	.gpio_button_count = ARRAY_SIZE(cyberbook_t116_buttons),
};

#define CZC_EC_EXTRA_PORT	0x68
#define CZC_EC_ANDROID_KEYS	0x63

static int __init czc_p10t_init(void)
{
	/*
	 * The device boots up in "Windows 7" mode, when the home button sends a
	 * Windows specific key sequence (Left Meta + D) and the second button
	 * sends an unknown one while also toggling the Radio Kill Switch.
	 * This is a surprising behavior when the second button is labeled "Back".
	 *
	 * The vendor-supplied Android-x86 build switches the device to a "Android"
	 * mode by writing value 0x63 to the I/O port 0x68. This just seems to just
	 * set bit 6 on address 0x96 in the EC region; switching the bit directly
	 * seems to achieve the same result. It uses a "p10t_switcher" to do the
	 * job. It doesn't seem to be able to do anything else, and no other use
	 * of the port 0x68 is known.
	 *
	 * In the Android mode, the home button sends just a single scancode,
	 * which can be handled in Linux userspace more reasonably and the back
	 * button only sends a scancode without toggling the kill switch.
	 * The scancode can then be mapped either to Back or RF Kill functionality
	 * in userspace, depending on how the button is labeled on that particular
	 * model.
	 */
	outb(CZC_EC_ANDROID_KEYS, CZC_EC_EXTRA_PORT);
	return 0;
}

const struct x86_dev_info czc_p10t __initconst = {
	.init = czc_p10t_init,
};

/* Medion Lifetab S10346 tablets have an Android factory img with everything hardcoded */
static const char * const medion_lifetab_s10346_accel_mount_matrix[] = {
	"0", "1", "0",
	"1", "0", "0",
	"0", "0", "1"
};

static const struct property_entry medion_lifetab_s10346_accel_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", medion_lifetab_s10346_accel_mount_matrix),
	{ }
};

static const struct software_node medion_lifetab_s10346_accel_node = {
	.properties = medion_lifetab_s10346_accel_props,
};

/* Note the LCD panel is mounted upside down, this is correctly indicated in the VBT */
static const struct property_entry medion_lifetab_s10346_touchscreen_props[] = {
	PROPERTY_ENTRY_BOOL("touchscreen-inverted-x"),
	PROPERTY_ENTRY_BOOL("touchscreen-swapped-x-y"),
	{ }
};

static const struct software_node medion_lifetab_s10346_touchscreen_node = {
	.properties = medion_lifetab_s10346_touchscreen_props,
};

static const struct x86_i2c_client_info medion_lifetab_s10346_i2c_clients[] __initconst = {
	{
		/* kxtj21009 accel */
		.board_info = {
			.type = "kxtj21009",
			.addr = 0x0f,
			.dev_name = "kxtj21009",
			.swnode = &medion_lifetab_s10346_accel_node,
		},
		.adapter_path = "\\_SB_.I2C3",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FC:02",
			.index = 23,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_HIGH,
		},
	}, {
		/* goodix touchscreen */
		.board_info = {
			.type = "GDIX1001:00",
			.addr = 0x14,
			.dev_name = "goodix_ts",
			.swnode = &medion_lifetab_s10346_touchscreen_node,
		},
		.adapter_path = "\\_SB_.I2C4",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_APIC,
			.index = 0x44,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_LOW,
		},
	},
};

static struct gpiod_lookup_table medion_lifetab_s10346_goodix_gpios = {
	.dev_id = "i2c-goodix_ts",
	.table = {
		GPIO_LOOKUP("INT33FC:01", 26, "reset", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("INT33FC:02", 3, "irq", GPIO_ACTIVE_HIGH),
		{ }
	},
};

static struct gpiod_lookup_table * const medion_lifetab_s10346_gpios[] = {
	&medion_lifetab_s10346_goodix_gpios,
	NULL
};

const struct x86_dev_info medion_lifetab_s10346_info __initconst = {
	.i2c_client_info = medion_lifetab_s10346_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(medion_lifetab_s10346_i2c_clients),
	.gpiod_lookup_tables = medion_lifetab_s10346_gpios,
};

/* Nextbook Ares 8 (BYT) tablets have an Android factory img with everything hardcoded */
static const char * const nextbook_ares8_accel_mount_matrix[] = {
	"0", "-1", "0",
	"-1", "0", "0",
	"0", "0", "1"
};

static const struct property_entry nextbook_ares8_accel_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", nextbook_ares8_accel_mount_matrix),
	{ }
};

static const struct software_node nextbook_ares8_accel_node = {
	.properties = nextbook_ares8_accel_props,
};

static const struct property_entry nextbook_ares8_touchscreen_props[] = {
	PROPERTY_ENTRY_U32("touchscreen-size-x", 800),
	PROPERTY_ENTRY_U32("touchscreen-size-y", 1280),
	{ }
};

static const struct software_node nextbook_ares8_touchscreen_node = {
	.properties = nextbook_ares8_touchscreen_props,
};

static const struct x86_i2c_client_info nextbook_ares8_i2c_clients[] __initconst = {
	{
		/* Freescale MMA8653FC accel */
		.board_info = {
			.type = "mma8653",
			.addr = 0x1d,
			.dev_name = "mma8653",
			.swnode = &nextbook_ares8_accel_node,
		},
		.adapter_path = "\\_SB_.I2C3",
	}, {
		/* FT5416DQ9 touchscreen controller */
		.board_info = {
			.type = "edt-ft5x06",
			.addr = 0x38,
			.dev_name = "ft5416",
			.swnode = &nextbook_ares8_touchscreen_node,
		},
		.adapter_path = "\\_SB_.I2C4",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FC:02",
			.index = 3,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_LOW,
		},
	},
};

static struct gpiod_lookup_table * const nextbook_ares8_gpios[] = {
	&int3496_reference_gpios,
	NULL
};

const struct x86_dev_info nextbook_ares8_info __initconst = {
	.i2c_client_info = nextbook_ares8_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(nextbook_ares8_i2c_clients),
	.pdev_info = int3496_pdevs,
	.pdev_count = 1,
	.gpiod_lookup_tables = nextbook_ares8_gpios,
};

/* Nextbook Ares 8A (CHT) tablets have an Android factory img with everything hardcoded */
static const char * const nextbook_ares8a_accel_mount_matrix[] = {
	"1", "0", "0",
	"0", "-1", "0",
	"0", "0", "1"
};

static const struct property_entry nextbook_ares8a_accel_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", nextbook_ares8a_accel_mount_matrix),
	{ }
};

static const struct software_node nextbook_ares8a_accel_node = {
	.properties = nextbook_ares8a_accel_props,
};

static const struct x86_i2c_client_info nextbook_ares8a_i2c_clients[] __initconst = {
	{
		/* Freescale MMA8653FC accel */
		.board_info = {
			.type = "mma8653",
			.addr = 0x1d,
			.dev_name = "mma8653",
			.swnode = &nextbook_ares8a_accel_node,
		},
		.adapter_path = "\\_SB_.PCI0.I2C3",
	}, {
		/* FT5416DQ9 touchscreen controller */
		.board_info = {
			.type = "edt-ft5x06",
			.addr = 0x38,
			.dev_name = "ft5416",
			.swnode = &nextbook_ares8_touchscreen_node,
		},
		.adapter_path = "\\_SB_.PCI0.I2C6",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_GPIOINT,
			.chip = "INT33FF:01",
			.index = 17,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_LOW,
		},
	},
};

static struct gpiod_lookup_table nextbook_ares8a_ft5416_gpios = {
	.dev_id = "i2c-ft5416",
	.table = {
		GPIO_LOOKUP("INT33FF:01", 25, "reset", GPIO_ACTIVE_LOW),
		{ }
	},
};

static struct gpiod_lookup_table * const nextbook_ares8a_gpios[] = {
	&nextbook_ares8a_ft5416_gpios,
	NULL
};

const struct x86_dev_info nextbook_ares8a_info __initconst = {
	.i2c_client_info = nextbook_ares8a_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(nextbook_ares8a_i2c_clients),
	.gpiod_lookup_tables = nextbook_ares8a_gpios,
};

/*
 * Peaq C1010
 * This is a standard Windows tablet, but it has a special Dolby button.
 * This button has a WMI interface, but that is broken. Instead of trying to
 * use the broken WMI interface, instantiate a gpio_keys device for this.
 */
static const struct x86_gpio_button peaq_c1010_button __initconst = {
	.button = {
		.code = KEY_SOUND,
		.active_low = true,
		.desc = "dolby_key",
		.type = EV_KEY,
		.wakeup = false,
		.debounce_interval = 50,
	},
	.chip = "INT33FC:00",
	.pin = 3,
};

const struct x86_dev_info peaq_c1010_info __initconst = {
	.gpio_button = &peaq_c1010_button,
	.gpio_button_count = 1,
	/*
	 * Move the ACPI event handler used by the broken WMI interface out of
	 * the way. This is the only event handler on INT33FC:00.
	 */
	.invalid_aei_gpiochip = "INT33FC:00",
};

/*
 * Whitelabel (sold as various brands) TM800A550L tablets.
 * These tablet's DSDT contains a whole bunch of bogus ACPI I2C devices
 * (removed through acpi_quirk_skip_i2c_client_enumeration()) and
 * the touchscreen fwnode has the wrong GPIOs.
 */
static const char * const whitelabel_tm800a550l_accel_mount_matrix[] = {
	"-1", "0", "0",
	"0", "1", "0",
	"0", "0", "1"
};

static const struct property_entry whitelabel_tm800a550l_accel_props[] = {
	PROPERTY_ENTRY_STRING_ARRAY("mount-matrix", whitelabel_tm800a550l_accel_mount_matrix),
	{ }
};

static const struct software_node whitelabel_tm800a550l_accel_node = {
	.properties = whitelabel_tm800a550l_accel_props,
};

static const struct property_entry whitelabel_tm800a550l_goodix_props[] = {
	PROPERTY_ENTRY_STRING("firmware-name", "gt912-tm800a550l.fw"),
	PROPERTY_ENTRY_STRING("goodix,config-name", "gt912-tm800a550l.cfg"),
	PROPERTY_ENTRY_U32("goodix,main-clk", 54),
	{ }
};

static const struct software_node whitelabel_tm800a550l_goodix_node = {
	.properties = whitelabel_tm800a550l_goodix_props,
};

static const struct x86_i2c_client_info whitelabel_tm800a550l_i2c_clients[] __initconst = {
	{
		/* goodix touchscreen */
		.board_info = {
			.type = "GDIX1001:00",
			.addr = 0x14,
			.dev_name = "goodix_ts",
			.swnode = &whitelabel_tm800a550l_goodix_node,
		},
		.adapter_path = "\\_SB_.I2C2",
		.irq_data = {
			.type = X86_ACPI_IRQ_TYPE_APIC,
			.index = 0x44,
			.trigger = ACPI_EDGE_SENSITIVE,
			.polarity = ACPI_ACTIVE_HIGH,
		},
	}, {
		/* kxcj91008 accel */
		.board_info = {
			.type = "kxcj91008",
			.addr = 0x0f,
			.dev_name = "kxcj91008",
			.swnode = &whitelabel_tm800a550l_accel_node,
		},
		.adapter_path = "\\_SB_.I2C3",
	},
};

static struct gpiod_lookup_table whitelabel_tm800a550l_goodix_gpios = {
	.dev_id = "i2c-goodix_ts",
	.table = {
		GPIO_LOOKUP("INT33FC:01", 26, "reset", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP("INT33FC:02", 3, "irq", GPIO_ACTIVE_HIGH),
		{ }
	},
};

static struct gpiod_lookup_table * const whitelabel_tm800a550l_gpios[] = {
	&whitelabel_tm800a550l_goodix_gpios,
	NULL
};

const struct x86_dev_info whitelabel_tm800a550l_info __initconst = {
	.i2c_client_info = whitelabel_tm800a550l_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(whitelabel_tm800a550l_i2c_clients),
	.gpiod_lookup_tables = whitelabel_tm800a550l_gpios,
};

/*
 * If the EFI bootloader is not Xiaomi's own signed Android loader, then the
 * Xiaomi Mi Pad 2 X86 tablet sets OSID in the DSDT to 1 (Windows), causing
 * a bunch of devices to be hidden.
 *
 * This takes care of instantiating the hidden devices manually.
 */
static const struct x86_i2c_client_info xiaomi_mipad2_i2c_clients[] __initconst = {
	{
		/* BQ27520 fuel-gauge */
		.board_info = {
			.type = "bq27520",
			.addr = 0x55,
			.dev_name = "bq27520",
			.swnode = &fg_bq25890_supply_node,
		},
		.adapter_path = "\\_SB_.PCI0.I2C1",
	}, {
		/* KTD2026 RGB notification LED controller */
		.board_info = {
			.type = "ktd2026",
			.addr = 0x30,
			.dev_name = "ktd2026",
		},
		.adapter_path = "\\_SB_.PCI0.I2C3",
	},
};

const struct x86_dev_info xiaomi_mipad2_info __initconst = {
	.i2c_client_info = xiaomi_mipad2_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(xiaomi_mipad2_i2c_clients),
};

/*
 * Canaima / ECS TR10RS1 (Bay Trail + AXP288 + AtomISP2400)
 * BIOS hides camera sensors in DSDT; instantiate OV2680 (rear, i2c-2 0x37, CSI port 1)
 * and GC0310 (front, i2c-2 0x21, CSI port 0) with V4L2 software_node graph,
 * NCORE GPIOs, 19.2 MHz PMC clocks, and AXP288 P28P/P18P camera rails.
 */
static const struct software_node tr10rs1_isp_port0_ep_node;
static const struct software_node tr10rs1_isp_port1_ep_node;
static const struct software_node tr10rs1_ov2680_ep_node;
static const struct software_node tr10rs1_gc0310_ep_node;

static const u32 tr10rs1_csi_data_lanes[] = { 1 };
static const u64 tr10rs1_ov2680_link_freqs[] = { 331200000ULL };

static const struct software_node_ref_args tr10rs1_isp_port0_ref[] = {
	SOFTWARE_NODE_REFERENCE(&tr10rs1_gc0310_ep_node),
};

static const struct software_node_ref_args tr10rs1_isp_port1_ref[] = {
	SOFTWARE_NODE_REFERENCE(&tr10rs1_ov2680_ep_node),
};

static const struct software_node_ref_args tr10rs1_ov2680_ep_ref[] = {
	SOFTWARE_NODE_REFERENCE(&tr10rs1_isp_port1_ep_node),
};

static const struct software_node_ref_args tr10rs1_gc0310_ep_ref[] = {
	SOFTWARE_NODE_REFERENCE(&tr10rs1_isp_port0_ep_node),
};

static const struct property_entry tr10rs1_isp_port0_ep_props[] = {
	PROPERTY_ENTRY_U32_ARRAY("data-lanes", tr10rs1_csi_data_lanes),
	PROPERTY_ENTRY_REF_ARRAY("remote-endpoint", tr10rs1_isp_port0_ref),
	{ }
};

static const struct property_entry tr10rs1_isp_port1_ep_props[] = {
	PROPERTY_ENTRY_U32_ARRAY("data-lanes", tr10rs1_csi_data_lanes),
	PROPERTY_ENTRY_REF_ARRAY("remote-endpoint", tr10rs1_isp_port1_ref),
	{ }
};

static const struct property_entry tr10rs1_ov2680_props[] = {
	PROPERTY_ENTRY_U32("clock-frequency", 19200000),
	PROPERTY_ENTRY_U32("rotation", 0),
	PROPERTY_ENTRY_U32("orientation", V4L2_FWNODE_ORIENTATION_BACK),
	{ }
};

static const struct property_entry tr10rs1_ov2680_ep_props[] = {
	PROPERTY_ENTRY_U32("bus-type", V4L2_FWNODE_BUS_TYPE_CSI2_DPHY),
	PROPERTY_ENTRY_U32_ARRAY("data-lanes", tr10rs1_csi_data_lanes),
	PROPERTY_ENTRY_U64_ARRAY("link-frequencies", tr10rs1_ov2680_link_freqs),
	PROPERTY_ENTRY_REF_ARRAY("remote-endpoint", tr10rs1_ov2680_ep_ref),
	{ }
};

static const struct property_entry tr10rs1_gc0310_props[] = {
	PROPERTY_ENTRY_U32("clock-frequency", 19200000),
	PROPERTY_ENTRY_U32("rotation", 0),
	PROPERTY_ENTRY_U32("orientation", V4L2_FWNODE_ORIENTATION_FRONT),
	{ }
};

static const struct property_entry tr10rs1_gc0310_ep_props[] = {
	PROPERTY_ENTRY_U32("bus-type", V4L2_FWNODE_BUS_TYPE_CSI2_DPHY),
	PROPERTY_ENTRY_U32_ARRAY("data-lanes", tr10rs1_csi_data_lanes),
	PROPERTY_ENTRY_REF_ARRAY("remote-endpoint", tr10rs1_gc0310_ep_ref),
	{ }
};

static const struct software_node tr10rs1_isp_node = {
	.name = "INT33F8-ISP",
};

static const struct software_node tr10rs1_isp_port0_node = {
	.name = "port@0",
	.parent = &tr10rs1_isp_node,
};

static const struct software_node tr10rs1_isp_port0_ep_node = {
	.name = "endpoint@0",
	.parent = &tr10rs1_isp_port0_node,
	.properties = tr10rs1_isp_port0_ep_props,
};

static const struct software_node tr10rs1_isp_port1_node = {
	.name = "port@1",
	.parent = &tr10rs1_isp_node,
};

static const struct software_node tr10rs1_isp_port1_ep_node = {
	.name = "endpoint@0",
	.parent = &tr10rs1_isp_port1_node,
	.properties = tr10rs1_isp_port1_ep_props,
};

static const struct software_node tr10rs1_ov2680_node = {
	.name = "OVTI2680-1",
	.properties = tr10rs1_ov2680_props,
};

static const struct software_node tr10rs1_ov2680_port_node = {
	.name = "port@0",
	.parent = &tr10rs1_ov2680_node,
};

static const struct software_node tr10rs1_ov2680_ep_node = {
	.name = "endpoint@0",
	.parent = &tr10rs1_ov2680_port_node,
	.properties = tr10rs1_ov2680_ep_props,
};

static const struct software_node tr10rs1_gc0310_node = {
	.name = "INT0310-0",
	.properties = tr10rs1_gc0310_props,
};

static const struct software_node tr10rs1_gc0310_port_node = {
	.name = "port@0",
	.parent = &tr10rs1_gc0310_node,
};

static const struct software_node tr10rs1_gc0310_ep_node = {
	.name = "endpoint@0",
	.parent = &tr10rs1_gc0310_port_node,
	.properties = tr10rs1_gc0310_ep_props,
};

static const struct software_node *tr10rs1_camera_swnodes[] = {
	&tr10rs1_isp_node,
	&tr10rs1_isp_port0_node,
	&tr10rs1_isp_port0_ep_node,
	&tr10rs1_isp_port1_node,
	&tr10rs1_isp_port1_ep_node,
	&tr10rs1_ov2680_node,
	&tr10rs1_ov2680_port_node,
	&tr10rs1_ov2680_ep_node,
	&tr10rs1_gc0310_node,
	&tr10rs1_gc0310_port_node,
	&tr10rs1_gc0310_ep_node,
	NULL
};

static struct gpiod_lookup_table tr10rs1_ov2680_gpios = {
	.dev_id = "i2c-ov2680",
	.table = {
		GPIO_LOOKUP("INT33FC:01", 17, "reset", GPIO_ACTIVE_LOW),
		GPIO_LOOKUP("INT33FC:01", 21, "powerdown", GPIO_ACTIVE_LOW),
		{ }
	},
};

static struct gpiod_lookup_table tr10rs1_gc0310_gpios = {
	.dev_id = "i2c-gc0310",
	.table = {
		GPIO_LOOKUP("INT33FC:01", 16, "reset", GPIO_ACTIVE_LOW),
		GPIO_LOOKUP("INT33FC:01", 22, "powerdown", GPIO_ACTIVE_HIGH),
		{ }
	},
};

static struct gpiod_lookup_table * const tr10rs1_gpios[] = {
	&tr10rs1_ov2680_gpios,
	&tr10rs1_gc0310_gpios,
	NULL
};

/* Writable __initdata so tr10rs1_init() can populate .fwnode after registering swnodes */
static struct x86_i2c_client_info tr10rs1_i2c_clients[] __initdata = {
	{
		/* Rear camera: OmniVision OV2680 (2.0 MP, CSI port 1, 1 lane) on ACPI I2C2 (i2c-1 in 6.6, datasheet 0x36/0x10) */
		.board_info = {
			.type = "ov2680",
			.addr = 0x36,
			.dev_name = "ov2680",
		},
		.adapter_path = "\\_SB_.I2C2",
	}, {
		/* Front camera: GalaxyCore GC0310 (0.3 MP, CSI port 0, 1 lane) on ACPI I2C2 (i2c-1 in 6.6) */
		.board_info = {
			.type = "gc0310",
			.addr = 0x21,
			.dev_name = "gc0310",
		},
		.adapter_path = "\\_SB_.I2C2",
	},
};

static void __init tr10rs1_setup_pmc_clk(const char *clk_name, const char *dev_id)
{
	struct clk *clk;
	int ret;

	clk = clk_get(NULL, clk_name);
	if (IS_ERR(clk)) {
		pr_warn("TR10RS1: failed to get %s (%ld)\n", clk_name, PTR_ERR(clk));
		return;
	}

	/* Disable first if firmware enabled it at boot so rate can be changed to 19.2 MHz */
	ret = clk_prepare_enable(clk);
	if (!ret)
		clk_disable_unprepare(clk);
	ret = clk_set_rate(clk, 19200000);
	if (ret)
		pr_warn("TR10RS1: failed to set %s to 19.2 MHz (%d)\n", clk_name, ret);
	else
		pr_info("TR10RS1: %s rate=%lu Hz -> %s\n", clk_name, clk_get_rate(clk), dev_id);
	clk_put(clk);

	ret = clk_add_alias("xvclk", dev_id, clk_name, NULL);
	if (ret)
		pr_warn("TR10RS1: clk_add_alias(%s -> %s) failed (%d)\n", dev_id, clk_name, ret);
}

static int __init tr10rs1_init(void)
{
	struct fwnode_handle *isp_fwnode, *ov_fwnode, *gc_fwnode;
	struct pci_dev *isp_pdev;
	unsigned long long p28_sta = 0, p18_sta = 0;
	acpi_status status;
	int ret;

	/* Enable AXP288 camera power rails via BIOS ACPI PowerResources (ALDO1 2.8V + ELDO2 1.8V) */
	status = acpi_evaluate_object(NULL, "\\_SB_.P28P._ON", NULL, NULL);
	if (ACPI_FAILURE(status))
		pr_warn("TR10RS1: \\_SB_.P28P._ON failed (%s)\n", acpi_format_exception(status));
	status = acpi_evaluate_object(NULL, "\\_SB_.P18P._ON", NULL, NULL);
	if (ACPI_FAILURE(status))
		pr_warn("TR10RS1: \\_SB_.P18P._ON failed (%s)\n", acpi_format_exception(status));
	acpi_evaluate_integer(NULL, "\\_SB_.P28P._STA", NULL, &p28_sta);
	acpi_evaluate_integer(NULL, "\\_SB_.P18P._STA", NULL, &p18_sta);
	pr_info("TR10RS1: camera rails P28P=%llu P18P=%llu\n", p28_sta, p18_sta);

	/* Configure Bay Trail PMC camera clocks (CLK0=rear OV2680, CLK1=front GC0310) to 19.2 MHz */
	tr10rs1_setup_pmc_clk("pmc_plt_clk_0", "i2c-ov2680");
	tr10rs1_setup_pmc_clk("pmc_plt_clk_1", "i2c-gc0310");

	ret = software_node_register_node_group(tr10rs1_camera_swnodes);
	if (ret) {
		pr_err("TR10RS1: software_node_register_node_group failed (%d)\n", ret);
		return ret;
	}

	isp_fwnode = software_node_fwnode(&tr10rs1_isp_node);
	ov_fwnode = software_node_fwnode(&tr10rs1_ov2680_node);
	gc_fwnode = software_node_fwnode(&tr10rs1_gc0310_node);
	if (!isp_fwnode || !ov_fwnode || !gc_fwnode) {
		software_node_unregister_node_group(tr10rs1_camera_swnodes);
		return -ENODEV;
	}

	isp_pdev = pci_get_device(PCI_VENDOR_ID_INTEL, 0x0f38, NULL);
	if (isp_pdev) {
		if (!dev_fwnode(&isp_pdev->dev))
			device_set_node(&isp_pdev->dev, isp_fwnode);
		else
			set_secondary_fwnode(&isp_pdev->dev, isp_fwnode);
		pci_dev_put(isp_pdev);
	} else {
		pr_warn("TR10RS1: AtomISP PCI device 8086:0f38 not found\n");
	}

	tr10rs1_i2c_clients[0].board_info.fwnode = ov_fwnode;
	tr10rs1_i2c_clients[1].board_info.fwnode = gc_fwnode;

	pr_info("TR10RS1: registered AtomISP2400 fwnode graph (ov2680@0x36 port1, gc0310@0x21 port0)\n");
	return 0;
}

static void tr10rs1_exit(void)
{
	software_node_unregister_node_group(tr10rs1_camera_swnodes);
}

const struct x86_dev_info canaima_tr10rs1_info __initconst = {
	.i2c_client_info = tr10rs1_i2c_clients,
	.i2c_client_count = ARRAY_SIZE(tr10rs1_i2c_clients),
	.gpiod_lookup_tables = tr10rs1_gpios,
	.init = tr10rs1_init,
	.exit = tr10rs1_exit,
};
