package org.hibyos.install.core

import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Before
import org.junit.Test
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.GZIPOutputStream

/**
 * The players table (tools/models.json), what a .upt file is (model, version, official or
 * not), which player is connected, and the optional ByOS kernel: on made-up data only.
 */
class ModelsTest {
    private lateinit var dir: File

    @Before
    fun setUp() {
        dir = TestUtil.tempDir("models-" + System.nanoTime())
    }

    @After
    fun tearDown() {
        dir.deleteRecursively()
    }

    /** tools/models.json of this repository. */
    private val repoTable: File by lazy {
        var d: File? = File(".").absoluteFile
        while (d != null && !File(d, "tools/models.json").isFile) d = d.parentFile
        File(d ?: throw AssertionError("tools/models.json not found above ${File(".").absolutePath}"), "tools/models.json")
    }

    private fun table(text: String) = ModelTable.parse(Json.arr(Json.obj(Json.parse(text))["models"]))

    private val real: ModelTable by lazy { table(repoTable.readText()) }

    // ---------------------------------------------------------------- the table

    @Test
    fun theRepositoryTableHasTheR3iiAndTheR1ComingSoon() {
        val r3 = real.byId("r3ii_2025")!!
        assertTrue(r3.supported)
        assertEquals("HiBy R3 II (2025)", r3.name)
        assertEquals("HiBy R3 II (2025), official firmware v1.3 of 2 March 2026", r3.stock.label)
        assertEquals("1.3", r3.stock.version)
        assertEquals("0d16d09c1458dd2f2cdaf38d0047917a", r3.stock.md5)
        assertEquals(46759936L, r3.stock.size)
        assertEquals("r3ii_2025.upt", r3.outName)
        assertTrue(r3.stock.page!!.startsWith("https://store.hiby.com/"))
        assertEquals(5242880L, r3.kernelPartition)
        assertEquals("none", r3.recovery)
        val r1 = real.byId("r1")!!
        assertFalse(r1.supported)
        // measured on HiBy's own r1.upt V2.0; the R1 stays "coming soon" until ByOS for it is released
        assertEquals("c9577de224859fc76272ca340ed6eb82", r1.stock.md5)
        assertEquals("0fec88bb3ad0baa55a703e4e2b1038560d4a526f0dd024d2ed037f1560ed09f9", r1.stock.sha256)
        assertEquals(44255232L, r1.stock.size)
        assertEquals("2.0", r1.stock.version)
        assertEquals("r1.upt", r1.outName)
        assertEquals("vol_up", r1.recovery)
        assertEquals(r3, real.match(ModelTable.WEB_HOSTNAME, "R3II_2025\n"))
        assertEquals(r1, real.match(ModelTable.CONFIG_DEVICE, "R1"))
        assertNull(real.match(ModelTable.WEB_HOSTNAME, ""))
        assertNull(real.match(ModelTable.WEB_HOSTNAME, "R6"))
    }

    private fun rejected(text: String, why: String) {
        try {
            table(text)
            fail("accepted: $why")
        } catch (e: BundleException) {
            // expected
        }
    }

    @Test
    fun aTableWithMistakesIsRefused() {
        val ok = """{"id":"a","name":"A","supported":false,"identify":{"web_hostname":"A"}}"""
        rejected("""{"models":[$ok,$ok]}""", "the same id twice")
        rejected("""{"models":[{"id":"a","name":"A","supported":true,"stock":{"label":"x","version":"1"}}]}""",
            "a supported player without its firmware checksums")
        rejected("""{"models":[$ok,{"id":"b","name":"B","supported":false,"identify":{"web_hostname":"A"}}]}""",
            "two players with the same name")
        rejected("""{"models":[{"id":"a","name":"A","supported":false,"identify":{"cpu":"x"}}]}""", "an unknown way to identify")
        rejected("""{"models":[{"id":"A B","name":"A","supported":false}]}""", "a bad id")
        rejected("""{"models":[]}""", "no player")
        rejected("""{"models":[{"id":"a","name":"A","supported":"yes"}]}""", "supported not a boolean")
    }

    // ---------------------------------------------------------------- what a .upt is

