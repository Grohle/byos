// SPDX-License-Identifier: GPL-2.0
/*
 * byos_ramboot: start another kernel image from RAM on the HiBy X1600 players.
 *
 * The vendor kernel (Linux 4.4.94+) has no kexec and its boot loader cannot be told to try a
 * kernel once. This module loads a uImage from a file, checks it, and jumps to it the way the
 * boot loader does. Nothing is written to flash: after any failure (hang, reset, power cycle)
 * the player starts the kernel in flash again.
 *
 *   insmod byos_ramboot.ko image=/path/xImage            dry run: load, check, report, free
 *   insmod byos_ramboot.ko image=/path/xImage go=1       start it (never returns)
 *
 * Parameters:
 *   image=PATH     U-Boot legacy uImage (Linux, MIPS, kernel, not compressed by U-Boot)
 *   go=1           start the image; without it the module only reports
 *   cmdline="..."  kernel command line (default: the running kernel's own)
 *   load=ADDR      load and entry address the image must have (default 0x80f00000)
 *   wdt=SECONDS    arm the SoC watchdog before jumping, so a kernel that hangs is reset into
 *                  the one in flash (default 120; 0 leaves the watchdog alone)
 *   quiesce=N      0 nothing, 1 device_shutdown() (default), 2 kernel_restart_prepare()
 *   sfc=N          1 (default) leaves the flash controller idle with its interrupts masked
 *                  and cleared, as a boot loader does; 0 does not touch it
 *   notifiers=1    list the reboot notifiers in the report
 *   l2=N           second-level cache flush: -1 as the CPU reports (default), 0 never,
 *                  1 always call blast_scache32 (tests the call where there is no L2)
 */
#define pr_fmt(fmt) "byos_ramboot: " fmt

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/string.h>
#include <linux/kallsyms.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/irqflags.h>
#include <linux/notifier.h>
#include <linux/io.h>
#include <asm/addrspace.h>
#include <asm/cacheflush.h>
#include <asm/mipsregs.h>
#include "ramboot.h"

static char *image;
module_param(image, charp, 0);
static char *cmdline;
module_param(cmdline, charp, 0);
static int go;
module_param(go, int, 0);
static unsigned long load = 0x80f00000UL;
module_param(load, ulong, 0);
static unsigned int wdt = 120;
module_param(wdt, uint, 0);
static int quiesce = 1;
module_param(quiesce, int, 0);
static int sfc = 1;
module_param(sfc, int, 0);
static int notifiers;
module_param(notifiers, int, 0);
static int l2 = -1;
module_param(l2, int, 0);

#define IH_MAGIC	0x27051956
#define IH_SIZE		64
#define IMG_MIN		(1u << 20)
#define IMG_MAX		((5u << 20) - IH_SIZE)	/* the players' kernel partition */
#define CTRL_GAP	(1u << 20)	/* the image's own BSS, heap and stack sit after it */
#define CMDLINE_MAX	2048
#define NCTRL		4		/* code, parameters, stack, fake thread_info */

static unsigned long *table;		/* source page addresses */
static unsigned int table_order;
static unsigned int npages, nloaded, nrejected;
static unsigned long rejected;		/* pages we may not use, chained by their first word */
static unsigned long ctrl[NCTRL];
static unsigned long dst_pa, dst_end_pa;

static u32 crc_tab[256];

static void crc_init(void)
{
	u32 i, j, c;

	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
		crc_tab[i] = c;
	}
}

static u32 crc_update(u32 c, const u8 *p, size_t n)
{
	while (n--)
		c = crc_tab[(c ^ *p++) & 0xff] ^ (c >> 8);
	return c;
}

static u32 be32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

/* A page the copy will not overwrite. Control pages must also outlive the image's start. */
static unsigned long bykx_page(bool control)
{
	unsigned long v, pa;
	unsigned int tries = 0;

	for (;;) {
		v = __get_free_page(GFP_KERNEL | __GFP_NORETRY | __GFP_NOWARN);
		if (!v)
			return 0;
		pa = CPHYSADDR(v);
		if (KSEGX(v) == CKSEG0 &&
		    (control ? pa >= dst_end_pa + CTRL_GAP
			     : (pa + PAGE_SIZE <= dst_pa || pa >= dst_end_pa)))
			return v;
		*(unsigned long *)v = rejected;
		rejected = v;
		nrejected++;
		if (++tries > 16384)
			return 0;
	}
}

