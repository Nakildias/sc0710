/*
 *  Driver for the Elgato 4k60 Pro MK.2 and Elgato 4K Pro HDMI capture cards.
 *
 *  Copyright (c) 2021-2022 Steven Toth <stoth@kernellabs.com>
 *  Modifications Copyright (c) 2025-2026 Nakildias <nakildiaspro@gmail.com>
 *
 *  Based on the sc0710 driver by Steven Toth. Maintained as a community fork
 *  for Elgato capture cards on modern Linux kernels.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include <linux/vmalloc.h>
#include <linux/module.h>
#include <linux/idr.h>
#include <linux/interrupt.h>
#include <linux/sysfs.h>
#include "sc0710.h"

/* bin_attribute callbacks became const-qualified in Linux 6.16. */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 16, 0)
#define SC0710_BIN_ATTR_CONST const
#else
#define SC0710_BIN_ATTR_CONST
#endif

/* Binary sysfs write of the 1024-byte HDR→SDR tonemap blob (MK.2 MCU fn 0x63).
 * Empirically on/off patterns; path: .../sc0710/<bdf>/hdr_tonemap */
static ssize_t hdr_tonemap_write(struct file *filp, struct kobject *kobj,
	SC0710_BIN_ATTR_CONST struct bin_attribute *attr, char *buf, loff_t off,
	size_t count)
{
	struct device *device = kobj_to_dev(kobj);
	struct pci_dev *pdev = to_pci_dev(device);
	struct sc0710_dev *dev = pci_get_drvdata(pdev);
	int rc;

	if (!dev)
		return -ENODEV;
	if (off != 0 || count != 1024)
		return -EINVAL;

	rc = sc0710_i2c_set_hdr_tonemap(dev, buf, 1024);
	return rc < 0 ? rc : (ssize_t)count;
}

static BIN_ATTR_WO(hdr_tonemap, 1024);
#undef SC0710_BIN_ATTR_CONST

static ssize_t color_deep_show(struct device *device,
	struct device_attribute *attr, char *buf)
{
	struct pci_dev *pdev = to_pci_dev(device);
	struct sc0710_dev *dev = pci_get_drvdata(pdev);

	if (!dev)
		return -ENODEV;
	return sysfs_emit(buf, "%u\n", dev->color_deep);
}

static ssize_t color_deep_store(struct device *device,
	struct device_attribute *attr, const char *buf, size_t count)
{
	struct pci_dev *pdev = to_pci_dev(device);
	struct sc0710_dev *dev = pci_get_drvdata(pdev);
	unsigned long val;
	int rc;

	if (!dev)
		return -ENODEV;
	rc = kstrtoul(buf, 0, &val);
	if (rc)
		return rc;
	if (val > 2)
		return -EINVAL;

	dev->color_deep = (u32)val;
	color_deep = (int)val; /* keep module param mirror for new probes */
	rc = sc0710_i2c_apply_color_deep(dev);
	if (rc < 0)
		return rc;
	sc0710_sync_hdr_deliver(dev);

	return count;
}

static DEVICE_ATTR_RW(color_deep);

MODULE_DESCRIPTION("Elgato 4K60 Pro MK.2 / 4K Pro / Cam Link Pro capture driver");
MODULE_AUTHOR("Steven Toth <stoth@kernellabs.com>, Nakildias <nakildiaspro@gmail.com>");
MODULE_LICENSE("GPL");
MODULE_VERSION(SC0710_DRV_VERSION);

/* 1 = Basic device statistics
 * 2 = PCIe register dump for entire device
 */
unsigned int procfs_verbosity = 1;
module_param(procfs_verbosity, int, 0644);
MODULE_PARM_DESC(procfs_verbosity, "enable procfs debugging via /proc/sc0710");

unsigned int thread_hdmi_active = 1;
module_param(thread_hdmi_active, int, 0644);
MODULE_PARM_DESC(thread_hdmi_active, "should HDMI thread run");

unsigned int thread_dma_active = 1;
module_param(thread_dma_active, int, 0644);
MODULE_PARM_DESC(thread_dma_active, "should dma thread run");

unsigned int thread_hdmi_poll_interval_ms = 200;
module_param(thread_hdmi_poll_interval_ms, int, 0644);
MODULE_PARM_DESC(thread_hdmi_poll_interval_ms, "have the kernel thread poll hdmi every N ms (def:200)");

unsigned int thread_dma_poll_interval_ms;
module_param(thread_dma_poll_interval_ms, int, 0644);
MODULE_PARM_DESC(thread_dma_poll_interval_ms,
	"DMA service tick in ms. 0 (default) = auto: 100 (watchdog duty) while the "
	"interrupt-driven service is active, 2 (completion polling) otherwise. An "
	"explicit value always wins.");

unsigned int irq_service = 1;
module_param(irq_service, uint, 0444);
MODULE_PARM_DESC(irq_service,
	"Interrupt-driven DMA completion service (1=on, default): the card's MSI "
	"wakes the service thread and polling drops to a watchdog tick. 0 = classic "
	"completion polling. If MSI allocation fails, the driver falls back to "
	"polling loudly.");

unsigned int sc0710_debug_mode = 0;
module_param(sc0710_debug_mode, int, 0644);
MODULE_PARM_DESC(sc0710_debug_mode, "Enable debug logging (0=off, 1=on)");
EXPORT_SYMBOL(sc0710_debug_mode);

unsigned int procedural_timings = TIMING_MODE_MERGE;
module_param(procedural_timings, int, 0644);
MODULE_PARM_DESC(procedural_timings,
	"Timing selection mode: 0=merge(static+procedural), 1=procedural-only, 2=static-only");

char *sc0710_edid_profile = "";
module_param_named(edid, sc0710_edid_profile, charp, 0444);
MODULE_PARM_DESC(edid,
	"EDID profile presented to the HDMI source, e.g. \"1440p\" (4K Pro only; "
	"on the MK.2 set a custom EDID at runtime via VIDIOC_S_EDID or "
	"sc0710-cli --edid-config). Loads "
	"/lib/firmware/sc0710/edid/<name>.bin, installed by scripts/extract-firmware.sh; "
	"empty = factory default.");

unsigned int zero_copy;
module_param(zero_copy, uint, 0444);
MODULE_PARM_DESC(zero_copy,
	"Experimental: capture DMA writes directly into the streaming client's buffers, "
	"skipping the per-frame copy (0=off, 1=on). Strict single-client mode: one "
	"streaming client per video node, buffers whose memory is too fragmented for "
	"the DMA chain's descriptor budget are refused.");

unsigned int zc_split = 8;
module_param(zc_split, uint, 0444);
MODULE_PARM_DESC(zc_split,
	"With zero_copy=1: split each video DMA chain's scratch into "
	"this many descriptors (1-32, default 8) instead of 4 MiB segments - smaller "
	"pieces shrink the contiguity a client buffer must provide and make the "
	"coherent scratch allocations more reliable. 0 = keep the vendor 4 MiB "
	"segmenting.");

unsigned int clp_demux = 1;
module_param(clp_demux, uint, 0444);
MODULE_PARM_DESC(clp_demux,
	"Cam Link Pro capture path (1=demux, default): all four inputs are "
	"demuxed from one DMA stream in software, each node at its source's "
	"native size and format. 0 = conveyor path.");