    private fun rootfsWith(files: Map<String, String>): ByteArray {
        val img = SquashImage(ArraySource(Synthetic.rootfs))
        val root = img.readTree()
        for ((path, text) in files) {
            var n = root
            val parts = path.split('/')
            for (p in parts.dropLast(1)) n = n.children!!.getOrPut(nameKey(p)) { Inode(Kind.DIR, 493, 0, 0, img.mtime) }
            n.children!![nameKey(parts.last())] = Inode(Kind.FILE, 420, 0, 0, img.mtime).apply { setData(text.toByteArray()) }
        }
        val sink = ArraySink()
        SquashWriter.write(root, img, sink)
        val raw = sink.toByteArray()
        return raw.copyOf((raw.size + 4095) / 4096 * 4096)
    }

    /** A made-up firmware of [web] (usr/share/web/hostname) at config.json "version" [version]. */
    private fun upt(name: String, web: String, device: String, version: String, byos: Boolean = false,
                    damage: ((MutableList<IsoInput>) -> Unit)? = null): File {
        val files = linkedMapOf("usr/share/web/hostname" to "$web\n",
            "usr/resource/config.json" to """{"company":"HiBy","device":"$device","version":"$version","vid":"0x32BB"}""")
        if (byos) files["etc/hibymod_build"] = "0123\n"
        return Synthetic.firmware(File(dir, name), rootfsWith(files), damage = damage)
    }

    private fun verdict(f: File, want: String?, t: ModelTable = real) = FirmwareCheck.check(FirmwareCheck.identify(f, t), t, want)

    @Test
    fun aFileOfTheR3iiThatIsNotHibysOriginalIsModified() {
        val v = verdict(upt("r3.upt", "R3II_2025", "R3II_2025", "1.3"), null)
        assertEquals("r3ii_2025", v.identity.model)
        assertEquals("1.3", v.identity.version)
        assertEquals(FirmwareProblem.MODIFIED, v.problem)
        assertEquals(FirmwareProblem.MODIFIED, verdict(upt("r3b.upt", "R3II_2025", "R3II_2025", "1.3"), "r3ii_2025").problem)
    }

    @Test
    fun anotherVersionOfTheR3iiIsTheWrongVersion() {
        val v = verdict(upt("r3-12.upt", "R3II_2025", "R3II_2025", "1.2"), "r3ii_2025")
        assertEquals(FirmwareProblem.WRONG_VERSION, v.problem)
        assertEquals("1.2", v.identity.version)
        assertEquals("r3ii_2025", v.fileModel?.id)
    }

    @Test
    fun aByosBuildIsNotTheOfficialFile() {
        val v = verdict(upt("byos.upt", "R3II_2025", "R3II_2025", "1.3", byos = true), null)
        assertTrue(v.identity.byos)
        assertEquals(FirmwareProblem.BYOS_BUILD, v.problem)
    }

    @Test
    fun anR1FileIsComingSoonOrTheWrongPlayer() {
        val f = upt("r1.upt", "R1", "R1", "1.6")
        assertEquals("r1", FirmwareCheck.identify(f, real).model)
        assertEquals(FirmwareProblem.MODEL_NOT_SUPPORTED, verdict(f, null).problem)
        assertEquals(FirmwareProblem.WRONG_MODEL, verdict(f, "r3ii_2025").problem)
        assertEquals(FirmwareProblem.MODEL_NOT_SUPPORTED, verdict(f, "r1").problem)
    }

    @Test
    fun theOfficialFileIsAcceptedOnlyForItsOwnPlayer() {
        val f = upt("official.upt", "R3II_2025", "R3II_2025", "1.3")
        val id = Patcher.identify(f)
        // the same table, with this made-up file as the R3 II's official firmware
        val t = table(repoTable.readText().replace("0d16d09c1458dd2f2cdaf38d0047917a", id.md5)
            .replace("764f0c6724675d4c0009c065576fd8a5d21564396f531a1440f261d46dd8b81a", id.sha256)
            .replace("\"size\": 46759936", "\"size\": ${id.size}"))
        val ok = verdict(f, null, t)
        assertNull(ok.problem)
        assertEquals("r3ii_2025", ok.fileModel?.id)
        assertNull(verdict(f, "r3ii_2025", t).problem)
        assertEquals(FirmwareProblem.WRONG_MODEL, verdict(f, "r1", t).problem)
    }