static void bykx_free(void)
{
	unsigned long v;
	unsigned int i;

	while (rejected) {
		v = rejected;
		rejected = *(unsigned long *)v;
		free_page(v);
	}
	if (table) {
		for (i = 0; i < nloaded; i++)
			free_page(table[i]);
		free_pages((unsigned long)table, table_order);
		table = NULL;
	}
	nloaded = 0;
	for (i = 0; i < NCTRL; i++) {
		if (ctrl[i])
			free_page(ctrl[i]);
		ctrl[i] = 0;
	}
}

static int bykx_table(void)
{
	unsigned long keep[8], v = 0, pa;
	unsigned int n = 0, i;

	table_order = get_order(npages * sizeof(unsigned long));
	while (n < ARRAY_SIZE(keep)) {
		v = __get_free_pages(GFP_KERNEL | __GFP_NORETRY | __GFP_NOWARN, table_order);
		if (!v)
			break;
		pa = CPHYSADDR(v);
		if (KSEGX(v) == CKSEG0 &&
		    (pa + (PAGE_SIZE << table_order) <= dst_pa || pa >= dst_end_pa))
			break;
		keep[n++] = v;
		v = 0;
	}
	for (i = 0; i < n; i++)
		free_pages(keep[i], table_order);
	if (!v)
		return -ENOMEM;
	table = (unsigned long *)v;
	return 0;
}

static int bykx_load(u32 *sum_out, u32 *entry_out)
{
	u8 hdr[IH_SIZE], tmp[IH_SIZE];
	unsigned long kend, tstart;
	struct file *f;
	u32 size, ld, ep, dcrc, crc = ~0u, sum = 0, left, chunk, w;
	unsigned int i, k;
	int err = -EIO, n;

	f = filp_open(image, O_RDONLY, 0);
	if (IS_ERR(f)) {
		pr_err("cannot open %s: %ld\n", image, PTR_ERR(f));
		return PTR_ERR(f);
	}
	n = kernel_read(f, 0, (char *)hdr, IH_SIZE);
	if (n != IH_SIZE) {
		pr_err("%s: short header (%d)\n", image, n);
		goto out;
	}
	err = -EINVAL;
	if (be32(hdr) != IH_MAGIC) {
		pr_err("%s: not a uImage\n", image);
		goto out;
	}
	memcpy(tmp, hdr, IH_SIZE);
	memset(tmp + 4, 0, 4);
	if ((crc_update(~0u, tmp, IH_SIZE) ^ ~0u) != be32(hdr + 4)) {
		pr_err("%s: bad header CRC\n", image);
		goto out;
	}
	size = be32(hdr + 12);
	ld = be32(hdr + 16);
	ep = be32(hdr + 20);
	dcrc = be32(hdr + 24);
	/* OS Linux (5), arch MIPS (5), type kernel (2), no U-Boot compression (0) */
	if (hdr[28] != 5 || hdr[29] != 5 || hdr[30] != 2 || hdr[31] != 0) {
		pr_err("%s: not a Linux/MIPS kernel image (os %u arch %u type %u comp %u)\n",
		       image, hdr[28], hdr[29], hdr[30], hdr[31]);
		goto out;
	}
	if (ld != load || ep != load || (ld & ~PAGE_MASK) || KSEGX(ld) != CKSEG0) {
		pr_err("%s: load %08x entry %08x, expected %08lx\n", image, ld, ep, load);
		goto out;
	}
	if (size < IMG_MIN || size > IMG_MAX) {
		pr_err("%s: payload of %u bytes is out of range\n", image, size);
		goto out;
	}
	npages = DIV_ROUND_UP(size, PAGE_SIZE);
	dst_pa = CPHYSADDR(ld);
	dst_end_pa = dst_pa + npages * PAGE_SIZE;

	/* the trampoline calls into this kernel after the copy: its image must stay whole */
	kend = kallsyms_lookup_name("_end");
	tstart = kallsyms_lookup_name("_text");
	if (!kend || !tstart || ld < PAGE_ALIGN(kend) ||
	    ld + npages * PAGE_SIZE + 2 * CTRL_GAP > (unsigned long)high_memory) {
		pr_err("load range %08x..%08lx does not fit (kernel %08lx..%08lx, RAM ends %p)\n",
		       ld, ld + npages * PAGE_SIZE, tstart, kend, high_memory);
		goto out;
	}

	err = bykx_table();
	if (err) {
		pr_err("no memory for the page table\n");
		goto out;
	}
	err = -EIO;
	left = size;
	for (i = 0; i < npages; i++) {
		unsigned long v = bykx_page(false);

		if (!v) {
			pr_err("no memory: %u of %u pages\n", i, npages);
			err = -ENOMEM;
			goto out;
		}
		table[i] = v;
		nloaded = i + 1;
		chunk = min_t(u32, left, PAGE_SIZE);
		n = kernel_read(f, IH_SIZE + (loff_t)i * PAGE_SIZE, (char *)v, chunk);
		if (n != chunk) {
			pr_err("%s: short read at page %u (%d)\n", image, i, n);
			goto out;
		}
		if (chunk < PAGE_SIZE)
			memset((void *)(v + chunk), 0, PAGE_SIZE - chunk);
		crc = crc_update(crc, (u8 *)v, chunk);
		for (k = 0; k < PAGE_SIZE / 4; k++) {
			w = ((u32 *)v)[k];
			sum = ((sum << 1) | (sum >> 31)) + w;
		}
		left -= chunk;
	}
	if ((crc ^ ~0u) != dcrc) {
		pr_err("%s: bad data CRC (%08x, header says %08x)\n", image, crc ^ ~0u, dcrc);
		err = -EINVAL;
		goto out;
	}
	pr_info("%s: \"%.32s\", %u bytes, load/entry %08x, CRCs ok, data crc %08x\n",
		image, hdr + 32, size, ld, dcrc);
	*sum_out = sum;
	*entry_out = ep;
	err = 0;
out:
	filp_close(f, NULL);
	return err;
}

