// SPDX-License-Identifier: GPL-2.0-only
/*
 * omen_rgb_kbd.c - 4-zone RGB keyboard backlight driver for HP OMEN 16-c0xxx
 *
 * Verified against HPQOEM 8902 BIOS F.27 DSDT:
 *   - WMI BIOS GUID: 5FB7F034-2C63-45E9-BE91-3D44E2C707E4 (WMAA -> HWMC)
 *   - Input signature: 0x55434553 ("SECU")
 *   - Command 0x00020009 (HPWMI_FOURZONE):
 *       0x01 (LM01): query support (buf[0] bit 0 = EC0.KBT0 == 2, bits 1.. = 0x03)
 *       0x02 (LM02): get 4-zone RGB colors (128-byte buf, bytes 0x19..0x24)
 *       0x03 (LM03): set 4-zone RGB colors (128-byte buf, bytes 0x19..0x24 -> LRGB/BRGB, LCMC=1)
 *       0x04 (LM04): get backlight brightness (buf[0] = EC0.LBRT)
 *       0x05 (LM05): set backlight brightness (in[0] -> EC0.LBRT, LCMC=1)
 *   - Command 0x00020008, type 0x2B (GM2B): returns 0x02 if EC0.KBT0 == 0x02
 *
 * Coexists with upstream hp_wmi by invoking wmi_evaluate_method() directly
 * without registering a conflicting wmi_driver, preserving platform_profile
 * and hotkey support.
 */

#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/led-class-multicolor.h>
#include <linux/leds.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/wmi.h>

#define HPWMI_BIOS_GUID        "5FB7F034-2C63-45E9-BE91-3D44E2C707E4"
#define HPWMI_SEC_SIGNATURE    0x55434553U /* "SECU" */
#define HPWMI_PASS_SIGNATURE   0x53534150U /* "PASS" */

#define HPWMI_GM_CMD           0x00020008U
#define HPWMI_GM_KBD_TYPE      0x2BU

#define HPWMI_FOURZONE_CMD     0x00020009U
#define HPWMI_FZ_INFO          0x01U
#define HPWMI_FZ_GET_COLORS    0x02U
#define HPWMI_FZ_SET_COLORS    0x03U
#define HPWMI_FZ_GET_BRIGHT    0x04U
#define HPWMI_FZ_SET_BRIGHT    0x05U

#define OMEN_RGB_ZONES         4
#define OMEN_RGB_OFFSET        0x19
#define OMEN_RGB_DATA_LEN      (OMEN_RGB_ZONES * 3)
#define OMEN_WMI_BUF_LEN       128
#define OMEN_MAX_BRIGHTNESS    100

static bool force;
module_param(force, bool, 0444);
MODULE_PARM_DESC(force, "Load even if DMI or KBT0 probe does not match");

struct bios_args {
	u32 signature;
	u32 command;
	u32 commandtype;
	u32 datasize;
	u8  data[OMEN_WMI_BUF_LEN];
} __packed;

struct bios_return {
	u32 sigpass;
	u32 return_code;
	u8  data[];
} __packed;

struct omen_rgb_zone {
	struct led_classdev_mc mcled;
	struct mc_subled subleds[3];
	unsigned int index;
};

struct omen_rgb_priv {
	struct platform_device *pdev;
	struct mutex lock;
	struct led_classdev kbd_bl;
	struct omen_rgb_zone zones[OMEN_RGB_ZONES];
	u8 color_buf[OMEN_RGB_DATA_LEN];
	u8 kbd_info[4];
	u8 gm_kbd_type;
};

static struct omen_rgb_priv *omen_rgb;

static const struct dmi_system_id omen_rgb_dmi_table[] __initconst = {
	{
		.ident = "HP OMEN 16-c0xxx (board 8902)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "HP"),
			DMI_MATCH(DMI_BOARD_NAME, "8902"),
		},
	},
	{
		.ident = "HP OMEN by HP Laptop 16-c0xxx",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "HP"),
			DMI_MATCH(DMI_PRODUCT_NAME, "OMEN by HP Laptop 16-c0"),
		},
	},
	{
		.ident = "HP OMEN Laptop (generic)",
		.matches = {
			DMI_MATCH(DMI_SYS_VENDOR, "HP"),
			DMI_MATCH(DMI_PRODUCT_NAME, "OMEN"),
		},
	},
	{ }
};
MODULE_DEVICE_TABLE(dmi, omen_rgb_dmi_table);