    @Test
    fun damagedNotAFirmwareAndUnknownPlayers() {
        val damaged = upt("damaged.upt", "R3II_2025", "R3II_2025", "1.3") { files ->
            val i = files.indexOfFirst { it.path.startsWith("ota_v0/rootfs.squashfs.0001.") }
            val d = ByteArray(files[i].data.size.toInt()).also { files[i].data.read(0, it, 0, it.size) }
            d[100] = (d[100] + 1).toByte()
            files[i] = IsoInput(files[i].path, ArraySource(d))
        }
        assertEquals(FirmwareIdentity.Container.DAMAGED, FirmwareCheck.identify(damaged, real).container)
        assertEquals(FirmwareProblem.DAMAGED, verdict(damaged, null).problem)

        val text = File(dir, "notes.upt").apply { writeText("not a firmware at all\n".repeat(100)) }
        assertEquals(FirmwareProblem.NOT_FIRMWARE, verdict(text, "r3ii_2025").problem)
        val random = File(dir, "random.upt").apply { writeBytes(TestData.gen("random", 5, 300000)) }
        assertEquals(FirmwareProblem.NOT_FIRMWARE, verdict(random, null).problem)

        assertEquals(FirmwareProblem.UNKNOWN_MODEL, verdict(upt("r6.upt", "R6", "R6PRO", "2.0"), null).problem)
        // two files of the firmware that name different players: not guessed
        assertEquals(FirmwareProblem.UNKNOWN_MODEL, verdict(upt("mixed.upt", "R1", "R3II_2025", "1.3"), null).problem)
    }

    // ---------------------------------------------------------------- which player is connected

    private val r3Adb = "@@BYOS@@ /usr/share/web/hostname\r\nR3II_2025\r\n\r\n@@BYOS@@ /usr/resource/hostname\r\nHiBy R3II\r\n" +
        "@@BYOS@@ /usr/resource/config.json\r\n{\"company\":\"HiBy\",\"device\":\"R3II_2025\",\"version\":\"1.3\"}\r\n" +
        "@@BYOS@@ /etc/hibymod_build\r\n0123456789abcdef\r\nkernel=byos 4.4.94+ (byos@k4) #1 sha256=00\r\n@@BYOS@@ end\r\n"
    private val r1Adb = "@@BYOS@@ /usr/share/web/hostname\nR1\n@@BYOS@@ /usr/resource/hostname\nHiBy R1\n" +
        "@@BYOS@@ /usr/resource/config.json\n{\"device\": \"R1\", \"version\": \"1.6\"}\n@@BYOS@@ /etc/hibymod_build\n\n@@BYOS@@ end\n"

    @Test
    fun adbFilesTellTheTwoPlayersApart() {
        val p3 = AdbProbe.parse(r3Adb)
        assertEquals("R3II_2025", p3.webHostname)
        assertEquals("HiBy R3II", p3.resourceHostname)
        assertEquals("R3II_2025", p3.configDevice)
        assertEquals("1.3", p3.configVersion)
        assertTrue(p3.byosBuild!!.contains("kernel=byos"))
        val d3 = ModelDetect.decide(ModelDetect.fromAdb(p3, real), null)
        assertEquals("r3ii_2025", d3.model)
        assertFalse(d3.ask)
        assertEquals(listOf(ModelDetect.Source.ADB), d3.sources)

        val p1 = AdbProbe.parse(r1Adb)
        assertNull(p1.byosBuild)
        assertEquals("r1", ModelDetect.decide(ModelDetect.fromAdb(p1, real), null).model)

        // nothing readable (no adb shell, other device): ask
        val none = ModelDetect.decide(ModelDetect.fromAdb(AdbProbe.parse(""), real), null)
        assertNull(none.model)
        assertTrue(none.ask)
        assertFalse(none.conflict)
    }