static void bykx_wdt_clocks(void)
{
	static const char * const names[] = { "gate_tcu", "mux_wdt" };
	struct clk *c;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(names); i++) {
		c = clk_get(NULL, names[i]);
		if (IS_ERR(c))
			pr_warn("clock %s: %ld\n", names[i], PTR_ERR(c));
		else
			clk_prepare_enable(c);
	}
}

/*
 * Watchdog ticks for a time, as the SDK driver (ingenic_wdt.c) works them out: the rate of
 * "mux_wdt" divided by 1024. That clock is 32768 Hz with an RTC crystal and EXTAL / 512
 * (46875 Hz, 45.8 ticks a second) without one, which is what the R3 II has.
 */
static unsigned int bykx_wdt_ticks(unsigned int secs, unsigned long *rate_out)
{
	struct clk *c = clk_get(NULL, "mux_wdt");
	unsigned long rate = 0;
	u64 t;

	if (!IS_ERR(c)) {
		rate = clk_get_rate(c);
		clk_put(c);
	}
	if (rate_out)
		*rate_out = rate;
	if (rate < 1024 || rate > 1000000)
		rate = 46875;		/* the faster of the two: never longer than asked */
	t = (u64)rate * secs;
	t >>= 10;
	if (t < 1)
		t = 1;
	return t > 0xffff ? 0xffff : (unsigned int)t;
}

#define WDT_REG(off)	((void __iomem *)(CKSEG1ADDR(0x10002000) + (off)))

/*
 * X1600 TCU watchdog on the RTC clock / 1024, in the order of the SDK driver's set_timeout
 * (the same registers reboot the player: its restart handler is this watchdog with 0xa0
 * ticks). TDR holds two values: bits 15..0 reset the SoC ("full"), bits 31..16 only raise
 * the flag ("half", two thirds of it in the driver; its interrupt stays masked here).
 */
static void bykx_wdt_arm(unsigned int ticks)
{
	writel(0, WDT_REG(0x04));		/* TCER: stop */
	writel(BIT(24), WDT_REG(0x28));		/* flag clear */
	writel(BIT(24), WDT_REG(0x34));		/* interrupt masked */
	writel(BIT(16), WDT_REG(0x3c));		/* clock running */
	writel(((ticks * 2 / 3) << 16) | ticks, WDT_REG(0x00));
	writel(0x042a, WDT_REG(0x0c));		/* RTC, /1024, CLRZ: the count starts from 0 */
	writel(1, WDT_REG(0x04));
}

#define CPM_CLKGR	((void __iomem *)CKSEG1ADDR(0x10000020))
#define CLKGR_SFC	BIT(2)			/* set = SFC clock gated */
#define SFC_REG(off)	((void __iomem *)(CKSEG1ADDR(0x13440000) + (off)))
#define SFC_TRIG	0x64
#define SFC_SR		0x68
#define SFC_SCR		0x6c
#define SFC_INTC	0x70