unsigned int keep_audio_alive;
module_param(keep_audio_alive, uint, 0644);
MODULE_PARM_DESC(keep_audio_alive,
	"Older cards: keep ALSA capture alive independently of V4L2 (0=off, default). "
	"Off, audio DMA starts and stops with video streaming, so the card's audio "
	"input only runs while something is capturing video. On, an ALSA client holds "
	"the audio session open by itself - useful for hardware mixers and always-on "
	"monitoring. Cam Link Pro audio is always standalone. Read at PCM start.");

unsigned int dma_resync_validate_frames = 8;
module_param(dma_resync_validate_frames, int, 0644);
MODULE_PARM_DESC(dma_resync_validate_frames,
	"Frames to validate after resync before disabling tear detection");

unsigned int dma_resync_tear_streak_required = 2;
module_param(dma_resync_tear_streak_required, int, 0644);
MODULE_PARM_DESC(dma_resync_tear_streak_required,
	"Consecutive tear detections required before scheduling a re-resync");

unsigned int dma_resync_max_tear_retries = 5;
module_param(dma_resync_max_tear_retries, int, 0644);
MODULE_PARM_DESC(dma_resync_max_tear_retries,
	"Maximum tear-triggered DMA resync retries per timing change");

unsigned int refresh_rate_resync_passes = 2;
module_param(refresh_rate_resync_passes, int, 0644);
MODULE_PARM_DESC(refresh_rate_resync_passes,
	"Total DMA resync passes on refresh-rate-only switches (>=1)");

unsigned int refresh_rate_resync_delay_ms = 12;
module_param(refresh_rate_resync_delay_ms, int, 0644);
MODULE_PARM_DESC(refresh_rate_resync_delay_ms,
	"Delay between refresh-rate resync passes in milliseconds");

unsigned int hdmi_rate_decode = 1;
module_param(hdmi_rate_decode, int, 0644);
MODULE_PARM_DESC(hdmi_rate_decode,
	"HDMI refresh-rate byte meaning: 1=byte is the refresh rate (default, correct), "
	"0=legacy (3600/byte + 120Hz special case), 2=byte is a period (3600/byte)");

unsigned int dma_short_desc_detect = 0;
module_param(dma_short_desc_detect, int, 0644);
MODULE_PARM_DESC(dma_short_desc_detect,
	"Short-descriptor detection: 0=off, 1=detect and count, 2=detect and resync");

unsigned int p010_packed = 2;
module_param(p010_packed, uint, 0644);
MODULE_PARM_DESC(p010_packed,
	"4K Pro P010 wire mode: 0=unpacked 0x0120, "
	"1=force packed 0x0520 (15.55 MB @ 4K), "
	"2=auto packed when pixel rate > 265420800 px/s (4K60/1440p120/1440p144, default). "
	"Takes effect on next stream start.");

static unsigned int card[]  = {[0 ... (SC0710_MAXBOARDS - 1)] = UNSET };
module_param_array(card,  int, NULL, 0444);
MODULE_PARM_DESC(card, "card type");