    @Test
    fun usbStorageModeNamesNoPlayerButAudioModeDoes() {
        assertEquals("r3ii_2025", ModelDetect.fromUsb(0x32BB, "R3II_2025", audio = true, table = real)!!.model)
        assertEquals("r1", ModelDetect.fromUsb(0x32BB, "R1", audio = true, table = real)!!.model)
        // the stock storage gadget says "R1" on the R3 II too: never taken for a model
        val storage = ModelDetect.fromUsb(0x32BB, "R1", audio = false, table = real)!!
        assertNull(storage.model)
        assertNull(ModelDetect.fromUsb(0x18D1, "R3II_2025", audio = true, table = real))
        val d = ModelDetect.decide(listOf(storage), null)
        assertNull(d.model)
        assertTrue(d.ask)
    }

    @Test
    fun disagreementsAreNeverDecidedAndTheUsersChoiceIsKeptButQuestioned() {
        val wifiR3 = ModelDetect.fromWifi("R3II_2025", real)!!
        val fileR1 = ModelDetect.fromFile(FirmwareIdentity(1, "", "", FirmwareIdentity.Container.UPT, "r1", "R1"))!!
        val both = ModelDetect.decide(listOf(wifiR3, fileR1), null)
        assertNull(both.model)
        assertTrue(both.conflict)
        assertTrue(both.ask)

        val agree = ModelDetect.decide(listOf(wifiR3, ModelDetect.fromUsb(0x32BB, "R3II_2025", true, real)!!), null)
        assertEquals("r3ii_2025", agree.model)
        assertFalse(agree.ask)
        assertEquals(listOf(ModelDetect.Source.WIFI, ModelDetect.Source.USB), agree.sources)

        val chosen = ModelDetect.decide(listOf(wifiR3), "r3ii_2025")
        assertEquals("r3ii_2025", chosen.model)
        assertTrue(chosen.manual)
        assertFalse(chosen.ask)

        val wrong = ModelDetect.decide(listOf(fileR1), "r3ii_2025")
        assertEquals("r3ii_2025", wrong.model)           // the user's choice stays...
        assertEquals("r1", wrong.detected)               // ...but what was seen is shown
        assertTrue(wrong.conflict)
        assertTrue(wrong.ask)

        val nothing = ModelDetect.decide(emptyList(), "r1")
        assertEquals("r1", nothing.model)
        assertFalse(nothing.ask)
        assertNull(ModelDetect.fromWifi(null, real))
        assertNull(ModelDetect.fromWifi("192.168.1.20", real)!!.model)
    }

    // ---------------------------------------------------------------- bundles

    private fun r3Models(md5: String, sha: String, size: Long, partition: Long = 5242880) =
        repoTable.readText().replace("0d16d09c1458dd2f2cdaf38d0047917a", md5)
            .replace("764f0c6724675d4c0009c065576fd8a5d21564396f531a1440f261d46dd8b81a", sha)
            .replace("\"size\": 46759936", "\"size\": $size")
            .replace(Regex("\"partition_size\": 5242880,(\\s+)\"dtb\"")) { "\"partition_size\": $partition,${it.groupValues[1]}\"dtb\"" }
            // the made-up stock kernels carry a made-up device tree
            .replace("\"size\": 15833", "\"size\": ${fakeDtb.size}").replace("e5c1217c3bc7b517bf1152d2bf4b36f0", md5Hex(fakeDtb))
            .replace("8e99b1a2a0b18c18ba4bfd7240689c570a629e665147249ac2d2095974b33751", sha256Hex(fakeDtb))
            .let { Json.write(Json.obj(Json.parse(it))["models"]) }