/*
 * Leave the flash controller (SFC) as a boot loader does: no transfer running, its five
 * interrupt sources masked and cleared, clock on. The running kernel unmasks them only for
 * the length of a transfer, and its shutdown hook just disables its IRQ line and gates the
 * clock; with a transfer in flight (the player reads the flash all the time) the END flag is
 * left pending and unmasked. The SDK driver asks for its IRQ before it initialises what the
 * handler uses, so that one interrupt kills the next kernel 0.57 s into its start (seen on
 * the R3 II: "Unable to handle kernel paging request" in complete() from
 * ingenic_sfc_pio_irq_callback, under sfc_res_init). Called with interrupts off.
 */
static void bykx_sfc_quiet(void)
{
	writel(readl(CPM_CLKGR) & ~CLKGR_SFC, CPM_CLKGR);
	(void)readl(CPM_CLKGR);
	writel(0x1f, SFC_REG(SFC_INTC));	/* masked */
	writel(BIT(1), SFC_REG(SFC_TRIG));	/* stop */
	writel(BIT(2), SFC_REG(SFC_TRIG));	/* FIFOs flushed */
	writel(0x1f, SFC_REG(SFC_SCR));		/* cleared */
	(void)readl(SFC_REG(SFC_SR));
}

#define CLKGR_PDMA	BIT(21)	/* set = PDMA clock gated */
#define CLKGR_OTG	BIT(3)
#define PDMA_REG(off)	((void __iomem *)(CKSEG1ADDR(0x13420000) + (off)))
#define OTG_REG(off)	((void __iomem *)(CKSEG1ADDR(0x13500000) + (off)))

/*
 * No bus master of the running kernel may go on writing RAM that the next kernel owns.
 * device_shutdown() leaves out the PDMA (its driver has no shutdown hook, and the next
 * kernel's probe sets DMAE again without looking at the channels: one left armed would go
 * on with its old descriptors) and the DMA side of the USB core (its hook only masks
 * interrupts). Called with interrupts off.
 */
static void bykx_dma_quiet(void)
{
	unsigned int i;

	writel(readl(CPM_CLKGR) & ~CLKGR_PDMA, CPM_CLKGR);
	(void)readl(CPM_CLKGR);
	writel(0, PDMA_REG(0x1000));			/* DMAC: DMAE off */
	for (i = 0; i < 32; i++)
		writel(0, PDMA_REG(i * 0x20 + 0x10));	/* DCS: CTE off */
	writel(readl(PDMA_REG(0x1030)) | BIT(0), PDMA_REG(0x1030)); /* DMCS: its MCU in reset */
	(void)readl(PDMA_REG(0x1000));

	if (readl(CPM_CLKGR) & CLKGR_OTG)
		return;					/* no clock, no DMA (and no registers) */
	writel(0, OTG_REG(0x008));			/* GAHBCFG: DMA and interrupts off */
	for (i = 0; i < 1000 && !(readl(OTG_REG(0x010)) & BIT(31)); i++)
		udelay(1);				/* GRSTCTL: AHB master idle */
	writel(readl(OTG_REG(0x010)) | BIT(0), OTG_REG(0x010));	/* core soft reset */
	for (i = 0; i < 1000 && (readl(OTG_REG(0x010)) & BIT(0)); i++)
		udelay(1);
}