#define dprintk(level, fmt, arg...)\
	do { if (sc0710_debug_mode >= level)\
		printk(KERN_DEBUG "%s: " fmt, dev->name, ## arg);\
	} while (0)

static DEFINE_MUTEX(devlist);
LIST_HEAD(sc0710_devlist);

void sc0710_sync_hdr_deliver_all(void)
{
	struct list_head *list;
	struct sc0710_dev *dev;

	mutex_lock(&devlist);
	list_for_each(list, &sc0710_devlist) {
		dev = list_entry(list, struct sc0710_dev, devlist);
		if (dev->fourport)
			continue;	/* no HDR delivery modes on the demux path */
		sc0710_sync_hdr_deliver(dev);
	}
	mutex_unlock(&devlist);
}

/* dev->nr allocator.
 * nr indexes the SC0710_MAXBOARDS-sized module-param arrays and must stay
 * unique among live devices, so slots are reclaimed on remove and on every
 * probe-failure path. */
static DEFINE_IDA(sc0710_nr_ida);

#define SC0710_DMA_WATCHDOG_TIMEOUT_MS 3000

static void sc_andor(struct sc0710_dev *dev, int bar, u32 reg, u32 mask, u32 value)
{
	if (bar == 1 && dev->bar1_size && reg >= dev->bar1_size)
		return;
	u32 newval = (readl(dev->lmmio[bar]+((reg)>>2)) & ~(mask)) | ((value) & (mask));
	writel(newval, dev->lmmio[bar]+((reg)>>2));
}

u32 sc_read(struct sc0710_dev *dev, int bar, u32 reg)
{
	if (bar == 1 && dev->bar1_size && reg >= dev->bar1_size)
		return 0xFFFFFFFF;
	return readl(dev->lmmio[bar] + (reg >> 2));
}

void sc_write(struct sc0710_dev *dev, int bar, u32 reg, u32 value)
{
	if (bar == 1 && dev->bar1_size && reg >= dev->bar1_size)
		return;
	writel(value, dev->lmmio[bar] + (reg >>2));
}

void sc_set(struct sc0710_dev *dev, int bar, u32 reg, u32 bit)
{
	sc_andor(dev, bar, (reg), (bit), (bit));
}

void sc_clr(struct sc0710_dev *dev, int bar, u32 reg, u32 bit)
{
	sc_andor(dev, bar, (reg), (bit), 0);
}

static void sc0710_shutdown(struct sc0710_dev *dev)
{
	/* Disable all interrupts */
	/* Power down all function blocks */
}

static int get_resources(struct sc0710_dev *dev)
{
	int bar1_idx = sc0710_boards[dev->board].bar1_index;

	if (request_mem_region(pci_resource_start(dev->pci, 0), pci_resource_len(dev->pci, 0), dev->name) == 0)
	{
		printk(KERN_ERR "%s: can't get var[0] memory @ 0x%llx\n",
			dev->name, (unsigned long long)pci_resource_start(dev->pci, 0));
		return -EBUSY;
	}

	if (request_mem_region(pci_resource_start(dev->pci, bar1_idx), pci_resource_len(dev->pci, bar1_idx), dev->name) == 0)
	{
		printk(KERN_ERR "%s: can't get bar[%d] memory @ 0x%llx\n",
			dev->name, bar1_idx, (unsigned long long)pci_resource_start(dev->pci, bar1_idx));
		release_mem_region(pci_resource_start(dev->pci, 0), pci_resource_len(dev->pci, 0));
		return -EBUSY;
	}

	return 0;
}

static int sc0710_dev_setup(struct sc0710_dev *dev)
{
	int i;

	mutex_init(&dev->lock);
	mutex_init(&dev->signalMutex);

	dev->nr = ida_alloc_max(&sc0710_nr_ida, SC0710_MAXBOARDS - 1, GFP_KERNEL);
	if (dev->nr < 0) {
		printk(KERN_ERR "sc0710: all %d board slots in use, refusing probe\n",
			SC0710_MAXBOARDS);
		return -ENODEV;
	}
	sprintf(dev->name, "sc0710[%d]", dev->nr);

	/* board config */
	dev->board = UNSET;
	if (card[dev->nr] < sc0710_bcount)
		dev->board = card[dev->nr];
	for (i = 0; UNSET == dev->board  &&  i < sc0710_idcount; i++)
		if (dev->pci->subsystem_vendor == sc0710_subids[i].subvendor &&
		    dev->pci->subsystem_device == sc0710_subids[i].subdevice)
			dev->board = sc0710_subids[i].card;
	if (UNSET == dev->board) {
		dev->board = SC0710_BOARD_UNKNOWN;
		sc0710_card_list(dev);
	}

	/* The keepalive thread needs a mutex */
	mutex_init(&dev->kthread_hdmi_lock);
	mutex_init(&dev->kthread_dma_lock);
	init_waitqueue_head(&dev->dma_wq);
	atomic_set(&dev->dma_irq_pending, 0);
	atomic_set(&dev->audio_users, 0);
	dev->pixfmt = &sc0710_pixfmts[0];
	/* Unknown until first sync — forces MCU 0x11 clear/set so a sticky
	 * hardware tonemap from a prior session cannot double-map SW BGR24. */
	dev->hdr_pipe_hw_tonemap = 0xff;

	if (get_resources(dev) < 0) {
		printk(KERN_ERR "%s No more PCIe resources for "
		       "subsystem: %04x:%04x\n",
		       dev->name, dev->pci->subsystem_vendor,
		       dev->pci->subsystem_device);

		ida_free(&sc0710_nr_ida, dev->nr);
		return -ENODEV;
	}

	/* PCIe stuff */
	int bar1_idx = sc0710_boards[dev->board].bar1_index;
	dev->bar1_size = pci_resource_len(dev->pci, bar1_idx);

	dev->lmmio[0] = ioremap(pci_resource_start(dev->pci, 0), pci_resource_len(dev->pci, 0));
	dev->bmmio[0] = (u8 __iomem *)dev->lmmio[0];
	dev->lmmio[1] = ioremap(pci_resource_start(dev->pci, bar1_idx), dev->bar1_size);
	dev->bmmio[1] = (u8 __iomem *)dev->lmmio[1];
	if (!dev->lmmio[0] || !dev->lmmio[1]) {
		printk(KERN_ERR "%s: ioremap failed, aborting probe\n", dev->name);
		if (dev->lmmio[0])
			iounmap(dev->lmmio[0]);
		if (dev->lmmio[1])
			iounmap(dev->lmmio[1]);
		dev->lmmio[0] = NULL;
		dev->lmmio[1] = NULL;
		release_mem_region(pci_resource_start(dev->pci, 0), pci_resource_len(dev->pci, 0));
		release_mem_region(pci_resource_start(dev->pci, bar1_idx),
				   pci_resource_len(dev->pci, bar1_idx));
		ida_free(&sc0710_nr_ida, dev->nr);
		return -ENOMEM;
	}

	printk(KERN_INFO "%s: subsystem: %04x:%04x, board: %s [card=%d,%s]\n",
	       dev->name, dev->pci->subsystem_vendor,
	       dev->pci->subsystem_device, sc0710_boards[dev->board].name,
	       dev->board, card[dev->nr] == dev->board ?
	       "insmod option" : "autodetected");

	return 0;
}

/* One interrupt per completed chain (the Completed bit on each chain's last
 * descriptor): count it, sample-and-clear the engine status sources (the
 * read-to-clear deasserts the request so the next event can fire; completion
 * detection itself is writeback-based and derives nothing from them) and
 * wake the DMA service thread. */
static irqreturn_t sc0710_irq(int irq, void *dev_id)
{
	struct sc0710_dev *dev = dev_id;

	if (!dev->irq_requested)
		return IRQ_NONE;

	dev->irq_count++;
	dev->irq_status_seen |= sc_read(dev, 1, 0x1044);
	dev->irq_status_seen |= sc_read(dev, 1, 0x1144);

	if (dev->irq_service_active) {
		atomic_set(&dev->dma_irq_pending, 1);
		wake_up(&dev->dma_wq);
	}
	return IRQ_HANDLED;
}

static void sc0710_dev_unregister(struct sc0710_dev *dev)
{
	int bar1_idx = sc0710_boards[dev->board].bar1_index;

	/* Before the BARs unmap: the probe handler reads them. */
	if (dev->irq_requested) {
		dev->irq_requested = false;
		pci_free_irq(dev->pci, 0, dev);
		pci_free_irq_vectors(dev->pci);
	}

	sc0710_dma_channels_free(dev);

	iounmap(dev->lmmio[0]);
	iounmap(dev->lmmio[1]);

	release_mem_region(pci_resource_start(dev->pci, 0), pci_resource_len(dev->pci, 0));
	release_mem_region(pci_resource_start(dev->pci, bar1_idx),
			   pci_resource_len(dev->pci, bar1_idx));

	/* Single nr release point: probe failure and remove both land here
	 * exactly once per device. */
	ida_free(&sc0710_nr_ida, dev->nr);
}

#ifdef CONFIG_PROC_FS
static int sc0710_proc_state_show(struct seq_file *m, void *v)
{
	struct sc0710_dma_channel *ch;
	struct sc0710_dev *dev;
	struct list_head *list;
	int i;

	/* For each sc0710 in the system.
	 * Hold the devlist mutex so a concurrent unbind/rmmod can't free a dev
	 * under us. */
	mutex_lock(&devlist);
	list_for_each(list, &sc0710_devlist) {
		dev = list_entry(list, struct sc0710_dev, devlist);

		seq_printf(m, "%s\n", dev->name);

		if (dev->fourport) {
			sc0710_4port_proc_state(m, dev);
			continue;
		}

		if (dev->irq_requested)
			seq_printf(m, "         irq: delivered %llu, missed %llu, completions %llu, status %08x%s\n",
				dev->irq_count, dev->irq_missed, dev->dma_completions,
				dev->irq_status_seen,
				dev->irq_dead ? " [IRQ LOST - polling]" : "");

		/* Cached state only: this file is world-readable, so its read path
		 * must not run I2C or trigger a DMA reconfig; the HDMI poll
		 * thread keeps the cache fresh. signalMutex is held until after
		 * the timing-mode block: everything up to there reads dev->fmt
		 * or fields the HDMI thread rewrites. */
		mutex_lock(&dev->signalMutex);
		seq_printf(m, "         fmt: %p\n", dev->fmt);
	        if (dev->locked) {
			seq_printf(m, "        HDMI: %s -- %dx%d%c (%dx%d)\n",
				dev->fmt ? dev->fmt->name : "UNDEFINED",
				dev->width, dev->height,
				dev->interlaced ? 'i' : 'p',
				dev->pixelLineH, dev->pixelLineV);
			if (dev->fmt) {
				u32 fsz = sc0710_framesize(dev, dev->fmt);
				bool p010_packed_active = dev->pixfmt->p010 &&
					READ_ONCE(dev->p010_dma_packed);
				u32 dma_fsz = sc0710_dma_framesize(dev, dev->fmt,
					p010_packed_active);

				seq_printf(m, "   framesize: %d\n", fsz);
				/* Sustained host-write rate this format demands.
				 * Compared against the PCIe link's usable
				 * bandwidth, this is what decides whether the
				 * slot can carry the stream at all. */
				seq_printf(m, "  req bytes/s: %llu (%llu MB/s, %c%c%c%c @ %u.%02u fps)\n",
					(u64)fsz * dev->fmt->fpsX100 / 100,
					(u64)fsz * dev->fmt->fpsX100 / 100 / 1000000,
					dev->pixfmt->fourcc & 0xff,
					(dev->pixfmt->fourcc >> 8) & 0xff,
					(dev->pixfmt->fourcc >> 16) & 0xff,
					(dev->pixfmt->fourcc >> 24) & 0xff,
					dev->fmt->fpsX100 / 100,
					dev->fmt->fpsX100 % 100);
				if (dev->pixfmt->p010)
					seq_printf(m, "   p010 wire: %s (dma_framesize: %u, %llu MB/s wire, param=%u)\n",
						p010_packed_active ? "packed-0520" : "unpacked-0120",
						dma_fsz,
						(u64)dma_fsz * dev->fmt->fpsX100 / 100 / 1000000,
						READ_ONCE(p010_packed));
			}
		} else {
			seq_printf(m, "        HDMI: no signal\n");
		}
		if (dev->board == SC0710_BOARD_ELGATO_CAMLINK_PRO) {
			int input;

			seq_printf(m, " active ports: mask 0x%x, pipeline HDMI-%u\n",
				dev->clp_active_mask, dev->clp_master_input + 1);
			for (input = 0; input < SC0710_CLP_INPUTS; input++) {
				struct sc0710_clp_input_status *status =
					&dev->clp_input[input];

				if (status->locked)
					seq_printf(m,
						"      HDMI-%d: %ux%u%c, totals %ux%u, %u Hz%s\n",
						input + 1, status->width, status->height,
						status->interlaced ? 'i' : 'p',
						status->pixelLineH, status->pixelLineV,
						status->rate,
						dev->clp_active_mask & BIT(input) ? " [active]" : "");
				else
					seq_printf(m, "      HDMI-%d: %s%s\n", input + 1,
						status->cable_connected ? "no signal" : "unplugged",
						dev->clp_active_mask & BIT(input) ? " [active]" : "");
			}
		}

		seq_printf(m, " colorimetry: %s\n", sc0710_colorimetry_ascii(dev->colorimetry));
		seq_printf(m, "  colorspace: %s\n", sc0710_colorspace_ascii(dev->colorspace));
		seq_printf(m, "        eotf: %s\n",
			sc0710_effective_eotf(dev) == EOTF_HDR_PQ ? "HDR-PQ" :
			sc0710_effective_eotf(dev) == EOTF_HDR_HLG ? "HLG" :
			sc0710_effective_eotf(dev) == EOTF_SDR ? "SDR" : "unknown");
		seq_printf(m, "  color_deep: prefer=%u active_10bit=%u deliver=%s mode=%s\n",
			dev->color_deep, dev->active_10bit,
			dev->pixfmt->p010 ? "P010" :
			(dev->pixfmt->rgb ? "BGR24" : "YUYV"),
			sc0710_want_hw_tonemap(dev) ? "hw-tonemap" :
			sc0710_want_sw_tonemap(dev) ? "sw-tonemap" :
			((sc0710_prefer_hdr_bgr24(dev) ||
			  (dev->pixfmt->p010 && sc0710_hdmi_is_hdr(dev))) ?
			 "passthrough" : "sdr"));
		if (dev->pixfmt->p010 && !(dev->locked && dev->fmt))
			seq_printf(m, "   p010 wire: %s (param=%u)\n",
				READ_ONCE(dev->p010_dma_packed) ? "packed-0520" : "unpacked-0120",
				READ_ONCE(p010_packed));
		seq_printf(m, "     procamp: brightness  %d\n", dev->brightness);
		seq_printf(m, "     procamp: contrast    %d\n", dev->contrast);
		seq_printf(m, "     procamp: saturation  %d\n", dev->saturation);
		seq_printf(m, "     procamp: hue         %d\n", dev->hue);

		switch (procedural_timings) {
		case TIMING_MODE_PROCEDURAL_ONLY:
			seq_printf(m, " timing calc: PROCEDURAL_ONLY\n");
			break;
		case TIMING_MODE_STATIC_ONLY:
			seq_printf(m, " timing calc: STATIC_ONLY\n");
			break;
		case TIMING_MODE_MERGE:
		default:
			seq_printf(m, " timing calc: MERGE\n");
			break;
		}
		mutex_unlock(&dev->signalMutex);

		for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
			ch = &dev->channel[i];
			if (!ch->enabled)
				continue;
			seq_printf(m, "  ch[%d]\n", i);
			seq_printf(m, "        type: %s\n",
				ch->mediatype == CHTYPE_VIDEO ? "VIDEO" : "AUDIO");
			if (ch->mediatype == CHTYPE_VIDEO)
				seq_printf(m, "    buf_size: %u\n", ch->buf_size);
			seq_printf(m, "     dma bps: %lld (Mb/ps %lld) (MB/ps %lld)\n",
				sc0710_things_per_second_query(&ch->bitsPerSecond),
				sc0710_things_per_second_query(&ch->bitsPerSecond) / 1000000,
				sc0710_things_per_second_query(&ch->bitsPerSecond) / 1000000 / 8);
			seq_printf(m, "    descr ps: %lld\n",
				sc0710_things_per_second_query(&ch->descPerSecond));

			if (ch->cv.ndesc) {
				u64 pictures = 0, pictures_short = 0, stale_lines = 0;
				int input;

				for (input = 0; input < SC0710_CLP_INPUTS; input++) {
					pictures += ch->cv.pictures[input];
					pictures_short += ch->cv.pictures_short[input];
					stale_lines += ch->cv.stale_lines[input];
				}
				seq_printf(m, "    conveyor: %u desc x %u bytes, consumed %llu\n",
					ch->cv.ndesc, ch->cv.seg, ch->cv.consumed);
				seq_printf(m, "    pictures: %llu delivered (%llu short, %llu stale lines)\n",
					pictures, pictures_short, stale_lines);
				for (input = 0; input < SC0710_CLP_INPUTS; input++)
					seq_printf(m, "     input %d: %llu pictures, %llu chunks (%llu short, %llu stale lines)\n",
						input + 1, ch->cv.pictures[input],
						ch->cv.chunks[input], ch->cv.pictures_short[input],
						ch->cv.stale_lines[input]);
				seq_printf(m, "      framer: %llu resyncs, %llu pad errors, %llu overruns, %llu hw resyncs\n",
					ch->cv.resyncs, ch->cv.pad_errors,
					ch->cv.overruns, ch->cv.hw_resyncs);
			}

			if (zero_copy && ch->mediatype == CHTYPE_VIDEO) {
				seq_printf(m, "   zc frames: %llu direct, %llu copied\n",
					ch->zc_frames_direct, ch->zc_frames_copied);
				seq_printf(m, "    zc flips: %llu, stale events: %llu, stale descriptors: %llu%s\n",
					ch->zc_wbm_flips, ch->zc_stale_events, ch->zc_stale_descs,
					ch->zc_stale_trip ? " [TRIPPED - zero-copy disabled]" : "");
			}

			if (dma_short_desc_detect && ch->mediatype == CHTYPE_VIDEO) {
				if (ch->wb_cal_failed) {
					seq_printf(m, " short descr: unavailable (no writeback word tracks descriptor length)\n");
				} else if (ch->wb_len_word < 0) {
					seq_printf(m, " short descr: calibrating (%u/%u laps, candidates %s%s)\n",
						ch->wb_cal_laps, SC0710_WB_CAL_LAPS,
						ch->wb_cal_cand & 0x1 ? "w0 " : "",
						ch->wb_cal_cand & 0x2 ? "w1" : "");
				} else {
					seq_printf(m, " short descr: %llu in %llu laps (length word w%d)\n",
						ch->short_desc_count, ch->short_desc_laps,
						ch->wb_len_word);
					if (ch->short_desc_count)
						seq_printf(m, "  last short: chain %u desc %u got %u of %u (short %u, mod3 %u) %u ms ago\n",
							ch->short_last_chain, ch->short_last_desc,
							ch->short_last_actual, ch->short_last_expect,
							ch->short_last_expect - ch->short_last_actual,
							(ch->short_last_expect - ch->short_last_actual) % 3,
							jiffies_to_msecs(jiffies - ch->short_last_jiffies));
				}
			}

			if (ch->mediatype == CHTYPE_AUDIO) {
				seq_printf(m, "  aud sam ps: %lld\n",
					sc0710_things_per_second_query(&ch->audioSamplesPerSecond) / 2);
				seq_printf(m, "  aud users: %d (alsa hold, keep_audio_alive=%u)\n",
					atomic_read(&dev->audio_users), keep_audio_alive);
			}
		}

	}
	mutex_unlock(&devlist);

	return 0;
}

