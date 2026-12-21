// SPDX-License-Identifier: GPL-2.0
/* ASUS ROG Ally (RC71L) USB-C power fixes:
 * 1. fill in the UCSI version the BIOS leaves at zero (once, at load);
 * 2. report AC0 online when the EC sees USB-C power and the
 * battery is not draining. */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt
#include <linux/module.h>
#include <linux/acpi.h>
#include <linux/dmi.h>
#include <linux/io.h>
#include <linux/platform_device.h>
#include <linux/kprobes.h>
#include <linux/power_supply.h>
#include <linux/workqueue.h>
#include <linux/timekeeping.h>
#include <linux/platform_data/x86/asus-wmi.h>

#define PERIOD_S 3
#define N 20			/* 60 s window */
#define DRAIN_UWH 48000		/* about 3 W over the window */
#define RISE_UWH 16000

static struct power_supply *ac, *bat;
static bool force_on, rising;
static int hist[N], count;
static bool drained;
static u32 last_pd;
static time64_t last_t;

struct pdata { union power_supply_propval *val; };

static int ac_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct power_supply *psy = (void *)regs_get_kernel_argument(regs, 0);

	if (psy != ac || (int)regs_get_kernel_argument(regs, 1) != POWER_SUPPLY_PROP_ONLINE)
		return 1;
	((struct pdata *)ri->data)->val = (void *)regs_get_kernel_argument(regs, 2);
	return 0;
}
static int ac_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	if (!(int)regs_return_value(regs) && READ_ONCE(force_on))
		((struct pdata *)ri->data)->val->intval = 1;
	return 0;
}
static int bat_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct power_supply *psy = (void *)regs_get_kernel_argument(regs, 0);

	if (psy != bat || (int)regs_get_kernel_argument(regs, 1) != POWER_SUPPLY_PROP_STATUS)
		return 1;
	((struct pdata *)ri->data)->val = (void *)regs_get_kernel_argument(regs, 2);
	return 0;
}
static int bat_ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	union power_supply_propval *v = ((struct pdata *)ri->data)->val;

	if (!(int)regs_return_value(regs) && READ_ONCE(force_on) &&
	    (v->intval == POWER_SUPPLY_STATUS_DISCHARGING ||
	     v->intval == POWER_SUPPLY_STATUS_NOT_CHARGING))
		v->intval = READ_ONCE(rising) ? POWER_SUPPLY_STATUS_CHARGING
					      : POWER_SUPPLY_STATUS_NOT_CHARGING;
	return 0;
}

static struct kretprobe kp_ac = {
	.kp.symbol_name = "get_ac_property", .entry_handler = ac_entry,
	.handler = ac_ret, .data_size = sizeof(struct pdata), .maxactive = 64,
};
static struct kretprobe kp_bat = {
	.kp.symbol_name = "acpi_battery_get_property", .entry_handler = bat_entry,
	.handler = bat_ret, .data_size = sizeof(struct pdata), .maxactive = 64,
};

static void poll(struct work_struct *w);
static DECLARE_DELAYED_WORK(work, poll);

static void poll(struct work_struct *w)
{
	union power_supply_propval e = {};
	time64_t now = ktime_get_boottime_seconds();
	bool on = false, up = false;
	u32 pd = 0;
	int delta = 0;

	if (asus_wmi_get_devstate_dsts(ASUS_WMI_DEVID_CHARGE_MODE, &pd))
		pd = 0;
	pd &= 0xffff;
	/* new connection, or we slept: old samples mean nothing */
	if (!!pd != !!last_pd || now - last_t > 4 * PERIOD_S) {
		count = 0;
		drained = false;
	}
	last_pd = pd;
	last_t = now;

	if (pd && !power_supply_get_property(bat, POWER_SUPPLY_PROP_ENERGY_NOW, &e)) {
		if (count == N) {
			memmove(hist, hist + 1, sizeof(hist[0]) * (N - 1));
			count--;
		}
		hist[count++] = e.intval;
		delta = e.intval - hist[0];
		if (!drained && delta <= -DRAIN_UWH) {
			drained = true;
			hist[0] = e.intval;
			count = 1;
			delta = 0;
		} else if (drained && delta >= RISE_UWH) {
			drained = false;
		}
		on = !drained;
		up = delta >= RISE_UWH;
	}
	if (on != force_on || up != rising) {
		pr_info("usb-c status %u, battery change %d uWh: ac=%d charging=%d\n",
			pd, delta, on, up);
		WRITE_ONCE(rising, up);
		WRITE_ONCE(force_on, on);
		power_supply_changed(ac);
		power_supply_changed(bat);
	}
	queue_delayed_work(system_freezable_wq, &work, PERIOD_S * HZ);
}

static void __init fill_ucsi_version(void)
{
	unsigned long long mailbox;
	struct resource *res;
	struct device *dev;
	u16 *version;

	dev = bus_find_device_by_name(&platform_bus_type, NULL, "USBC000:00");
	if (!dev)
		return;
	res = platform_get_resource(to_platform_device(dev), IORESOURCE_MEM, 0);
	if (!res || resource_size(res) < 0x30 ||
	    ACPI_FAILURE(acpi_evaluate_integer(NULL, "\\M320", NULL, &mailbox)) ||
	    mailbox != res->start) {
		pr_err("UCSI mailbox address not as expected, version left alone\n");
		goto out;
	}
	version = memremap(res->start, 0x30, MEMREMAP_WB);
	if (!version)
		goto out;
	if (!READ_ONCE(*version)) {
		WRITE_ONCE(*version, 0x0100);
		pr_info("UCSI version was missing, set to 1.0\n");
	}
	memunmap(version);
out:
	put_device(dev);
}

static int __init acfix_init(void)
{
	int ret;

	if (!dmi_match(DMI_BOARD_NAME, "RC71L"))
		return -ENODEV;
	fill_ucsi_version();
	ac = power_supply_get_by_name("AC0");
	bat = power_supply_get_by_name("BAT0");
	if (!ac || !bat) {
		ret = -ENODEV;
		goto put;
	}
	ret = register_kretprobe(&kp_ac);
	if (ret)
		goto put;
	ret = register_kretprobe(&kp_bat);
	if (ret) {
		unregister_kretprobe(&kp_ac);
		goto put;
	}
	last_t = ktime_get_boottime_seconds();
	queue_delayed_work(system_freezable_wq, &work, 0);
	pr_info("loaded\n");
	return 0;
put:
	if (bat)
		power_supply_put(bat);
	if (ac)
		power_supply_put(ac);
	return ret;
}
static void __exit acfix_exit(void)
{
	cancel_delayed_work_sync(&work);
	WRITE_ONCE(force_on, false);
	unregister_kretprobe(&kp_bat);
	unregister_kretprobe(&kp_ac);
	power_supply_changed(bat);
	power_supply_changed(ac);
	power_supply_put(bat);
	power_supply_put(ac);
	pr_info("unloaded, missed %d/%d\n", kp_ac.nmissed, kp_bat.nmissed);
}
module_init(acfix_init);
module_exit(acfix_exit);
MODULE_IMPORT_NS("ASUS_WMI");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ROG Ally RC71L UCSI version and AC status correction");