static void bykx_report(struct bykx_params *p, const char *cl)
{
	u32 c0 = read_c0_config(), c1 = 0, c2 = 0;
	unsigned long wrate = 0;
	unsigned int wticks = bykx_wdt_ticks(wdt, &wrate);

	if (c0 & MIPS_CONF_M) {
		c1 = read_c0_config1();
		if (c1 & MIPS_CONF_M)
			c2 = read_c0_config2();
	}
	pr_info("pages: %u for the image (%u set aside), table %p, code %08lx, params %08lx\n",
		npages, nrejected, table, ctrl[0], ctrl[1]);
	pr_info("destination %08x..%08x, checksum %08x, a0=%u a1=%08x\n",
		p->dst, p->dst + npages * (u32)PAGE_SIZE, p->sum, p->a0, p->a1);
	pr_info("command line: %s\n", cl);
	pr_info("cp0: prid %08x config %08x config1 %08x config2 %08x status %08x\n",
		read_c0_prid(), c0, c1, c2, read_c0_status());
	pr_info("cache routines: D %pS, I %pS\n", (void *)(unsigned long)p->blast_d,
		(void *)(unsigned long)p->blast_i);
	if (p->blast_s)
		pr_info("second-level cache: %pS\n", (void *)(unsigned long)p->blast_s);
	else
		pr_info("second-level cache: none (config2 %08x)\n", c2);
	pr_info("watchdog now: tdr %x tcer %x tcnt %x tcsr %x; will be set to %u s (%u ticks, clock %lu Hz)\n",
		readl(WDT_REG(0x00)) & 0xffff, readl(WDT_REG(0x04)) & 0xff,
		readl(WDT_REG(0x08)) & 0xffff, readl(WDT_REG(0x0c)) & 0xffff, wdt, wticks, wrate);
	if (notifiers) {
		struct blocking_notifier_head *h =
			(void *)kallsyms_lookup_name("reboot_notifier_list");
		struct notifier_block *nb = h ? rcu_dereference_raw(h->head) : NULL;
		int n = 0;

		while (nb && n++ < 64) {
			pr_info("reboot notifier: %pS (priority %d)\n", nb->notifier_call,
				nb->priority);
			nb = rcu_dereference_raw(nb->next);
		}
	}
}