static int sc0710_proc_show(struct seq_file *m, void *v)
{
	struct sc0710_dev *dev;
	struct list_head *list;
	int i;
	u32 val;

	/* For each sc0710 in the system (devlist mutex held so a concurrent
	 * unbind/rmmod can't free a dev under us) */
	mutex_lock(&devlist);
	list_for_each(list, &sc0710_devlist) {
		dev = list_entry(list, struct sc0710_dev, devlist);
		seq_printf(m, "%s = %p\n", dev->name, dev);

		if (procfs_verbosity & 0x02) {
			/* sc_read() only bounds-checks BAR1, so clamp the
			 * walk to the real BAR0 length. */
			u32 end = min_t(u64, 0x100000,
					pci_resource_len(dev->pci, 0));

			seq_printf(m, "Full PCI Register Dump:\n");
			for (i = 0; i < end; i += 4) {
				/* Reading a FIFO data register pops a byte from
				 * a possibly in-flight transfer: AXI IIC
				 * RX_FIFO 0x310C, QSPI DRR 0x206C. */
				if (i == 0x310c || i == 0x206c)
					continue;
				val = sc_read(dev, 0, i);
				if (val) {
					seq_printf(m, " 0x%04x = %08x\n", i, val);
				}
			}

			/* BAR1 (XDMA): register-capture diffing. Some XDMA
			 * status fields are clear-on-read, so this is a
			 * diagnostic for stopped engines, not a monitor. */
			end = min_t(u64, 0x10000,
				    pci_resource_len(dev->pci, 1));
			seq_printf(m, "Full BAR1 Register Dump:\n");
			for (i = 0; i < end; i += 4) {
				val = sc_read(dev, 1, i);
				if (val) {
					seq_printf(m, " B1 0x%04x = %08x\n", i, val);
				}
			}
		}

	}
	mutex_unlock(&devlist);

	return 0;
}

