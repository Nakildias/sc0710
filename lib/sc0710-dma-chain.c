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

/* Each FPGA descriptor is 8xDWORD.
 * We're going to have 8 descriptors per channel, where
 * each descriptor is either a frame of video or a 'chunk' (TBD)
 * of audio.
 * The entire descriptor pagetable for a single channel will fit
 * inside a single page of memory.
 */

#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/init.h>

#include "sc0710.h"

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
#include <linux/unaligned.h>
#else
#include <asm/unaligned.h>
#endif

#define dprintk(level, fmt, arg...)\
        do { if (sc0710_debug_mode >= level)\
                printk(KERN_DEBUG "%s: " fmt, dev->name, ## arg);\
        } while (0)

/* memcpy for whole frames, in chunks with reschedule points between them so
 * it doesn't hog the CPU on a non-preemptible kernel. May sleep. */
void sc0710_copy_resched(void *dst, const void *src, size_t len)
{
	size_t n;

	for (; len; len -= n, dst += n, src += n) {
		n = min_t(size_t, len, SZ_256K);
		memcpy(dst, src, n);
		cond_resched();
	}
}

/* Copy the chain contents into a target buffer, don't overflow. May sleep.
 * Return numbers of bytes, or < 0 if overflow detected.
 */
int sc0710_dma_chain_dq_to_ptr(struct sc0710_dma_channel *ch, struct sc0710_dma_descriptor_chain *chain, u8 *dst, int dstlen)
{
	struct sc0710_dma_descriptor_chain_allocation *dca = &chain->allocations[0];
	int len = 0;
	int i;

	for (i = 0; i < chain->numAllocations; i++) {
		if (len + dca->buf_size <= dstlen) {
			sc0710_copy_resched(dst + len, dca->buf_cpu, dca->buf_size);
			len += dca->buf_size;
		} else {
			return -EOVERFLOW;
		}
		dca++;
	}

	return len;
}

/* Copy len bytes from the chain's allocations, continuing at (*idx, *off). */
static bool sc0710_dma_chain_read(struct sc0710_dma_descriptor_chain *chain,
	u32 *idx, u32 *off, u8 *dst, u32 len)
{
	while (len) {
		struct sc0710_dma_descriptor_chain_allocation *dca;
		u32 n;

		if (*idx >= chain->numAllocations)
			return false;
		dca = &chain->allocations[*idx];
		n = min(len, dca->buf_size - *off);
		memcpy(dst, (u8 *)dca->buf_cpu + *off, n);
		dst += n;
		len -= n;
		*off += n;
		if (*off == dca->buf_size) {
			(*idx)++;
			*off = 0;
		}
	}
	return true;
}

/* Regroup the wire's 10-bit 4:2:0 line triplets (luma, luma, CbCr per two
 * picture rows, each line width 16-bit words) into P010: the Y plane, then
 * the interleaved CbCr plane. dst must hold width * 3 * height bytes.
 * Returns the bytes written, or < 0 when the chain is short. */
int sc0710_dma_chain_dq_p010(struct sc0710_dma_descriptor_chain *chain,
	u8 *dst, u32 width, u32 height)
{
	u32 line = width * 2;
	u32 pair_y = 2 * line;
	u32 triplet = 3 * line;
	u8 *y = dst;
	u8 *uv = dst + (size_t)line * height;
	u32 idx = 0, off = 0;
	u32 g;

	for (g = 0; g < height / 2; g++) {
		if (idx < chain->numAllocations) {
			struct sc0710_dma_descriptor_chain_allocation *dca =
				&chain->allocations[idx];

			if (dca->buf_size - off >= triplet) {
				const u8 *src = (const u8 *)dca->buf_cpu + off;

				memcpy(y, src, pair_y);
				memcpy(uv, src + pair_y, line);
				off += triplet;
				if (off == dca->buf_size) {
					idx++;
					off = 0;
				}
				goto next;
			}
		}
		if (!sc0710_dma_chain_read(chain, &idx, &off, y, pair_y) ||
		    !sc0710_dma_chain_read(chain, &idx, &off, uv, line))
			return -EOVERFLOW;
next:
		y += pair_y;
		uv += line;
		if ((g & 31) == 31)
			cond_resched();
	}
	if (height & 1) {
		if (!sc0710_dma_chain_read(chain, &idx, &off, y, line))
			return -EOVERFLOW;
	}
	return (int)((size_t)line * (height + height / 2));
}

/* Unpack 5 packed 10-bit bytes (LSB-first) into 4 MSB-aligned 16-bit LE P010
 * samples (packed 10-bit wire format, BAR0 0x0520). */
static inline void sc0710_unpack_p010_quad(u8 *dst, const u8 *s)
{
	put_unaligned_le16((get_unaligned_le16(s + 0) << 6) & 0xFFC0, dst + 0);
	put_unaligned_le16((get_unaligned_le16(s + 1) << 4) & 0xFFC0, dst + 2);
	put_unaligned_le16((get_unaligned_le16(s + 2) << 2) & 0xFFC0, dst + 4);
	put_unaligned_le16( get_unaligned_le16(s + 3)       & 0xFFC0, dst + 6);
}

/* Unpack one packed 10-bit wire row ((width * 5) >> 2 bytes) directly from the
 * chain's SG allocations into width 16-bit LE words at dst, continuing at
 * (*idx, *off). Uses a 5-byte stack buffer only when a 5-byte group straddles
 * an allocation boundary. */
static bool sc0710_dma_chain_unpack_p010_row(
	struct sc0710_dma_descriptor_chain *chain,
	u32 *idx, u32 *off, u8 *dst, u32 width)
{
	u32 groups = width >> 2;

	while (groups) {
		struct sc0710_dma_descriptor_chain_allocation *dca;
		u32 avail, batch, k;

		if (*idx >= chain->numAllocations)
			return false;
		dca = &chain->allocations[*idx];
		avail = dca->buf_size - *off;
		if (avail >= 5) {
			const u8 *src = (const u8 *)dca->buf_cpu + *off;

			batch = min(groups, avail / 5);
			for (k = 0; k < batch; k++, src += 5, dst += 8)
				sc0710_unpack_p010_quad(dst, src);
			*off += batch * 5;
			groups -= batch;
			if (*off == dca->buf_size) {
				(*idx)++;
				*off = 0;
			}
		} else {
			u8 grp[5];

			if (!sc0710_dma_chain_read(chain, idx, off, grp, 5))
				return false;
			sc0710_unpack_p010_quad(dst, grp);
			dst += 8;
			groups--;
		}
	}
	return true;
}

/* Single-pass unpack of packed 10-bit mode 2 (BAR0 0x0520, (w*5/4)*(h*3/2)
 * bytes on the wire) straight from SG DMA allocations into planar P010:
 * Y plane followed by interleaved CbCr plane. dst must hold width * 3 * height
 * bytes. Returns bytes written, or < 0 on invalid width or short chain. */
int sc0710_dma_chain_dq_p010_packed(struct sc0710_dma_descriptor_chain *chain,
	u8 *dst, u32 width, u32 height)
{
	u32 line = width * 2;
	u8 *y = dst;
	u8 *uv = dst + (size_t)line * height;
	u32 idx = 0, off = 0;
	u32 g;

	if (width & 3)
		return -EINVAL;

	for (g = 0; g < height / 2; g++) {
		if (!sc0710_dma_chain_unpack_p010_row(chain, &idx, &off, y, width) ||
		    !sc0710_dma_chain_unpack_p010_row(chain, &idx, &off, y + line, width) ||
		    !sc0710_dma_chain_unpack_p010_row(chain, &idx, &off, uv, width))
			return -EOVERFLOW;
		y += 2 * line;
		uv += line;
		if ((g & 31) == 31)
			cond_resched();
	}
	if (height & 1) {
		if (!sc0710_dma_chain_unpack_p010_row(chain, &idx, &off, y, width))
			return -EOVERFLOW;
	}
	return (int)((size_t)line * (height + height / 2));
}

void sc0710_dma_chain_dump(struct sc0710_dma_channel *ch, struct sc0710_dma_descriptor_chain *chain, int nr)
{
	struct sc0710_dma_descriptor_chain_allocation *dca = &chain->allocations[0];
	struct sc0710_dma_descriptor *desc;
	int i;

	printk("               chain[%02d]  %p -- enabled %d total_transfer_size 0x%x numAllocations %d\n",
		nr,
		chain, chain->enabled, chain->total_transfer_size, chain->numAllocations);

	for (i = 0; i < chain->numAllocations; i++) {
		desc = dca->desc;
		printk("                          [%02d] enabled %d buf_size 0x%x buf_dma %llx buf_cpu %p  wbm: %p / %p\n",
			i,
			dca->enabled,
			dca->buf_size,
			dca->buf_dma,
			dca->buf_cpu,
			dca->wbm[0],
			dca->wbm[1]);
		printk("                               %08x %08x %08x %08x %08x %08x %08x %08x\n",
			desc->control,
			desc->lengthBytes,
			desc->src_l,
			desc->src_h,
			desc->dst_l,
			desc->dst_h,
			desc->next_l,
			desc->next_h);
		dca++;
	}
}

void sc0710_dma_chain_free(struct sc0710_dma_channel *ch, int nr)
{
	struct sc0710_dev *dev = ch->dev;
	struct sc0710_dma_descriptor_chain *chain = &ch->chains[nr];
	struct sc0710_dma_descriptor_chain_allocation *dca = &chain->allocations[0];
	int i;

	dprintk(1, "%s(ch#%d)\n", __func__, nr);

	chain->enabled = 0;

	for (i = 0; i < chain->numAllocations; i++) {
		if (dca->buf_cpu) {
			dma_free_coherent(&dev->pci->dev, dca->buf_size, dca->buf_cpu, dca->buf_dma);
			dca->buf_cpu = NULL;
			dca->buf_dma = 0;
		}
		dca++;
	}
	chain->numAllocations = 0;
}

int sc0710_dma_chain_alloc(struct sc0710_dma_channel *ch, int nr, int total_transfer_size)
{
	struct sc0710_dev *dev = ch->dev;
	struct sc0710_dma_descriptor_chain *chain = &ch->chains[nr];
	struct sc0710_dma_descriptor_chain_allocation *dca = &chain->allocations[0];
	int rem = total_transfer_size;
	int size;
	int segsize = 4 * 1048576;

	/* Zero-copy: split video chains finer. More (smaller) descriptors per
	 * chain keep a rewritten chain's ring slots beyond the device's
	 * descriptor read-ahead, and shrink the contiguous pieces a client
	 * buffer must provide to back a chain. */
	if (zero_copy && zc_split && ch->mediatype == CHTYPE_VIDEO) {
		u32 split = min_t(u32, zc_split, SC0710_MAX_CHAIN_DESCRIPTORS);

		segsize = ALIGN(DIV_ROUND_UP(total_transfer_size, split), 4096);
	}

	chain->enabled = 1;
	chain->total_transfer_size = total_transfer_size;
	chain->numAllocations = 0;

	/* First thing we should do is determine all of the allocations
	 * for the total transfer_size, build the segment sizes and alloc
	 * in the PCI DMA space.
	 */
	while (rem > 0) {
		/* Determine the size of this dma allocation segment. */
		if (rem > segsize)
			size = segsize;
		else
			size = rem;

		/* We can't fit the transfer in our statically allocated structs. */
		if (chain->numAllocations == SC0710_MAX_CHAIN_DESCRIPTORS)
			return -ENOMEM;

		dca->enabled = 1;
		dca->buf_size = size;
		/* GFP_KERNEL: every caller (probe, STREAMON, the kthreads) is
		 * sleepable process context. */
		dca->buf_cpu = dma_alloc_coherent(&dev->pci->dev, dca->buf_size, &dca->buf_dma, GFP_KERNEL);
		if (dca->buf_cpu == 0)
			return -ENOMEM;

		memset(dca->buf_cpu, 0, dca->buf_size);

		chain->numAllocations++;
		dca++;
		rem -= size;
	}
	return 0; /* Success */
}