static int __init bykx_init(void)
{
	void (*dev_shutdown)(void) = NULL;
	void (*restart_prepare)(char *) = NULL;
	void (*tramp)(struct bykx_params *);
	unsigned long text, etext, *fp;
	struct bykx_params *p;
	const char *cl = cmdline;
	char **saved;
	unsigned int wticks = 0;
	u32 sum = 0, entry = 0, *argv;
	char *str;
	size_t tlen = bykx_tramp_end - bykx_tramp;
	unsigned int i;
	int err;

	BUILD_BUG_ON(offsetof(struct bykx_params, table) != BYKX_TABLE);
	BUILD_BUG_ON(offsetof(struct bykx_params, npages) != BYKX_NPAGES);
	BUILD_BUG_ON(offsetof(struct bykx_params, dst) != BYKX_DST);
	BUILD_BUG_ON(offsetof(struct bykx_params, nwords) != BYKX_NWORDS);
	BUILD_BUG_ON(offsetof(struct bykx_params, sum) != BYKX_SUM);
	BUILD_BUG_ON(offsetof(struct bykx_params, entry) != BYKX_ENTRY);
	BUILD_BUG_ON(offsetof(struct bykx_params, a0) != BYKX_A0);
	BUILD_BUG_ON(offsetof(struct bykx_params, a1) != BYKX_A1);
	BUILD_BUG_ON(offsetof(struct bykx_params, a2) != BYKX_A2);
	BUILD_BUG_ON(offsetof(struct bykx_params, a3) != BYKX_A3);
	BUILD_BUG_ON(offsetof(struct bykx_params, blast_d) != BYKX_BLAST_D);
	BUILD_BUG_ON(offsetof(struct bykx_params, blast_i) != BYKX_BLAST_I);
	BUILD_BUG_ON(offsetof(struct bykx_params, stack) != BYKX_STACK);
	BUILD_BUG_ON(offsetof(struct bykx_params, fake_ti) != BYKX_FAKE_TI);
	BUILD_BUG_ON(offsetof(struct bykx_params, blast_s) != BYKX_BLAST_S);
	BUILD_BUG_ON(PAGE_SIZE != 4096);	/* the trampoline copies 1024 words a page */

	if (!image) {
		pr_err("image= is required\n");
		return -EINVAL;
	}
	if (tlen > PAGE_SIZE)
		return -EINVAL;
	if (!cl) {
		saved = (char **)kallsyms_lookup_name("saved_command_line");
		cl = saved ? *saved : NULL;
	}
	if (!cl || strlen(cl) >= CMDLINE_MAX) {
		pr_err("no usable command line\n");
		return -EINVAL;
	}
	if (quiesce == 1) {
		dev_shutdown = (void *)kallsyms_lookup_name("device_shutdown");
		if (!dev_shutdown)
			return -ENOENT;
	} else if (quiesce == 2) {
		restart_prepare = (void *)kallsyms_lookup_name("kernel_restart_prepare");
		if (!restart_prepare)
			return -ENOENT;
	}

	crc_init();
	err = bykx_load(&sum, &entry);
	if (err)
		goto fail;

	err = -ENOMEM;
	for (i = 0; i < NCTRL; i++) {
		ctrl[i] = bykx_page(true);
		if (!ctrl[i]) {
			pr_err("no memory for the control pages\n");
			goto fail;
		}
		memset((void *)ctrl[i], 0, PAGE_SIZE);
	}

	/* the running kernel's whole-cache routines; they must be inside its text */
	err = -ENOENT;
	p = (struct bykx_params *)ctrl[1];
	text = kallsyms_lookup_name("_text");
	etext = kallsyms_lookup_name("_etext");
	fp = (unsigned long *)kallsyms_lookup_name("r4k_blast_dcache");
	p->blast_d = fp ? *fp : 0;
	fp = (unsigned long *)kallsyms_lookup_name("r4k_blast_icache");
	p->blast_i = fp ? *fp : 0;
	if (!text || !etext || p->blast_d < text || p->blast_d >= etext ||
	    p->blast_i < text || p->blast_i >= etext) {
		pr_err("cache routines not found (%08x, %08x)\n", p->blast_d, p->blast_i);
		goto fail;
	}
	/*
	 * Second-level cache (Config2.SL != 0: the test the vendor's sc-xburst.c uses for these
	 * cores). The X1600 has 128 KiB that the kernel flushes by hand (mips_sc_wback_inv), so
	 * the D-cache routine alone would leave the image's last lines out of RAM, and stale
	 * lines of the destination in L2. Its whole-cache routine is blast_scache<line size>:
	 * a leaf that walks cpu_data's geometry (nothing to walk if the kernel does not use L2).
	 */
	p->blast_s = 0;
	if ((read_c0_config() & MIPS_CONF_M) && (read_c0_config1() & MIPS_CONF_M)) {
		unsigned int sl = (read_c0_config2() >> 4) & 0xf;
		char name[24];

		if (l2 == 0)
			sl = 0;
		else if (l2 == 1 && !sl)
			sl = 4;
		if (sl) {
			snprintf(name, sizeof(name), "blast_scache%u", 2u << sl);
			p->blast_s = (u32)kallsyms_lookup_name(name);
			if (p->blast_s < text || p->blast_s >= etext) {
				pr_err("this CPU has a second-level cache and the kernel has no %s\n",
				       name);
				goto fail;
			}
		}
	}

	/* argv block, as the boot loader hands it over: argv[0] is skipped by the kernel */
	argv = (u32 *)(ctrl[1] + 256);
	str = (char *)(ctrl[1] + 512);
	strcpy(str, "byos_ramboot");
	strcpy(str + 512, cl);
	argv[0] = (u32)(unsigned long)str;
	argv[1] = (u32)(unsigned long)(str + 512);

	p->table = (u32)(unsigned long)table;
	p->npages = npages;
	p->dst = (u32)load;
	p->nwords = npages * (PAGE_SIZE / 4);
	p->sum = sum;
	p->entry = entry;
	p->a0 = 2;
	p->a1 = (u32)(unsigned long)argv;
	p->a2 = 0;
	p->a3 = 0;
	p->stack = (u32)(ctrl[2] + PAGE_SIZE - 32);
	p->fake_ti = (u32)ctrl[3];

	memcpy((void *)ctrl[0], bykx_tramp, tlen);
	flush_icache_range(ctrl[0], ctrl[0] + PAGE_SIZE);
	tramp = (void *)ctrl[0];

	bykx_report(p, cl);

	if (!go) {
		pr_info("dry run OK: nothing started (go=1 starts the image)\n");
		bykx_free();
		return 0;
	}

	if (wdt) {
		bykx_wdt_clocks();
		wticks = bykx_wdt_ticks(wdt, NULL);
	}
	pr_emerg("starting the image now\n");
	if (restart_prepare)
		restart_prepare(NULL);
	else if (dev_shutdown)
		dev_shutdown();
	local_irq_disable();
	if (wdt)
		bykx_wdt_arm(wticks);
	bykx_dma_quiet();
	if (sfc)
		bykx_sfc_quiet();
	tramp(p);
	/* not reached */
	for (;;)
		;
fail:
	bykx_free();
	return err;
}

static void __exit bykx_exit(void)
{
}

module_init(bykx_init);
module_exit(bykx_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ByOS: start a kernel image from RAM (X1600, Linux 4.4.94 vendor kernel)");
