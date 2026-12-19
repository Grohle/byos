package org.hibyos.install.core

import java.io.ByteArrayOutputStream
import java.util.zip.CRC32
import java.util.zip.DataFormatException
import java.util.zip.Inflater

/**
 * The optional, experimental ByOS kernel (os/kernel44/build.sh, profile k4-cpufreq-nodtb): the
 * same rules as tools/byos_kernel.py, with the same bytes as result.
 *
 * The published image carries NO device tree (HiBy's DTB is not ours to distribute). It is a
 * U-Boot legacy uImage of Ingenic's zImage (loader + gzip'd vmlinux.bin); the gzip ends with one
 * final stored deflate block of [SLOT] zero bytes, which decompresses to exactly where the
 * kernel looks for a raw appended DTB. At patch time the DTB of the user's own stock kernel is
 * written into that block in place and the gzip CRC32 and the uImage CRCs are recomputed.
 */
class KernelException(message: String) : Exception(message)

class KernelInfo(
    val size: Long, val sha256: String, val version: String, val release: String, val builder: String, val build: String,
    /** MD5 of the device tree put in from the user's firmware (null before the graft). */
    val dtbMd5: String? = null,
) {
    /** The line etc/hibymod_build gets (tools/byos_kernel.py record_line). */
    val record: String
        get() = "kernel=byos $release ($builder) $build sha256=$sha256" + (dtbMd5?.let { " dtb_md5=$it" } ?: "")

    fun withDtb(md5: String) = KernelInfo(size, sha256, version, release, builder, build, md5)
}

/** A device tree the table knows for a player (tools/models.json kernel.dtb). */
class DtbSpec(val size: Long, val md5: String, val sha256: String)

object KernelImage {
    const val MAGIC = 0x27051956L
    private const val HEADER = 64
    const val MARK = "Linux version 4.4.94+ (byos@"
    const val SLOT = 32768
    private val STORED = byteArrayOf(0x01, 0x00, 0x80.toByte(), 0xFF.toByte(), 0x7F)  // BFINAL stored, LEN 32768, NLEN
    private val FDT = byteArrayOf(0xd0.toByte(), 0x0d, 0xfe.toByte(), 0xed.toByte())
    private val LINE = Regex("^Linux version (\\S+) \\(([^)]*)\\) \\(.*\\) (#\\d+ .*)$")

    private fun be32(b: ByteArray, p: Int): Long =
        ((b[p].toLong() and 0xFF) shl 24) or ((b[p + 1].toLong() and 0xFF) shl 16) or ((b[p + 2].toLong() and 0xFF) shl 8) or (b[p + 3].toLong() and 0xFF)

    private fun le32(b: ByteArray, p: Int): Long =
        (b[p].toLong() and 0xFF) or ((b[p + 1].toLong() and 0xFF) shl 8) or ((b[p + 2].toLong() and 0xFF) shl 16) or ((b[p + 3].toLong() and 0xFF) shl 24)

    private fun putBe32(b: ByteArray, p: Int, v: Long) { b[p] = (v shr 24).toByte(); b[p + 1] = (v shr 16).toByte(); b[p + 2] = (v shr 8).toByte(); b[p + 3] = v.toByte() }
    private fun putLe32(b: ByteArray, p: Int, v: Long) { b[p] = v.toByte(); b[p + 1] = (v shr 8).toByte(); b[p + 2] = (v shr 16).toByte(); b[p + 3] = (v shr 24).toByte() }

    private fun crc(b: ByteArray, off: Int, len: Int): Long = CRC32().apply { update(b, off, len) }.value

    private fun indexOf(t: ByteArray, pat: ByteArray, from: Int = 0, until: Int = t.size): Int {
        outer@ for (i in from..until - pat.size) {
            for (j in pat.indices) if (t[i + j] != pat[j]) continue@outer
            return i
        }
        return -1
    }

    /** Header CRC, size field and data CRC of a uImage. */
    private fun crcOk(data: ByteArray) {
        if (data.size < HEADER) throw KernelException("the kernel image is too small")
        if (be32(data, 0) != MAGIC) throw KernelException("this is not a kernel image for HiBy's loader (no uImage header)")
        val hdr = data.copyOf(HEADER)
        for (i in 4 until 8) hdr[i] = 0
        if (crc(hdr, 0, HEADER) != be32(data, 4)) throw KernelException("the kernel image header is damaged (CRC)")
        if (be32(data, 12) != (data.size - HEADER).toLong()) throw KernelException("the kernel image is cut or padded")
        if (crc(data, HEADER, data.size - HEADER) != be32(data, 24)) throw KernelException("the kernel image is damaged (data CRC)")
    }