    @Test
    fun bundlesWithAndWithoutTheTable() {
        val fw = Synthetic.firmware(File(dir, "fw.upt"))
        val id = Patcher.identify(fw)
        val legacy = Bundle.open(Synthetic.bundle(File(dir, "legacy.zip"), Synthetic.BundleSpec(firmwareMd5 = id.md5)))
        legacy.use {
            assertEquals("r3ii_2025", it.model.id)
            assertEquals(1, it.models.models.size)
            assertTrue(it.kernels.isEmpty())
        }
        val s = Synthetic.BundleSpec(firmwareMd5 = id.md5, firmwareSha256 = id.sha256, firmwareSize = id.size,
            extra = ""","model":"r3ii_2025","models":${r3Models(id.md5, id.sha256, id.size)}""")
        Bundle.open(Synthetic.bundle(File(dir, "table.zip"), s)).use {
            assertEquals(listOf("r3ii_2025", "r1"), it.models.models.map { m -> m.id })
            assertFalse(it.models.byId("r1")!!.supported)
        }
        // a bundle whose firmware is not the one its table names for its player is refused
        val bad = Synthetic.BundleSpec(firmwareMd5 = id.md5, extra = ""","model":"r3ii_2025","models":${r3Models("0".repeat(32), "0".repeat(64), 1)}""")
        try {
            Bundle.open(Synthetic.bundle(File(dir, "bad.zip"), bad)).close()
            fail("a bundle that contradicts its own table was opened")
        } catch (e: BundleException) {
            assertTrue(e.message, e.message!!.contains("official firmware"))
        }
        val r1 = Synthetic.BundleSpec(firmwareMd5 = id.md5, extra = ""","model":"r1","models":${r3Models(id.md5, id.sha256, id.size)}""")
        try {
            Bundle.open(Synthetic.bundle(File(dir, "r1.zip"), r1)).close()
            fail("a bundle for a player that is not supported was opened")
        } catch (e: BundleException) {
            // expected
        }
    }

    // ---------------------------------------------------------------- the optional ByOS kernel

    private fun gzip(b: ByteArray): ByteArray = ByteArrayOutputStream().also { o -> GZIPOutputStream(o).use { it.write(b) } }.toByteArray()

    /** gzip as os/kernel44/tools/dtb_slot.py makes it: deflate, full flush, a final stored block of zeros. */
    private fun slotGzip(b: ByteArray): ByteArray {
        val d = java.util.zip.Deflater(9, true)
        d.setInput(b)
        val o = ByteArrayOutputStream()
        val buf = ByteArray(1 shl 16)
        while (true) {
            val n = d.deflate(buf, 0, buf.size, java.util.zip.Deflater.FULL_FLUSH)
            o.write(buf, 0, n)
            if (n < buf.size) break
        }
        d.end()
        val raw = b + ByteArray(KernelImage.SLOT)
        val crc = java.util.zip.CRC32().apply { update(raw) }.value
        fun le(v: Long) = byteArrayOf(v.toByte(), (v shr 8).toByte(), (v shr 16).toByte(), (v shr 24).toByte())
        return byteArrayOf(0x1f, 0x8b.toByte(), 8, 0, 0, 0, 0, 0, 2, 3) + o.toByteArray() +
            byteArrayOf(1, 0, 0x80.toByte(), 0xff.toByte(), 0x7f) + ByteArray(KernelImage.SLOT) + le(crc) + le(raw.size.toLong())
    }

    /** A made-up device tree: FDT magic and size, then text (no HiBy content). */
    private val fakeDtb: ByteArray by lazy {
        val t = ByteArray(2048)
        byteArrayOf(0xd0.toByte(), 0x0d, 0xfe.toByte(), 0xed.toByte(), 0, 0, 0x08, 0).copyInto(t)
        "a made-up device tree for the tests".toByteArray().copyInto(t, 64)
        t
    }

    /**
     * A made-up kernel image: zero "decompressor" + gzip'd text with a version line. A stock one
     * has a device tree inside its kernel; a ByOS one has none and ends with the empty slot.
     */
    private fun kernelImage(builder: String, load: Long = 0x80F00000L, dtbInside: Boolean = false, slot: Boolean = true): ByteArray {
        var body = TestData.gen("copies", 77, 120000) + "\nLinux version 4.4.94+ ($builder) (gcc version 7.2.0 (Ingenic test) ) #1 PREEMPT Thu Jan 1 00:00:00 UTC 2026\n".toByteArray() +
            TestData.gen("text", 78, 50000)
        if (dtbInside) body += ByteArray(8) + fakeDtb + TestData.gen("text", 79, 3000)
        return KernelImage.wrap(ByteArray(0x200) + if (slot) slotGzip(body) else gzip(body), load = load)
    }

    private val stockKernel by lazy { kernelImage("zcz@androidserver3", dtbInside = true, slot = false) }
    private val byosKernel by lazy { kernelImage("byos@k4") }

