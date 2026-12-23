/*
 *  Driver for the Elgato 4k60 Pro MK.2 HDMI capture card.
 *
 *  Copyright (c) 2021-2022 Steven Toth <stoth@kernellabs.com>
 *  Modifications Copyright (c) 2025-2026 Nakildias <nakildiaspro@gmail.com>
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

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/init.h>

#include "sc0710.h"

int sc0710_dma_channels_resize(struct sc0710_dev *dev)
{
	int ret = 0;

	printk(KERN_DEBUG "%s()\n", __func__);
	switch (dev->board) {
	case SC0710_BOARD_ELGATEO_4KP60_MK2:
	case SC0710_BOARD_ELGATEO_4KP:
	case SC0710_BOARD_ELGATO_CAMLINK_PRO:
		ret = sc0710_dma_channel_resize(dev, 0, CHDIR_INPUT, 0x1000, CHTYPE_VIDEO);
		/* Audio uses fixed buffer size, do not resize as it may be active via ALSA */
		/* sc0710_dma_channel_resize(dev, 1, CHDIR_INPUT, 0x1100, CHTYPE_AUDIO); */
		break;
	}

	return ret;
}

int sc0710_dma_channels_alloc(struct sc0710_dev *dev)
{
	int ret = 0;

	switch (dev->board) {
	case SC0710_BOARD_ELGATEO_4KP60_MK2:
	case SC0710_BOARD_ELGATEO_4KP:
	case SC0710_BOARD_ELGATO_CAMLINK_PRO:
		ret = sc0710_dma_channel_alloc(dev, 0, CHDIR_INPUT, 0x1000, CHTYPE_VIDEO);
		if (ret == 0)
			ret = sc0710_dma_channel_alloc(dev, 1, CHDIR_INPUT, 0x1100, CHTYPE_AUDIO);
		if (ret < 0)
			sc0710_dma_channels_free(dev);
		break;
	}

	return ret;
}

void sc0710_dma_channels_free(struct sc0710_dev *dev)
{
	int i;

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		sc0710_dma_channel_free(dev, i);
	}
}

void sc0710_dma_channels_stop(struct sc0710_dev *dev)
{
	int i, ret;

	printk(KERN_DEBUG "%s()\n", __func__);

	sc_clr(dev, 0, BAR0_00D0, 0x0001);

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		if (!dev->channel[i].enabled)
			continue;
		ret = sc0710_dma_channel_stop(&dev->channel[i]);
	}
}

/* How long the FPGA needs after a new capture format before its output is
 * stable. Measured on the 4K Pro (4K60 source, alternating YUYV/BGR24
 * starts): with no wait 1 start in 5 was misaligned, 100-200 ms still left
 * 2 in 48, 300 ms none in 80. */
#define SC0710_PIPELINE_SETTLE_MS 300

/* Program the FPGA pipeline registers (height, scaler). GO (D0 bit 0) is NOT
 * set here: the vendor driver sets it only after the XDMA engines are running
 * (GO-last on every traced vendor-driver session start), so the caller does it.
 * This is the single authoritative place for the register sequence.
 * Called from both normal stream start and DMA resync paths.
 *
 * May sleep: a changed format is followed by a settle. For up to ~250 ms
 * after 0xD0 selects a different format the FPGA restarts its output once -
 * the stream pauses for about 80 ms and resumes with a truncated frame. The
 * XDMA engine ends a descriptor at each frame's end-of-packet, so a frame
 * that ends early leaves every later frame starting mid-chain: the picture
 * is delivered shifted, wrapped and (BGR24) hue-rotated until the next
 * restart. Starting the engines only after the restart has passed avoids it.
 */