static int omen_wmi_query(u32 command, u32 commandtype,
			  const void *in_buf, u32 insize,
			  void *out_buf, u32 outsize)
{
	struct bios_args *args;
	struct acpi_buffer input;
	struct acpi_buffer output = { ACPI_ALLOCATE_BUFFER, NULL };
	union acpi_object *obj;
	struct bios_return *ret_hdr;
	u32 method_id;
	acpi_status status;
	int err = 0;

	if (insize > OMEN_WMI_BUF_LEN || outsize > OMEN_WMI_BUF_LEN)
		return -EINVAL;

	if (outsize == 0)
		method_id = 1;
	else if (outsize <= 4)
		method_id = 2;
	else
		method_id = 3;

	args = kzalloc(sizeof(*args), GFP_KERNEL);
	if (!args)
		return -ENOMEM;

	args->signature = HPWMI_SEC_SIGNATURE;
	args->command = command;
	args->commandtype = commandtype;
	args->datasize = insize;
	if (in_buf && insize > 0)
		memcpy(args->data, in_buf, insize);

	/*
	 * HWMC indexes Arg1 up to 0x10 + datasize (or 0x10..0x8F when >= 0x80),
	 * so always passing sizeof(*args) guarantees safe ACPI bounds.
	 */
	input.length = sizeof(*args);
	input.pointer = args;

	status = wmi_evaluate_method(HPWMI_BIOS_GUID, 0, method_id,
				     &input, &output);
	if (ACPI_FAILURE(status)) {
		pr_err("WMI cmd 0x%x type 0x%x failed: %s\n",
		       command, commandtype, acpi_format_exception(status));
		err = -EIO;
		goto out_free;
	}

	obj = output.pointer;
	if (!obj || obj->type != ACPI_TYPE_BUFFER ||
	    obj->buffer.length < sizeof(*ret_hdr)) {
		err = -EPROTO;
		goto out_free;
	}

	ret_hdr = (struct bios_return *)obj->buffer.pointer;
	if (ret_hdr->return_code != 0) {
		pr_debug("WMI cmd 0x%x type 0x%x returned BIOS err 0x%x\n",
			 command, commandtype, ret_hdr->return_code);
		err = -EIO;
		goto out_free;
	}

	if (out_buf && outsize > 0) {
		if (obj->buffer.length < sizeof(*ret_hdr) + outsize) {
			err = -EPROTO;
			goto out_free;
		}
		memcpy(out_buf, ret_hdr->data, outsize);
	}

out_free:
	kfree(obj);
	kfree(args);
	return err;
}

static int omen_rgb_read_colors_locked(struct omen_rgb_priv *priv)
{
	u8 buf[OMEN_WMI_BUF_LEN];
	int ret;

	memset(buf, 0, sizeof(buf));
	ret = omen_wmi_query(HPWMI_FOURZONE_CMD, HPWMI_FZ_GET_COLORS,
			     NULL, 0, buf, sizeof(buf));
	if (ret)
		return ret;

	memcpy(priv->color_buf, &buf[OMEN_RGB_OFFSET], OMEN_RGB_DATA_LEN);
	return 0;
}

static int omen_rgb_write_colors_locked(struct omen_rgb_priv *priv)
{
	u8 in[OMEN_WMI_BUF_LEN];
	u8 out[4] = { 0 };

	memset(in, 0, sizeof(in));
	in[0] = 0x03;
	memcpy(&in[OMEN_RGB_OFFSET], priv->color_buf, OMEN_RGB_DATA_LEN);

	return omen_wmi_query(HPWMI_FOURZONE_CMD, HPWMI_FZ_SET_COLORS,
			      in, sizeof(in), out, sizeof(out));
}

static int omen_rgb_read_brightness_locked(u8 *raw_out)
{
	u8 out[4] = { 0 };
	int ret;

	ret = omen_wmi_query(HPWMI_FOURZONE_CMD, HPWMI_FZ_GET_BRIGHT,
			     NULL, 0, out, sizeof(out));
	if (ret)
		return ret;

	*raw_out = out[0];
	return 0;
}

static int omen_rgb_write_brightness_locked(u8 raw)
{
	u8 in[4] = { raw, 0, 0, 0 };
	u8 out[4] = { 0 };

	return omen_wmi_query(HPWMI_FOURZONE_CMD, HPWMI_FZ_SET_BRIGHT,
			      in, sizeof(in), out, sizeof(out));
}

static unsigned int omen_decode_brightness(u8 raw)
{
	/*
	 * Bit 7 (0x80) is the EC backlight enable flag (e.g. 0xe4 = on at 100%,
	 * 0x64 = off). When bit 7 is clear the backlight is physically off.
	 */
	if (!(raw & 0x80))
		return 0;

	return min_t(unsigned int, raw & 0x7F, OMEN_MAX_BRIGHTNESS);
}

static enum led_brightness omen_kbd_bl_get(struct led_classdev *cdev)
{
	struct omen_rgb_priv *priv = container_of(cdev, struct omen_rgb_priv, kbd_bl);
	u8 raw = 0;
	int ret;