    @Test
    fun theUsersDeviceTreeGoesWhereTheKernelLooks() {
        val dtb = KernelImage.stockDtb(stockKernel)
        assertArrayEquals(fakeDtb, dtb)
        KernelImage.checkDtb(dtb, DtbSpec(fakeDtb.size.toLong(), md5Hex(fakeDtb), sha256Hex(fakeDtb)))
        for (bad in listOf(DtbSpec(fakeDtb.size.toLong(), "0".repeat(32), sha256Hex(fakeDtb)), null)) {
            try {
                KernelImage.checkDtb(dtb, bad)
                fail("an unknown device tree was accepted")
            } catch (e: KernelException) {
                // expected
            }
        }
        try {
            KernelImage.stockDtb(byosKernel)
            fail("a device tree was found in the published ByOS kernel")
        } catch (e: KernelException) {
            // expected: it carries none
        }
        val g = KernelImage.graft(byosKernel, dtb)
        assertEquals(byosKernel.size, g.size)                       // same size, same loader
        val raw = KernelImage.inflate(g).raw
        assertArrayEquals(fakeDtb, raw.copyOfRange(raw.size - KernelImage.SLOT, raw.size - KernelImage.SLOT + fakeDtb.size))
        KernelImage.verifyGrafted(g, dtb)
        // only the slot, the gzip CRC and the uImage CRCs changed
        val changed = g.indices.filter { g[it] != byosKernel[it] }
        val z = KernelImage.inflate(byosKernel)
        assertTrue(changed.all { it in 4 until 8 || it in 24 until 28 || it in (z.end - KernelImage.SLOT) until z.end + 4 })
        try {
            KernelImage.published(g)
            fail("an image with a device tree was taken for a publishable one")
        } catch (e: KernelException) {
            // expected
        }
    }
    @Test
    fun theKernelImageIsCheckedBeforeUse() {
        val k = KernelImage.check(byosKernel, stockKernel, 5242880)
        assertEquals("4.4.94+", k.release)
        assertEquals("byos@k4", k.builder)
        assertEquals("#1 PREEMPT Thu Jan 1 00:00:00 UTC 2026", k.build)
        assertEquals("kernel=byos 4.4.94+ (byos@k4) #1 PREEMPT Thu Jan 1 00:00:00 UTC 2026 sha256=${sha256Hex(byosKernel)}", k.record)

        fun refused(data: ByteArray, partition: Long? = 5242880, why: String) {
            try {
                KernelImage.check(data, stockKernel, partition)
                fail("accepted: $why")
            } catch (e: KernelException) {
                // expected
            }
        }
        refused(stockKernel, why = "HiBy's own kernel is not a ByOS kernel")
        refused(byosKernel, partition = byosKernel.size - 1L, why = "too big for the partition")
        refused(byosKernel, partition = null, why = "unknown partition")
        refused(byosKernel.copyOf().also { it[5000] = (it[5000] + 1).toByte() }, why = "damaged data")
        refused(byosKernel.copyOf().also { it[40] = 'X'.code.toByte() }, why = "damaged header")
        refused(kernelImage("byos@k4", load = 0x80010000L), why = "another load address")
        refused(byosKernel.copyOf(byosKernel.size - 10), why = "cut short")
        refused(TestData.gen("random", 3, 5000), why = "not a uImage")
        refused(kernelImage("byos@k4", dtbInside = true), why = "a ByOS kernel with a device tree inside")
        refused(kernelImage("byos@k4", slot = false), why = "a ByOS kernel without the device-tree slot")
    }