    /** The zImage's gzip: its start, the end of the deflate data, and the decompressed kernel. */
    class Inflated(val start: Int, val end: Int, val raw: ByteArray)

    fun inflate(data: ByteArray): Inflated {
        var g = -1
        for (i in HEADER until data.size - 2) {
            if (data[i] == 0x1f.toByte() && data[i + 1] == 0x8b.toByte() && data[i + 2] == 0x08.toByte()) { g = i; break }
        }
        if (g < 0 || data.size - g < 18) throw KernelException("the kernel image has no compressed kernel")
        val flg = data[g + 3].toInt() and 0xFF
        var p = g + 10
        if (flg and 4 != 0) p += 2 + ((data[p].toInt() and 0xFF) or ((data[p + 1].toInt() and 0xFF) shl 8))
        if (flg and 8 != 0) { while (p < data.size && data[p] != 0.toByte()) p++; p++ }
        if (flg and 16 != 0) { while (p < data.size && data[p] != 0.toByte()) p++; p++ }
        if (flg and 2 != 0) p += 2
        if (p >= data.size) throw KernelException("the kernel image has no compressed kernel")
        val inf = Inflater(true)
        try {
            inf.setInput(data, p, data.size - p)
            val out = ByteArrayOutputStream(16 shl 20)
            val buf = ByteArray(1 shl 16)
            while (!inf.finished()) {
                val n = try { inf.inflate(buf) } catch (e: DataFormatException) { throw KernelException("the compressed kernel is damaged") }
                if (n == 0 && (inf.needsInput() || inf.needsDictionary())) throw KernelException("the compressed kernel is cut short")
                out.write(buf, 0, n)
            }
            return Inflated(g, data.size - inf.remaining, out.toByteArray())
        } finally {
            inf.end()
        }
    }

    /** The "Linux version ..." line of a decompressed kernel, or null. */
    fun versionLine(raw: ByteArray): String? {
        for (key in listOf(MARK, "Linux version 4.")) {
            val i = indexOf(raw, key.toByteArray(Charsets.US_ASCII))
            if (i >= 0) {
                var e = i
                while (e < raw.size && raw[e] != '\n'.code.toByte() && raw[e] != 0.toByte()) e++
                return String(raw, i, e - i, Charsets.US_ASCII)
            }
        }
        return null
    }

    /** Offset of the device-tree slot in [data], or -1 when the image has none. */
    private fun slot(data: ByteArray, z: Inflated): Int {
        val s = z.end - SLOT
        if (s < 5 || z.raw.size < SLOT) return -1
        for (i in STORED.indices) if (data[s - 5 + i] != STORED[i]) return -1
        for (i in 0 until SLOT) if (data[s + i] != z.raw[z.raw.size - SLOT + i]) return -1
        return s
    }

    /** The version line of a publishable image: CRCs, our version, the empty slot, no FDT blob anywhere. */
    fun published(data: ByteArray): String {
        crcOk(data)
        val z = inflate(data)
        val line = versionLine(z.raw)
        if (line == null || !line.startsWith(MARK)) throw KernelException("this is not a ByOS kernel (its version string is ${line ?: "missing"})")
        val s = slot(data, z)
        if (s < 0) throw KernelException("this ByOS kernel has no device-tree slot (an image built with a device tree inside " +
            "is never used: the device tree comes from your own firmware)")
        for (i in s until z.end) if (data[i] != 0.toByte()) throw KernelException("this kernel image carries a device tree; a published ByOS kernel carries none")
        if (indexOf(data, FDT) >= 0 || indexOf(z.raw, FDT) >= 0) {
            throw KernelException("this kernel image carries a device tree; a published ByOS kernel carries none")
        }
        return line
    }

    /** Checks a published image [data] against the [stock] kernel of the .upt being patched and the player's [partition] size. */
    fun check(data: ByteArray, stock: ByteArray, partition: Long?): KernelInfo {
        crcOk(data)
        if (stock.size < HEADER) throw KernelException("the kernel image is too small")
        // load, entry; os, arch, type, comp; name: what HiBy's SPL loads, as in the stock image
        for ((what, range) in listOf("load address" to (16 until 24), "image type" to (28 until 32), "name" to (32 until 64))) {
            for (i in range) if (data[i] != stock[i]) throw KernelException("the kernel image is not made for this player's loader ($what)")
        }
        if (partition == null) throw KernelException("the size of this player's kernel partition is not known")
        if (data.size > partition) throw KernelException("the kernel image (${data.size} bytes) does not fit the kernel partition ($partition bytes)")
        val line = published(data)
        val m = LINE.matchEntire(line)
        return KernelInfo(data.size.toLong(), sha256Hex(data), line, m?.groupValues?.get(1) ?: "4.4.94+",
            m?.groupValues?.get(2) ?: "?", m?.groupValues?.get(3) ?: "?")
    }