	mutex_lock(&priv->lock);
	ret = omen_rgb_read_brightness_locked(&raw);
	mutex_unlock(&priv->lock);
	if (ret)
		return 0;

	return omen_decode_brightness(raw);
}

static int omen_kbd_bl_set(struct led_classdev *cdev, enum led_brightness value)
{
	struct omen_rgb_priv *priv = container_of(cdev, struct omen_rgb_priv, kbd_bl);
	unsigned int level = min_t(unsigned int, value, OMEN_MAX_BRIGHTNESS);
	u8 raw = level ? (0x80 | level) : 0x00;
	int ret;

	mutex_lock(&priv->lock);
	ret = omen_rgb_write_brightness_locked(raw);
	mutex_unlock(&priv->lock);
	return ret;
}

static void omen_sync_zone_subleds(struct omen_rgb_priv *priv, unsigned int idx)
{
	struct omen_rgb_zone *z = &priv->zones[idx];
	const u8 *rgb = &priv->color_buf[idx * 3];

	z->subleds[0].intensity = rgb[0];
	z->subleds[1].intensity = rgb[1];
	z->subleds[2].intensity = rgb[2];
}

static int omen_zone_led_set(struct led_classdev *cdev, enum led_brightness brightness)
{
	struct led_classdev_mc *mcled = lcdev_to_mccdev(cdev);
	struct omen_rgb_zone *z = container_of(mcled, struct omen_rgb_zone, mcled);
	struct omen_rgb_priv *priv = container_of(z, struct omen_rgb_priv, zones[z->index]);
	u8 *rgb;
	int ret;

	mutex_lock(&priv->lock);
	led_mc_calc_color_components(mcled, brightness);
	rgb = &priv->color_buf[z->index * 3];
	rgb[0] = z->subleds[0].brightness;
	rgb[1] = z->subleds[1].brightness;
	rgb[2] = z->subleds[2].brightness;
	ret = omen_rgb_write_colors_locked(priv);
	mutex_unlock(&priv->lock);

	return ret;
}

static ssize_t brightness_raw_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct omen_rgb_priv *priv = dev_get_drvdata(dev);
	u8 raw = 0;
	int ret;

	mutex_lock(&priv->lock);
	ret = omen_rgb_read_brightness_locked(&raw);
	mutex_unlock(&priv->lock);
	if (ret)
		return ret;

	return sysfs_emit(buf, "0x%02x (%u)\n", raw, raw);
}

static ssize_t brightness_raw_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct omen_rgb_priv *priv = dev_get_drvdata(dev);
	u8 raw;
	int ret;

	ret = kstrtou8(buf, 0, &raw);
	if (ret)
		return ret;

	mutex_lock(&priv->lock);
	ret = omen_rgb_write_brightness_locked(raw);
	mutex_unlock(&priv->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(brightness_raw);

static ssize_t kbd_info_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct omen_rgb_priv *priv = dev_get_drvdata(dev);

	return sysfs_emit(buf, "lm01=%02x %02x %02x %02x gm2b=0x%02x\n",
			  priv->kbd_info[0], priv->kbd_info[1],
			  priv->kbd_info[2], priv->kbd_info[3],
			  priv->gm_kbd_type);
}
static DEVICE_ATTR_RO(kbd_info);

static struct attribute *omen_rgb_attrs[] = {
	&dev_attr_brightness_raw.attr,
	&dev_attr_kbd_info.attr,
	NULL,
};
static const struct attribute_group omen_rgb_group = {
	.attrs = omen_rgb_attrs,
};

/*
 * Use the official LED class naming scheme for zoned keyboard backlights:
 * <devicename>:<color>:kbd_zoned_backlight-<zone_name>.
 */