static int sc0710_proc_open(struct inode *inode, struct file *filp)
{
	return single_open(filp, sc0710_proc_show, NULL);
}

static int sc0710_proc_state_open(struct inode *inode, struct file *filp)
{
	return single_open(filp, sc0710_proc_state_show, NULL);
}

#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,0,0)
static struct file_operations sc0710_proc_fops = {
	.open		= sc0710_proc_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static struct file_operations sc0710_proc_state_fops = {
	.open		= sc0710_proc_state_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};
#else
static struct proc_ops sc0710_proc_fops = {
	.proc_open		= sc0710_proc_open,
	.proc_read		= seq_read,
	.proc_lseek		= seq_lseek,
	.proc_release	= single_release,
};

static struct proc_ops sc0710_proc_state_fops = {
	.proc_open		= sc0710_proc_state_open,
	.proc_read		= seq_read,
	.proc_lseek		= seq_lseek,
	.proc_release	= single_release,
};
#endif

static int sc0710_proc_create(void)
{
	struct proc_dir_entry *pe;

	/* Root-only: the raw register dump has no business being world-readable.
	 * sc0710-cli only reads sc0710-state, which stays 0444. */
	pe = proc_create("sc0710", S_IRUSR, NULL, &sc0710_proc_fops);
	if (!pe)
		return -ENOMEM;

	pe = proc_create("sc0710-state", S_IRUGO, NULL, &sc0710_proc_state_fops);
	if (!pe) {
		remove_proc_entry("sc0710", NULL);
		return -ENOMEM;
	}

	return 0;
}
#endif

static bool sc0710_dma_watchdog_check_locked(struct sc0710_dev *dev)
{
	unsigned long timeout_jiffies = msecs_to_jiffies(SC0710_DMA_WATCHDOG_TIMEOUT_MS);
	int i;

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (!ch->enabled || ch->mediatype != CHTYPE_VIDEO)
			continue;
		if (ch->state != STATE_RUNNING)
			continue;
		if (atomic_read(&ch->streaming_refcount) <= 0)
			continue;

		if (!ch->dma_last_completion_jiffies) {
			ch->dma_last_completion_jiffies = jiffies;
			continue;
		}

		if (time_after(jiffies, ch->dma_last_completion_jiffies + timeout_jiffies)) {
			printk(KERN_WARNING "%s: DMA watchdog detected stalled video channel %d, scheduling resync\n",
			       dev->name, ch->nr);
			ch->dma_last_completion_jiffies = jiffies;
			return true;
		}
	}

	return false;
}

static bool sc0710_kthread_initial_delay(unsigned int ms)
{
	unsigned long deadline = jiffies + msecs_to_jiffies(ms);

	while (time_before(jiffies, deadline) && !kthread_should_stop()) {
		long rem = (long)(deadline - jiffies);

		if (rem <= 0)
			break;
		set_current_state(TASK_INTERRUPTIBLE);
		if (kthread_should_stop()) {
			__set_current_state(TASK_RUNNING);
			return false;
		}
		schedule_timeout(rem);
		try_to_freeze();
	}
	return !kthread_should_stop();
}