    /** HiBy's device tree, from the user's own stock kernel image (built into its vmlinux). */
    fun stockDtb(stock: ByteArray): ByteArray {
        crcOk(stock)
        val raw = inflate(stock).raw
        var i = indexOf(raw, FDT)
        while (i >= 0) {
            val n = be32(raw, i + 4)
            if (n in 1001..SLOT.toLong() && i + n <= raw.size) return raw.copyOfRange(i, i + n.toInt())
            i = indexOf(raw, FDT, i + 1)
        }
        throw KernelException("no device tree in the stock kernel of this firmware")
    }

    /** The device tree must be the one the table names for the player. */
    fun checkDtb(dtb: ByteArray, known: DtbSpec?) {
        if (known == null) throw KernelException("the device tree of this player is not known")
        if (dtb.size < 8 || indexOf(dtb, FDT, 0, 4) != 0 || be32(dtb, 4) != dtb.size.toLong()) {
            throw KernelException("the device tree of the stock kernel is damaged")
        }
        if (dtb.size.toLong() != known.size || md5Hex(dtb) != known.md5 || sha256Hex(dtb) != known.sha256) {
            throw KernelException("the device tree of this firmware is not the one ByOS knows for this player")
        }
    }

    /** [data] with [dtb] in its device-tree slot; gzip CRC32 and uImage CRCs recomputed, then re-checked. */
    fun graft(data: ByteArray, dtb: ByteArray): ByteArray {
        if (dtb.size > SLOT) throw KernelException("the device tree does not fit the slot")
        val z = inflate(data)
        val s = slot(data, z)
        if (s < 0) throw KernelException("this kernel image has no device-tree slot")
        val out = data.copyOf()
        val fill = dtb.copyOf(SLOT)
        System.arraycopy(fill, 0, out, s, SLOT)
        val c = CRC32()
        c.update(z.raw, 0, z.raw.size - SLOT)
        c.update(fill, 0, SLOT)
        putLe32(out, z.end, c.value)
        putBe32(out, 24, crc(out, HEADER, out.size - HEADER))
        putBe32(out, 4, 0)
        putBe32(out, 4, crc(out, 0, HEADER))
        verifyGrafted(out, dtb)
        return out
    }

    /** Re-reads a grafted image: CRCs, the gzip CRC and size, the device tree where the kernel looks. */
    fun verifyGrafted(img: ByteArray, dtb: ByteArray) {
        crcOk(img)
        val z = inflate(img)
        if (le32(img, z.end) != crc(z.raw, 0, z.raw.size) || le32(img, z.end + 4) != (z.raw.size.toLong() and 0xFFFFFFFFL)) {
            throw KernelException("verify: the compressed kernel's CRC is wrong after the device tree was added")
        }
        val at = z.raw.size - SLOT
        for (i in dtb.indices) if (z.raw[at + i] != dtb[i]) throw KernelException("verify: the device tree is not where the kernel looks for it")
        for (i in at + dtb.size until z.raw.size) if (z.raw[i] != 0.toByte()) throw KernelException("verify: the device tree is not where the kernel looks for it")
    }

    /** A uImage around [payload] with [name] (tests and tools): header fields as HiBy's kernel. */
    fun wrap(payload: ByteArray, name: String = "Linux-4.4.94+", load: Long = 0x80F00000L): ByteArray {
        val h = ByteArray(HEADER)
        putBe32(h, 0, MAGIC); putBe32(h, 8, 1767225600L); putBe32(h, 12, payload.size.toLong()); putBe32(h, 16, load); putBe32(h, 20, load)
        putBe32(h, 24, crc(payload, 0, payload.size))
        h[28] = 5; h[29] = 5; h[30] = 2; h[31] = 0
        val nb = name.toByteArray(Charsets.US_ASCII)
        System.arraycopy(nb, 0, h, 32, minOf(nb.size, 31))
        putBe32(h, 4, crc(h, 0, HEADER))
        return h + payload
    }
}