static int omen_rgb_register_leds(struct omen_rgb_priv *priv)
{
	static const char *const zone_labels[OMEN_RGB_ZONES] = {
		"rgb:kbd_zoned_backlight-left",
		"rgb:kbd_zoned_backlight-middle-left",
		"rgb:kbd_zoned_backlight-middle-right",
		"rgb:kbd_zoned_backlight-right",
	};
	struct led_init_data bl_init = {
		.default_label = ":" LED_FUNCTION_KBD_BACKLIGHT,
		.devicename = "hp",
		.devname_mandatory = true,
	};
	u8 raw_bright = 0;
	int i, ret;

	mutex_lock(&priv->lock);
	ret = omen_rgb_read_colors_locked(priv);
	if (ret) {
		mutex_unlock(&priv->lock);
		return ret;
	}
	ret = omen_rgb_read_brightness_locked(&raw_bright);
	mutex_unlock(&priv->lock);
	if (ret)
		raw_bright = OMEN_MAX_BRIGHTNESS;

	priv->kbd_bl.color = LED_COLOR_ID_WHITE;
	priv->kbd_bl.max_brightness = OMEN_MAX_BRIGHTNESS;
	priv->kbd_bl.brightness = omen_decode_brightness(raw_bright);
	priv->kbd_bl.brightness_get = omen_kbd_bl_get;
	priv->kbd_bl.brightness_set_blocking = omen_kbd_bl_set;

	ret = devm_led_classdev_register_ext(&priv->pdev->dev, &priv->kbd_bl,
					     &bl_init);
	if (ret)
		return ret;

	for (i = 0; i < OMEN_RGB_ZONES; i++) {
		struct omen_rgb_zone *z = &priv->zones[i];
		struct led_init_data zone_init = {
			.default_label = zone_labels[i],
			.devicename = "hp",
			.devname_mandatory = true,
		};

		z->index = i;
		z->subleds[0].color_index = LED_COLOR_ID_RED;
		z->subleds[0].channel = 0;
		z->subleds[1].color_index = LED_COLOR_ID_GREEN;
		z->subleds[1].channel = 1;
		z->subleds[2].color_index = LED_COLOR_ID_BLUE;
		z->subleds[2].channel = 2;

		omen_sync_zone_subleds(priv, i);

		z->mcled.num_colors = 3;
		z->mcled.subled_info = z->subleds;
		z->mcled.led_cdev.color = LED_COLOR_ID_RGB;
		z->mcled.led_cdev.max_brightness = 255;
		z->mcled.led_cdev.brightness = 255;
		z->mcled.led_cdev.brightness_set_blocking = omen_zone_led_set;

		ret = devm_led_classdev_multicolor_register_ext(&priv->pdev->dev,
								&z->mcled,
								&zone_init);
		if (ret)
			return ret;
	}

	return 0;
}

static int __init omen_rgb_kbd_init(void)
{
	struct platform_device *pdev;
	struct omen_rgb_priv *priv;
	u8 info[4] = { 0 };
	u8 gm_type[4] = { 0 };
	int ret;

	if (acpi_disabled)
		return -ENODEV;

	if (!force && !dmi_check_system(omen_rgb_dmi_table)) {
		pr_info("Unsupported hardware (use force=1 to override DMI check)\n");
		return -ENODEV;
	}

	if (!wmi_has_guid(HPWMI_BIOS_GUID)) {
		pr_err("HP WMI BIOS GUID %s not present\n", HPWMI_BIOS_GUID);
		return -ENODEV;
	}

	ret = omen_wmi_query(HPWMI_FOURZONE_CMD, HPWMI_FZ_INFO,
			     NULL, 0, info, sizeof(info));
	if (ret) {
		pr_err("Failed to query HP 4-zone keyboard info: %d\n", ret);
		return ret;
	}

	omen_wmi_query(HPWMI_GM_CMD, HPWMI_GM_KBD_TYPE,
		       NULL, 0, gm_type, sizeof(gm_type));

	if (!force && !(info[0] & 0x01) && gm_type[0] != 0x02) {
		pr_info("No RGB keyboard reported by BIOS (lm01=0x%02x, gm2b=0x%02x; use force=1 to override)\n",
			info[0], gm_type[0]);
		return -ENODEV;
	}

	pdev = platform_device_register_simple("omen_rgb_kbd", -1, NULL, 0);
	if (IS_ERR(pdev))
		return PTR_ERR(pdev);

	priv = devm_kzalloc(&pdev->dev, sizeof(*priv), GFP_KERNEL);
	if (!priv) {
		ret = -ENOMEM;
		goto err_unreg;
	}

	priv->pdev = pdev;
	mutex_init(&priv->lock);
	memcpy(priv->kbd_info, info, sizeof(info));
	priv->gm_kbd_type = gm_type[0];
	platform_set_drvdata(pdev, priv);

	ret = devm_device_add_group(&pdev->dev, &omen_rgb_group);
	if (ret)
		goto err_unreg;

	ret = omen_rgb_register_leds(priv);
	if (ret)
		goto err_unreg;

	omen_rgb = priv;
	pr_info("Loaded 4-zone RGB keyboard driver (lm01=0x%02x, gm2b=0x%02x)\n",
		info[0], gm_type[0]);
	return 0;

err_unreg:
	platform_device_unregister(pdev);
	return ret;
}

static void __exit omen_rgb_kbd_exit(void)
{
	if (omen_rgb && omen_rgb->pdev) {
		platform_device_unregister(omen_rgb->pdev);
		omen_rgb = NULL;
	}
	pr_info("Unloaded\n");
}

module_init(omen_rgb_kbd_init);
module_exit(omen_rgb_kbd_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Alvaro");
MODULE_DESCRIPTION("HP OMEN 16-c0xxx 4-zone RGB keyboard backlight driver");
MODULE_VERSION("0.1.0");