static int sc0710_thread_dma_function(void *data)
{
	struct sc0710_dev *dev = data;
	int need_dma_resync;
	int tear_requested_resync;
	bool was_inactive = false;
	int missed_streak = 0;
	int i;

	dprintk(1, "%s() Started\n", __func__);

	set_freezable();

	if (!sc0710_kthread_initial_delay(2000)) {
		dprintk(1, "%s() Stopped\n", __func__);
		return 0;
	}

	while (1) {
		unsigned int ms = thread_dma_poll_interval_ms;
		bool from_irq;
		int consumed;

		/* 0 = auto: watchdog duty while the interrupt-driven service
		 * is healthy, classic completion polling otherwise. An explicit
		 * value always wins (the runtime workaround knob if interrupts
		 * misbehave); the >=1 clamp keeps a written 0 from busy-looping
		 * this thread. */
		if (ms == 0)
			ms = (dev->irq_service_active && !dev->irq_dead) ? 100 : 2;
		wait_event_freezable_timeout(dev->dma_wq,
			atomic_read(&dev->dma_irq_pending) || kthread_should_stop(),
			msecs_to_jiffies(max_t(unsigned int, ms, 1)));

		/* Always consume the wake flag, even on paused or exiting
		 * passes - a set flag would turn the wait into a busy loop.
		 * The xchg is a full barrier: the clear is ordered before the
		 * completion reads below, so a completion that raced the flag
		 * can't lose its wake. */
		from_irq = atomic_xchg(&dev->dma_irq_pending, 0);

		if (kthread_should_stop())
			break;

		if (thread_dma_active == 0) {
			was_inactive = true;
			continue;
		}

		need_dma_resync = 0;
		tear_requested_resync = 0;
		consumed = 0;
		mutex_lock(&dev->kthread_dma_lock);
		if (!dev->reconfig_in_progress) {
			consumed = sc0710_dma_channels_service(dev);
			need_dma_resync = sc0710_dma_watchdog_check_locked(dev);
			if (!need_dma_resync && dev->tear_resync_pending) {
				dev->tear_resync_pending = 0;
				need_dma_resync = 1;
				tear_requested_resync = 1;
				printk(KERN_WARNING "%s: Scheduling DMA re-resync after tear detection\n",
				       dev->name);
			}
		}
		mutex_unlock(&dev->kthread_dma_lock);

		if (consumed > 0)
			dev->dma_completions += consumed;

		/* Interrupt-loss tripwire: a timeout pass that still found
		 * completed work means the interrupt for that work never
		 * arrived. Only meaningful on the auto watchdog cadence (an
		 * explicit fast interval races interrupts legitimately), not
		 * on the first pass after a pause (backlog is expected), and
		 * not when the interrupt announced itself while the pass was
		 * already consuming its work (pending set now - the wait will
		 * wake right back up and find nothing, which is fine). Three
		 * consecutive strikes: stop trusting interrupts and poll for
		 * the rest of the session. */
		if (dev->irq_service_active && !dev->irq_dead &&
		    thread_dma_poll_interval_ms == 0 &&
		    consumed > 0 && !from_irq && !was_inactive &&
		    !atomic_read(&dev->dma_irq_pending)) {
			dev->irq_missed++;
			printk_ratelimited(KERN_WARNING "%s: completed DMA work found by the watchdog, not an interrupt (missed %llu)\n",
				dev->name, dev->irq_missed);
			if (++missed_streak >= 3) {
				dev->irq_dead = true;
				printk(KERN_ERR "%s: interrupt delivery lost - falling back to 2 ms polling for this session\n",
					dev->name);
			}
		} else if (from_irq || consumed == 0) {
			missed_streak = 0;
		}
		was_inactive = false;

		if (need_dma_resync) {
			if (!tear_requested_resync) {
				for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
					struct sc0710_dma_channel *ch = &dev->channel[i];
					if (!ch->enabled || ch->mediatype != CHTYPE_VIDEO)
						continue;
					ch->tear_resync_retries_left = dma_resync_max_tear_retries;
				}
			}
			sc0710_reset_dma_frame_sync(dev);
		}
	}

	dprintk(1, "%s() Stopped\n", __func__);
	return 0;
}

static int sc0710_thread_hdmi_function(void *data)
{
	struct sc0710_dev *dev = data;
	unsigned int tick = 0;

	dprintk(1, "%s() Started\n", __func__);

	set_freezable();

	if (!sc0710_kthread_initial_delay(2000)) {
		dprintk(1, "%s() Stopped\n", __func__);
		return 0;
	}

	while (1) {
		/* Same busy-loop guard as the DMA thread. */
		msleep_interruptible(max_t(unsigned int, thread_hdmi_poll_interval_ms, 1));

		if (kthread_should_stop())
			break;

		try_to_freeze();

		if (thread_hdmi_active == 0)
			continue;
		/* Other parts of the driver need to guarantee that
		 * various 'keep alives' aren't happening. We'll
		 * prevent race conditions by allowing the
		 * rest of the driver to dictate when
		 * this keepalives can occur.
		 * Use trylock to avoid blocking forever if I2C is stuck.
		 */
		if (!mutex_trylock(&dev->kthread_hdmi_lock)) {
			continue; /* Skip this iteration if busy */
		}

		sc0710_i2c_read_hdmi_status(dev);
		if (sc0710_mcu_scan) {
			sc0710_mcu_scan = 0;
			sc0710_i2c_mcu_scan(dev);
		}
		/* Keep the procamp cache fresh: /proc/sc0710-state prints it but is
		 * forbidden from running I2C itself. The values are user controls
		 * that rarely change, so every 10th tick (~2 s at the default
		 * interval) is plenty and spares the bus an MCU transaction. */
		if (tick++ % 10 == 0)
			sc0710_i2c_read_procamp(dev);
		//sc0710_i2c_read_status2(dev);
		//sc0710_i2c_read_status3(dev);

		mutex_unlock(&dev->kthread_hdmi_lock);
	}

	dprintk(1, "%s() Stopped\n", __func__);
	return 0;
}

/* Runs when the last reference to the v4l2_device drops: at remove when no
 * file handles remain, otherwise at the true last close of a node. Everything
 * an open file handle can still reach (channels, queues, locks, the control
 * handler) is embedded in dev, so this is the only safe point to free it. */
static void sc0710_dev_release(struct v4l2_device *v4l2_dev)
{
	struct sc0710_dev *dev = container_of(v4l2_dev, struct sc0710_dev, v4l2_dev);

	/* No-op unless the handler was initialized (4K Pro only); freed here
	 * because open file handles unsubscribe control events through it. */
	v4l2_ctrl_handler_free(&dev->ctrl_handler);
	sc0710_4port_release(dev);
	pci_dev_put(dev->pci);
	kfree(dev);
}