void sc0710_program_pipeline_regs(struct sc0710_dev *dev)
{
	u32 c8 = dev->fmt ? dev->fmt->height : 0x438;
	u32 d0 = dev->pixfmt->pipeline_d0;
	/* Reset pulse written before the format: the 8-bit formats keep the
	 * long-standing 0x4300, P010 pulses bit 9 on top of its own format. */
	u32 pulse = 0x4300;

	if (dev->pixfmt->p010) {
		/* Packed 10-bit wire format (0x0520, strobe 0x0720) vs
		 * unpacked 16-bit wire format (0x0120, strobe 0x0320). Use
		 * the latched flag so pipeline regs, DMA transfer size, and
		 * dequeue all agree. */
		if (READ_ONCE(dev->p010_dma_packed))
			d0 = 0x0520;
		pulse = d0 | 0x200;
		/* 4:2:0 line groups: three wire lines per two picture rows. */
		c8 = c8 * 3 / 2;
	}

	/* Cam Link Pro: bit 0x80 bypasses the FPGA's horizontal half-scaler.
	 * It changes the wire payload from 1920 to the input's native width
	 * (3840 for 4K, 2560 for QHD on the conveyor path). Keep the old
	 * selector for smaller inputs, whose native layout has not been
	 * mapped. */
	if (dev->board == SC0710_BOARD_ELGATO_CAMLINK_PRO)
		d0 = sc0710_clp_native_payload(dev) ? 0x4180 : 0x4100;

	sc_write(dev, 0, BAR0_00C8, c8);

	/* Leave 0xD8 untouched when capturing P010 on 4K Pro. */
	if (dev->board == SC0710_BOARD_ELGATEO_4KP && !dev->pixfmt->p010)
		sc_write(dev, 0, BAR0_00D8, 0x438);

	sc_write(dev, 0, BAR0_00D0, d0);
	/* 4K Pro: clear only bit 11 (0x800) of 0xCC and preserve the rest. The
	 * other boards are only known to work with the whole register zeroed. */
	if (dev->board == SC0710_BOARD_ELGATEO_4KP) {
		sc_clr(dev, 0, 0xCC, 0x00000800);
	} else {
		sc_write(dev, 0, 0xCC, 0x00000000);
		sc_write(dev, 0, BAR0_00DC, 0x00000000);
	}
	sc_write(dev, 0, BAR0_00D0, pulse);
	sc_write(dev, 0, BAR0_00D0, d0);

	if (dev->board == SC0710_BOARD_ELGATEO_4KP)
		sc_write(dev, 0, 0xEC, 0x00000001);

	/* The Cam Link Pro frames its stream in software and is left alone. */
	if (dev->board != SC0710_BOARD_ELGATO_CAMLINK_PRO &&
	    (dev->pipeline_last_d0 != d0 || dev->pipeline_last_c8 != c8))
		msleep(SC0710_PIPELINE_SETTLE_MS);
	dev->pipeline_last_d0 = d0;
	dev->pipeline_last_c8 = c8;
}

int sc0710_dma_channels_start(struct sc0710_dev *dev)
{
	int i, ret;

	printk(KERN_DEBUG "%s()\n", __func__);

	/* Bail before touching the pipeline if any enabled channel can't start
	 * (ring missing after a failed resize): GO must never be set over a
	 * channel whose descriptor pointer would be 0. */
	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		if (!dev->channel[i].enabled)
			continue;
		ret = sc0710_dma_channel_start_prep(&dev->channel[i]);
		if (ret < 0) {
			printk(KERN_ERR "%s: channel %d start prep failed (%d), aborting session start\n",
				dev->name, i, ret);
			return ret;
		}
	}

	sc0710_program_pipeline_regs(dev);

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		if (!dev->channel[i].enabled)
			continue;
		ret = sc0710_dma_channel_start(&dev->channel[i]);
	}

	/* GO last, once the XDMA engines are running, matching the session
	 * template observed in every traced vendor-driver start (stop ->
	 * rebuild -> program -> run engines -> GO) so frames can't flow into a
	 * stopped engine. */
	sc_set(dev, 0, BAR0_00D0, 0x0001);

	if (dev->board == SC0710_BOARD_ELGATEO_4KP)
		sc0710_4kp_wait_pipeline(dev);

	return 0;
}

/* Align the running DMA engines with who actually wants them:
 *  - video: a V4L2 client is streaming (streaming_refcount > 0) and a signal
 *    is present (dev->fmt).
 *  - audio: an ALSA client holds the session (audio_users > 0; always for
 *    Cam Link Pro, opt-in with keep_audio_alive on older cards), or the video
 *    session is up. The second term preserves the older cards' coupled path.
 * Either user keeps the shared FPGA GO bit asserted. Caller holds
 * kthread_dma_lock; may sleep (start_prep).
 */
