/*
 * K4 ABI probe: never loaded. Built out of tree against two configured kernel
 * trees with full DWARF (-g -fno-eliminate-unused-debug-types) so that
 * tools/abi_diff.py can compare the size and every member offset of every
 * struct/union the headers below define. Covers what the stock vendor modules
 * touch: mm, sched, fs, net/cfg80211, device model, platform/i2c/spi, fb,
 * mmc, ALSA/ASoC, input, power_supply, regulator, regmap, clk, dmaengine,
 * leds/backlight, switch, usb gadget, cpufreq, slab.
 */
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/mm.h>
#include <linux/mm_types.h>
#include <linux/mmzone.h>
#include <linux/swap.h>
#include <linux/sched.h>
#include <linux/cred.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/highmem.h>
#include <linux/pagemap.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/kthread.h>
#include <linux/hrtimer.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/miscdevice.h>
#include <linux/cdev.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/spi/spi.h>
#include <linux/fb.h>
#include <linux/mmc/host.h>
#include <linux/mmc/card.h>
#include <linux/mmc/sdio_func.h>
#include <linux/input.h>
#include <linux/power_supply.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/consumer.h>
#include <linux/regmap.h>
#include <linux/mfd/core.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/dmaengine.h>
#include <linux/dma-mapping.h>
#include <linux/leds.h>
#include <linux/backlight.h>
#include <linux/switch.h>
#include <linux/pwm.h>
#include <linux/rfkill.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/etherdevice.h>
#include <linux/wireless.h>
#include <net/cfg80211.h>
#include <net/sock.h>
#include <linux/usb/gadget.h>
#include <linux/usb/composite.h>
#include <linux/cpufreq.h>
#include <linux/suspend.h>
#include <linux/pm_runtime.h>
#include <linux/pm_wakeup.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/debugfs.h>
#include <linux/sysfs.h>
#include <linux/firmware.h>
#include <linux/uaccess.h>
#include <linux/vmstat.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include <sound/soc-dapm.h>
#include <sound/control.h>
#include <sound/dmaengine_pcm.h>

/* enum values that inline code bakes into modules */
int k4_enum_values[] = {
	NR_VM_EVENT_ITEMS, NR_VM_ZONE_STAT_ITEMS, NR_LRU_LISTS, MAX_NR_ZONES,
	__NR_PAGEFLAGS, MIGRATE_TYPES, NR_MM_COUNTERS, POWER_SUPPLY_PROP_MODEL_NAME,
	PGFAULT, PSWPIN, PSWPOUT, ALLOCSTALL, PGROTATED,
	sizeof(struct page), sizeof(struct task_struct), sizeof(struct mm_struct),
	sizeof(struct net_device), sizeof(struct sk_buff), sizeof(struct device),
};

MODULE_LICENSE("GPL");