static int sc0710_initdev(struct pci_dev *pci_dev,
	const struct pci_device_id *pci_id)
{
	struct sc0710_dev *dev;
	int err, i;

	dev = kzalloc(sizeof(*dev), GFP_KERNEL);
	if (NULL == dev)
		return -ENOMEM;

	err = v4l2_device_register(&pci_dev->dev, &dev->v4l2_dev);
	if (err < 0) {
		printk(KERN_ERR "sc0710: v4l2_device_register failed (%d)\n", err);
		goto fail_free;
	}
	/* From here on dev is freed only by sc0710_dev_release, when the last
	 * reference drops (v4l2_device_put on the failure paths and at remove;
	 * the v4l2 core holds a reference per registered node spanning every
	 * open file handle's lifetime). */
	dev->v4l2_dev.release = sc0710_dev_release;

	/* pci init. The reference keeps the pci_dev (vb2's dma device, the
	 * querycap bus_info source) valid for file handles that outlive a
	 * remove; dropped in sc0710_dev_release. */
	dev->pci = pci_dev_get(pci_dev);
	if (pci_enable_device(pci_dev)) {
		err = -EIO;
		goto fail_v4l2;
	}

	/* print pci info */
	pci_read_config_byte(pci_dev, PCI_CLASS_REVISION, &dev->pci_rev);
	pci_read_config_byte(pci_dev, PCI_LATENCY_TIMER,  &dev->pci_lat);
	printk(KERN_INFO "sc0710 device found at %s, rev: %d, irq: %d, "
		"latency: %d\n",
		pci_name(pci_dev), dev->pci_rev, pci_dev->irq,
		dev->pci_lat);
	printk(KERN_INFO "sc0710 bar[0]: 0x%llx [0x%x bytes]\n",
		(unsigned long long)pci_resource_start(pci_dev, 0),
		(unsigned int)pci_resource_len(pci_dev, 0));
	printk(KERN_INFO "sc0710 bar[1]: 0x%llx [0x%x bytes]\n",
		(unsigned long long)pci_resource_start(pci_dev, 1),
		(unsigned int)pci_resource_len(pci_dev, 1));

	pci_set_master(pci_dev);
#if LINUX_VERSION_CODE <= KERNEL_VERSION(4,0,0)
	if (!pci_dma_supported(pci_dev, 0xffffffff)) {
#else
	if (dma_set_mask(&pci_dev->dev, 0xffffffff)) {
#endif
		printk("%s/0: Oops: no 32bit PCI DMA ???\n", dev->name);
		err = -EIO;
		goto fail_disable;
	}

	/* The PCI core defaults max_segment_size to 64 KiB, which would shred a
	 * mapped video buffer into hundreds of segments; the XDMA has no such
	 * limit (28-bit per-descriptor length). Only zero-copy buffers map SG. */
	dma_set_max_seg_size(&pci_dev->dev, UINT_MAX);

	/* MAP the PCIe space, register i2c, program any PCIe quirks.
	 * Self-cleaning on failure: releases its own regions/mappings. */
	if (sc0710_dev_setup(dev) < 0) {
		err = -EINVAL;
		goto fail_disable;
	}

	/* The vendor design is pure polling and never arms the XDMA IRQ block,
	 * but the hardware delivers MSI once the block is armed: the
	 * interrupt-driven service wakes the DMA thread per completed chain
	 * and demotes polling to a watchdog tick. MSI only - a shared INTx
	 * line with a wake-only handler would mask co-devices. */
	{
		bool use_irq = irq_service;

		if (use_irq && dev->board == SC0710_BOARD_ELGATO_CAMLINK_PRO) {
			/* This board's FPGA loses bytes whenever the engine pauses, and
			 * with it the raster alignment. The classic free-running poll
			 * service disturbs the ring the least, so it wins here until
			 * the small-descriptor conveyor redesign lands. */
			printk(KERN_INFO "%s: Cam Link Pro: using polling DMA service\n",
				dev->name);
			use_irq = false;
		}
		if (use_irq) {
			if (pci_alloc_irq_vectors(pci_dev, 1, 1, PCI_IRQ_MSI) == 1 &&
			    pci_request_irq(pci_dev, 0, sc0710_irq, NULL, dev,
					    "%s", dev->name) == 0) {
				dev->irq_requested = true;
				dev->irq_service_active = true;
				printk(KERN_INFO "%s: interrupt-driven DMA service: MSI, irq %d\n",
					dev->name, pci_irq_vector(pci_dev, 0));
			} else {
				pci_free_irq_vectors(pci_dev);
				printk(KERN_WARNING "%s: could not request the interrupt line (MSI), falling back to polling\n",
					dev->name);
			}
		}
	}

	/* Card specific tweaks with subsystems etc. On the 4K Pro this
	 * includes programming the ECP5 video-frontend FPGA; if that fails,
	 * fail the probe: binding is the driver's statement that the card can
	 * capture. */
	err = sc0710_card_setup(dev);
	if (err < 0) {
		printk(KERN_ERR "%s: card setup failed (%d), aborting probe\n",
			dev->name, err);
		goto fail_dev;
	}

	pci_set_drvdata(pci_dev, dev);

	/* Sync module param → per-device preference before I2C bring-up. */
	if (color_deep < 0 || color_deep > 2)
		color_deep = 2;
	dev->color_deep = color_deep;

	printk(KERN_INFO "sc0710 device at %s\n", pci_name(pci_dev));
	printk(KERN_INFO "sc0710 page-size %lu bytes\n", PAGE_SIZE);

	/* Cam Link Pro with clp_demux: all four inputs stream through one DMA
	 * channel and sc0710-4port.c demuxes them in software. None of the
	 * channel or kthread machinery below applies; the devlist does, so
	 * /proc/sc0710 and /proc/sc0710-state see the card. */
	if (sc0710_clp_demux(dev)) {
		err = sc0710_4port_probe(dev);
		if (err < 0)
			goto fail_dev;
		mutex_lock(&devlist);
		list_add_tail(&dev->devlist, &sc0710_devlist);
		mutex_unlock(&devlist);
		return 0;
	}

	err = sc0710_dma_channels_alloc(dev);
	if (err < 0) {
		printk(KERN_ERR "%s: DMA channel allocation failed (%d), aborting probe\n",
			dev->name, err);
		goto fail_dev;
	}

	sc0710_i2c_initialize(dev);

	/* Register the user-facing device nodes last: a registered node can be
	 * held open (udev probes every new node), so nothing in probe may fail
	 * after this point or an open fd outlives the kfree below. That is also
	 * why audio registration and the kthread starts stay non-fatal. */
	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (!ch->enabled)
			continue;
		if (ch->mediatype == CHTYPE_VIDEO) {
			err = sc0710_video_register(ch);
			if (err < 0) {
				printk(KERN_ERR "%s: video registration failed (%d), aborting probe\n",
					dev->name, err);
				goto fail_dev;
			}
		} else if (ch->mediatype == CHTYPE_AUDIO) {
			/* Audio is optional: video capture works without ALSA. */
			if (sc0710_audio_register(dev) < 0)
				printk(KERN_WARNING "%s: audio registration failed, continuing without audio\n",
					dev->name);
		}
	}

	/* Put this in a global list so we can track multiple boards */
	mutex_lock(&devlist);
	list_add_tail(&dev->devlist, &sc0710_devlist);
	mutex_unlock(&devlist);

	dev->kthread_hdmi = kthread_run(sc0710_thread_hdmi_function, dev, "sc0710 hdmi");
	if (IS_ERR(dev->kthread_hdmi)) {
		printk(KERN_ERR "%s() Failed to create "
			"hdmi kernel thread (%ld)\n", __func__, PTR_ERR(dev->kthread_hdmi));
		dev->kthread_hdmi = NULL;
	} else
		dprintk(1, "%s() Created the HDMI thread\n", __func__);

	dev->kthread_dma = kthread_run(sc0710_thread_dma_function, dev, "sc0710 dma");
	if (IS_ERR(dev->kthread_dma)) {
		printk(KERN_ERR "%s() Failed to create "
			"dma kernel thread (%ld)\n", __func__, PTR_ERR(dev->kthread_dma));
		dev->kthread_dma = NULL;
	} else
		dprintk(1, "%s() Created the DMA thread\n", __func__);

	if (dev->board == SC0710_BOARD_ELGATEO_4KP60_MK2) {
		err = device_create_bin_file(&pci_dev->dev, &bin_attr_hdr_tonemap);
		if (err < 0)
			printk(KERN_WARNING "%s: hdr_tonemap sysfs attr unavailable (%d)\n",
				dev->name, err);
		else
			printk(KERN_INFO "%s: HDR tonemap LUT via sysfs hdr_tonemap (1024 bytes)\n",
				dev->name);
		err = device_create_file(&pci_dev->dev, &dev_attr_color_deep);
		if (err < 0)
			printk(KERN_WARNING "%s: color_deep sysfs attr unavailable (%d)\n",
				dev->name, err);
		else
			printk(KERN_INFO "%s: color_deep via sysfs (0=8bit 1=10bit 2=auto)\n",
				dev->name);
	}

	return 0;

fail_dev:
	sc0710_dev_unregister(dev);
fail_disable:
	pci_disable_device(pci_dev);
fail_v4l2:
	v4l2_device_unregister(&dev->v4l2_dev);
	v4l2_device_put(&dev->v4l2_dev);
	return err;
fail_free:
	/* v4l2_device_register itself failed: no release callback is set,
	 * no reference exists, free directly. */
	kfree(dev);
	return err;
}