int sc0710_dma_sync_session(struct sc0710_dev *dev)
{
	struct sc0710_dma_channel *vch = NULL;
	struct sc0710_dma_channel *ach = NULL;
	bool want_video = false;
	bool alsa_hold = atomic_read(&dev->audio_users) > 0;
	bool need_video_dma, want_audio;
	bool any_running = false;
	int i, ret;

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		struct sc0710_dma_channel *ch = &dev->channel[i];

		if (!ch->enabled)
			continue;
		if (ch->mediatype == CHTYPE_VIDEO) {
			vch = ch;
			if (atomic_read(&ch->streaming_refcount) > 0)
				want_video = true;
		} else if (ch->mediatype == CHTYPE_AUDIO) {
			ach = ch;
		}
		if (ch->state == STATE_RUNNING)
			any_running = true;
	}

	need_video_dma = want_video && READ_ONCE(dev->fmt) != NULL;
	want_audio = alsa_hold || need_video_dma;

	if (!need_video_dma && !want_audio) {
		if (any_running)
			sc0710_dma_channels_stop(dev);
		return 0;
	}

	/* Bring video buffers to the current resolution before (re)starting it. */
	if (need_video_dma && vch && vch->state != STATE_RUNNING) {
		ret = sc0710_dma_channels_resize(dev);
		if (ret < 0) {
			printk(KERN_ERR "%s: DMA resize failed during session sync (%d)\n",
				dev->name, ret);
			/* Still try to keep audio alive if that is all we need. */
			if (!alsa_hold)
				return ret;
			need_video_dma = false;
		}
	}

	/* Cam Link Pro: the FPGA only frame-aligns its output stream on a
	 * fresh pipeline GO. A video start joining a running audio-only
	 * session would arm its ring mid-stream and every frame would arrive
	 * vertically wrapped at a random line. Restart the whole session so
	 * video always begins at a frame boundary (one audible dropout on
	 * the audio side, same as a session start). */
	if (dev->board == SC0710_BOARD_ELGATO_CAMLINK_PRO &&
	    need_video_dma && vch && vch->state != STATE_RUNNING &&
	    any_running) {
		sc0710_dma_channels_stop(dev);
		any_running = false;
	}

	if (!any_running) {
		/* Cold start: prep only the channels we need, then GO. */
		if (need_video_dma) {
			ret = sc0710_dma_channel_start_prep(vch);
			if (ret < 0)
				return ret;
		}
		if (want_audio && ach) {
			ret = sc0710_dma_channel_start_prep(ach);
			if (ret < 0) {
				if (need_video_dma)
					sc0710_dma_channel_stop(vch);
				return ret;
			}
		}

		sc0710_program_pipeline_regs(dev);

		if (need_video_dma)
			sc0710_dma_channel_start(vch);
		if (want_audio && ach)
			sc0710_dma_channel_start(ach);

		sc_set(dev, 0, BAR0_00D0, 0x0001);
		if (dev->board == SC0710_BOARD_ELGATEO_4KP)
			sc0710_4kp_wait_pipeline(dev);
		return 0;
	}

	/* Session already up: add or drop individual channels. */
	if (need_video_dma && vch && vch->state != STATE_RUNNING) {
		ret = sc0710_dma_channel_start_prep(vch);
		if (ret < 0)
			return ret;
		sc0710_program_pipeline_regs(dev);
		sc0710_dma_channel_start(vch);
		sc_set(dev, 0, BAR0_00D0, 0x0001);
	} else if (!need_video_dma && vch && vch->state == STATE_RUNNING) {
		sc0710_dma_channel_stop(vch);
	}

	if (want_audio && ach && ach->state != STATE_RUNNING) {
		ret = sc0710_dma_channel_start_prep(ach);
		if (ret < 0)
			return ret;
		sc0710_dma_channel_start(ach);
		sc_set(dev, 0, BAR0_00D0, 0x0001);
	} else if (!want_audio && ach && ach->state == STATE_RUNNING) {
		sc0710_dma_channel_stop(ach);
	}

	return 0;
}

/* Check each dma channel. If writeback metadata suggests a transfer
 * has completed, process it and hand the audio/video to linux
 * subsystems. Returns the number of chain completions consumed.
 */
int sc0710_dma_channels_service(struct sc0710_dev *dev)
{
	int i, ret, consumed = 0;

	for (i = 0; i < SC0710_MAX_CHANNELS; i++) {
		if (!dev->channel[i].enabled)
			continue;
		ret = sc0710_dma_channel_service(&dev->channel[i]);
		if (ret > 0)
			consumed += ret;
	}

	return consumed;
}