    @Test
    fun patchingWithTheByosKernel() {
        val fw = Synthetic.firmware(File(dir, "in/fw.upt"), kernel = stockKernel)
        val id = Patcher.identify(fw)
        val s = Synthetic.BundleSpec(firmwareMd5 = id.md5, firmwareSha256 = id.sha256, firmwareSize = id.size,
            extra = ""","model":"r3ii_2025","models":${r3Models(id.md5, id.sha256, id.size)},""" +
                """"kernels":[{"model":"r3ii_2025","path":"kernel/r3ii_2025/xImage","size":${byosKernel.size},"sha256":"${sha256Hex(byosKernel)}",""" +
                """"version":"Linux version 4.4.94+ (byos@k4)","source":"https://github.com/Grohle/hibyos/tree/v9.9.9/os/kernel44"}]""")
        s.entries += "kernel/r3ii_2025/xImage" to byosKernel
        val out = File(dir, "out/test.upt")
        val tmp = File(dir, "tmp")
        Bundle.open(Synthetic.bundle(File(dir, "b.zip"), s)).use { b ->
            b.verifyAll()
            val bk = b.kernelFor("r3ii_2025")!!
            assertNull(b.kernelFor("r1"))
            assertArrayEquals(byosKernel, b.read(bk.file))
            assertEquals("https://github.com/Grohle/hibyos/tree/v9.9.9/os/kernel44", bk.source)

            // without the option: HiBy's kernel, one line in the build record
            val plain = Patcher.patch(fw, b, out, tmp, PatchOptions(buildId = "plain", epochSeconds = 1700000000, utcOffsetSeconds = 0))
            assertNull(plain.kernel)
            assertEquals(md5Hex(stockKernel), kernelOf(out).first)
            assertEquals("plain\n", fileOf(out, "etc/build"))

            val r = Patcher.patch(fw, b, out, tmp, PatchOptions(buildId = "kern", epochSeconds = 1700000000, utcOffsetSeconds = 0,
                kernel = b.read(bk.file)))
            assertNotNull(r.kernel)
            val (md5, size) = kernelOf(out)
            // our kernel with the device tree of this firmware put in
            assertEquals(md5Hex(KernelImage.graft(byosKernel, fakeDtb)), md5)
            assertTrue(r.kernel!!.record.endsWith(" dtb_md5=${md5Hex(fakeDtb)}"))
            assertEquals(byosKernel.size.toLong(), size)
            assertEquals("kern\n${r.kernel!!.record}\n", fileOf(out, "etc/build"))
            assertTrue(tmp.list().isNullOrEmpty())

            // HiBy's own kernel offered as "ours" is refused, nothing is written
            out.delete()
            try {
                Patcher.patch(fw, b, out, tmp, PatchOptions(buildId = "x", kernel = stockKernel))
                fail("HiBy's kernel was accepted as the ByOS kernel")
            } catch (e: PatchException) {
                assertEquals(PatchException.Reason.BUNDLE, e.reason)
                assertFalse(out.exists())
                assertFalse(File(out.path + ".part").exists())
            }
        }
        // a player whose kernel partition is too small for the image
        val small = Synthetic.BundleSpec(firmwareMd5 = id.md5, firmwareSha256 = id.sha256, firmwareSize = id.size,
            extra = ""","model":"r3ii_2025","models":${r3Models(id.md5, id.sha256, id.size, partition = 4096)}""")
        Bundle.open(Synthetic.bundle(File(dir, "small.zip"), small)).use { b ->
            try {
                Patcher.patch(fw, b, out, tmp, PatchOptions(buildId = "x", kernel = byosKernel))
                fail("a kernel bigger than the partition was accepted")
            } catch (e: PatchException) {
                assertTrue(e.message, e.message!!.contains("does not fit"))
            }
        }
    }

    /** md5 and size of the kernel image in the image list of [upt] (and its chunks match). */
    private fun kernelOf(upt: File): Pair<String, Long> = FileSource(upt).use { src ->
        val files = IsoReader.list(src)
        val e = files[Upt.UPDATE_IN]!!
        val k = Upt.parseUpdateIn(String(src.bytes(e.offset, e.size.toInt()))).first { it.type == "kernel" }
        val img = Upt.openImage(src, files, k.name, k.md5)
        assertEquals(k.size, img.size)
        k.md5 to k.size
    }

    private fun fileOf(upt: File, path: String): String = FileSource(upt).use { src ->
        val files = IsoReader.list(src)
        val e = files[Upt.UPDATE_IN]!!
        val r = Upt.parseUpdateIn(String(src.bytes(e.offset, e.size.toInt()))).first { it.type == "rootfs" }
        val img = SquashImage(Upt.openImage(src, files, r.name, r.md5))
        var n = img.readTree()
        for (p in path.split('/')) n = n.children!![nameKey(p)]!!
        String(img.readFile(n))
    }
}