static void sc0710_finidev(struct pci_dev *pci_dev)
{
	struct sc0710_dev *dev = pci_get_drvdata(pci_dev);
	int i;

	if (dev->fourport) {
		WRITE_ONCE(dev->disconnected, true);
		/* Unlink first: the /proc readers walk this list */
		mutex_lock(&devlist);
		list_del(&dev->devlist);
		mutex_unlock(&devlist);
		sc0710_4port_remove(dev);
		pci_disable_device(pci_dev);
		sc0710_dev_unregister(dev);
		v4l2_device_unregister(&dev->v4l2_dev);
		v4l2_device_put(&dev->v4l2_dev);
		return;
	}

	if (dev->board == SC0710_BOARD_ELGATEO_4KP60_MK2) {
		device_remove_bin_file(&pci_dev->dev, &bin_attr_hdr_tonemap);
		device_remove_file(&pci_dev->dev, &dev_attr_color_deep);
	}

	/* Unlink before stopping threads or releasing kthread_dma_lock: /proc
	 * readers and sc0710_sync_hdr_deliver_all() walk this list and must
	 * not restart DMA or touch BAR0 once teardown begins. */
	mutex_lock(&devlist);
	list_del(&dev->devlist);
	mutex_unlock(&devlist);

	if (dev->kthread_dma) {
		kthread_stop(dev->kthread_dma);
		dev->kthread_dma = NULL;
	}

	if (dev->kthread_hdmi) {
		kthread_stop(dev->kthread_hdmi);
		dev->kthread_hdmi = NULL;
	}

	/* Disconnect and quiesce in one kthread_dma_lock section: a racing
	 * STREAMOFF/close either finishes its own stop-and-untarget before
	 * this takes the lock, or blocks on it and then sees the flag with
	 * the engines stopped and every chain pointed back at scratch, so
	 * the vb2 teardown it goes on to run frees client buffers no
	 * descriptor references. Every other file-handle-reachable hardware
	 * path re-checks the flag after taking its serializing mutex and
	 * bails with -ENODEV. */
	mutex_lock(&dev->kthread_dma_lock);
	WRITE_ONCE(dev->disconnected, true);

	/* Drop any ALSA hold before the hard stop so sync paths see idle. */
	atomic_set(&dev->audio_users, 0);

	/* Mask XDMA interrupts before stopping engines so no new MSI fires
	 * while tearing down. */
	if (dev->irq_requested)
		sc_write(dev, 1, 0x2018, 0xff);

	/* Stop the DMA engines explicitly rather than relying on
	 * pci_disable_device clearing bus-master while they still run. */
	sc0710_dma_channels_stop(dev);

	/* With the engines stopped and drained, return any zero-copy-targeted
	 * buffers and point the chains back at the scratch ring, ahead of
	 * anything that frees client buffers or the rings. */
	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (ch->enabled && ch->mediatype == CHTYPE_VIDEO)
			sc0710_dma_channel_untarget_all(ch);
	}
	mutex_unlock(&dev->kthread_dma_lock);

	/* Take the user-facing nodes down before any hardware teardown,
	 * mirroring the probe's register-last order. */
	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (!ch->enabled)
			continue;
		if (ch->mediatype == CHTYPE_VIDEO)
			sc0710_video_unregister(ch);
		else if (ch->mediatype == CHTYPE_AUDIO)
			sc0710_audio_unregister(dev);
	}

	/* Drain barrier: the remaining file-handle-reachable hardware paths
	 * serialize on signalMutex and re-check the disconnected flag after
	 * acquiring it (the kthread_dma_lock paths were drained by the
	 * disconnect section above). In-flight holders finish their
	 * transaction against still-mapped BARs before we proceed; later
	 * entrants bail; brand-new entries were already refused by the node
	 * unregistration above. */
	mutex_lock(&dev->signalMutex);
	mutex_unlock(&dev->signalMutex);

	/* Disable the frame work and wake blocked buffer waiters. */
	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (ch->enabled && ch->mediatype == CHTYPE_VIDEO)
			sc0710_video_disconnect(ch);
	}

	sc0710_shutdown(dev);

	/* Free the MSI handler before pci_disable_device() so a late interrupt
	 * cannot read BAR1 on a disabled device. */
	if (dev->irq_requested) {
		dev->irq_requested = false;
		dev->irq_service_active = false;
		pci_free_irq(dev->pci, 0, dev);
		pci_free_irq_vectors(dev->pci);
	}

	pci_disable_device(pci_dev);

	sc0710_dev_unregister(dev);

	/* Free frame staging buffers if allocated */
	if (dev->frame_staging_buf) {
		vfree(dev->frame_staging_buf);
		dev->frame_staging_buf = NULL;
	}
	if (dev->weave_staging_buf) {
		vfree(dev->weave_staging_buf);
		dev->weave_staging_buf = NULL;
	}

	v4l2_device_unregister(&dev->v4l2_dev);

	/* Drop the probe's reference. The release callback fires here when no
	 * file handles remain, else at the true last close of a node. */
	v4l2_device_put(&dev->v4l2_dev);
}

static struct pci_device_id sc0710_pci_tbl[] = {
	{
		.vendor       = 0x12ab,
		.device       = 0x0710,
		.subvendor    = PCI_ANY_ID,
		.subdevice    = PCI_ANY_ID,
	} , {
		.vendor       = 0x12ab,
		.device       = 0x0380,
		.subvendor    = PCI_ANY_ID,
		.subdevice    = PCI_ANY_ID,
	} , {
		/* List terminator */
	}
};
MODULE_DEVICE_TABLE(pci, sc0710_pci_tbl);

static struct pci_driver sc0710_pci_driver = {
	.name     = "sc0710",
	.id_table = sc0710_pci_tbl,
	.probe    = sc0710_initdev,
	.remove   = sc0710_finidev,
	/* TODO */
	.suspend  = NULL,
	.resume   = NULL,
};

static int __init sc0710_init(void)
{
	int ret;

	printk(KERN_INFO "sc0710 driver version %s loaded\n",
	       SC0710_DRV_VERSION);
#ifdef SNAPSHOT
	printk(KERN_INFO "sc0710: snapshot date %04d-%02d-%02d\n",
	       SNAPSHOT/10000, (SNAPSHOT/100)%100, SNAPSHOT%100);
#endif

#ifdef CONFIG_PROC_FS
	ret = sc0710_proc_create();
	if (ret < 0) {
		printk(KERN_ERR "sc0710: failed to create /proc entries (%d)\n", ret);
		return ret;
	}
#endif
	sc0710_format_initialize();
	ret = pci_register_driver(&sc0710_pci_driver);
#ifdef CONFIG_PROC_FS
	if (ret < 0) {
		remove_proc_entry("sc0710", NULL);
		remove_proc_entry("sc0710-state", NULL);
	}
#endif
	return ret;
}

static void __exit sc0710_fini(void)
{
#ifdef CONFIG_PROC_FS
	remove_proc_entry("sc0710", NULL);
	remove_proc_entry("sc0710-state", NULL);
#endif
	pci_unregister_driver(&sc0710_pci_driver);
	sc0710_video_free_status_frames();
	printk(KERN_INFO "sc0710 driver unloaded\n");
}

module_init(sc0710_init);
module_exit(sc0710_fini);
