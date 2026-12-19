package org.hibyos.install.core

import java.io.File

/**
 * The players ByOS knows and the one official firmware a clean install of each starts from.
 * The table is tools/models.json, copied into bundle.json ("models") by tools/export_bundle.py;
 * the Patcher reads the same file (tools/byos_models.py). This file is its JVM twin: the
 * loader, what a .upt file is ([FirmwareIdentity]) and which player is connected ([ModelDetect]).
 */
class StockFirmware(
    val label: String?, val version: String?, val date: String?, val build: String?, val file: String?,
    val size: Long?, val md5: String?, val sha256: String?, val page: String?, val sources: List<String>,
)

class PlayerModel(
    val id: String,
    val name: String,
    /** False: shown as "coming soon", never offered for an install. */
    val supported: Boolean,
    val stock: StockFirmware,
    val outName: String?,
    /** Names the player's own files and USB descriptors give for this model (see [ModelTable.match]). */
    val identify: Map<String, String>,
    /** Size of the kernel partition (an optional ByOS kernel must fit it), or null when not known. */
    val kernelPartition: Long?,
    /** How HiBy's recovery starts on this player: "none" (no button combination) or "vol_up". */
    val recovery: String?,
    /** HiBy's device tree in this player's stock kernel, which the ByOS kernel gets at patch time. */
    val kernelDtb: DtbSpec? = null,
)

class ModelTable(val models: List<PlayerModel>) {
    fun byId(id: String?): PlayerModel? = models.firstOrNull { it.id == id }

    /** The model whose identify.[key] is exactly [value] (trimmed), or null. */
    fun match(key: String, value: String?): PlayerModel? {
        val v = value?.trim()?.takeIf { it.isNotEmpty() } ?: return null
        return models.firstOrNull { it.identify[key] == v }
    }

    companion object {
        const val WEB_HOSTNAME = "web_hostname"
        const val RESOURCE_HOSTNAME = "resource_hostname"
        const val CONFIG_DEVICE = "config_device"
        const val USB_AUDIO_PRODUCT = "usb_audio_product"
        private val KEYS = setOf(WEB_HOSTNAME, RESOURCE_HOSTNAME, CONFIG_DEVICE, USB_AUDIO_PRODUCT)

        /** Parses the "models" list of bundle.json (or of tools/models.json). */
        fun parse(list: List<Any?>): ModelTable {
            val seen = HashSet<String>()
            val models = list.map {
                val m = Json.obj(it)
                val id = Json.str(m, "id")
                if (!Regex("[a-z0-9_]{1,32}").matches(id) || !seen.add(id)) throw BundleException("bad player id in the ByOS files: $id")
                val supported = m["supported"] as? Boolean ?: throw BundleException("bad player in the ByOS files: $id")
                val s = m["stock"]?.let { Json.obj(it) } ?: emptyMap()
                fun opt(k: String) = Json.optStr(s, k)?.takeIf { it.isNotEmpty() }
                val stock = StockFirmware(opt("label"), opt("version"), opt("date"), opt("build"), opt("file"),
                    (s["size"] as? Long), opt("md5")?.lowercase(), opt("sha256")?.lowercase(),
                    opt("page")?.let { Bundle.httpsUrl(it) },
                    Json.arr(s["sources"] ?: emptyList<Any?>()).map { Bundle.httpsUrl(it as? String) })
                if (supported && (stock.label == null || stock.version == null || stock.file == null || stock.size == null ||
                        stock.md5 == null || stock.sha256 == null || stock.page == null ||
                        !Regex("[0-9a-f]{32}").matches(stock.md5) || !Regex("[0-9a-f]{64}").matches(stock.sha256))) {
                    throw BundleException("the ByOS files name the player $id as supported but not its official firmware")
                }
                val ident = (m["identify"]?.let { Json.obj(it) } ?: emptyMap()).mapValues { (k, v) ->
                    if (k !in KEYS) throw BundleException("bad player in the ByOS files: $id ($k)")
                    v as? String ?: throw BundleException("bad player in the ByOS files: $id ($k)")
                }
                val k = m["kernel"]?.let { Json.obj(it) } ?: emptyMap()
                val part = k["partition_size"] as? Long
                if (part != null && part <= 0) throw BundleException("bad player in the ByOS files: $id")
                val dtb = k["dtb"]?.let { d ->
                    val o = Json.obj(d)
                    val spec = DtbSpec(Json.long(o, "size"), Json.str(o, "md5").lowercase(), Json.str(o, "sha256").lowercase())
                    if (!Regex("[0-9a-f]{32}").matches(spec.md5) || !Regex("[0-9a-f]{64}").matches(spec.sha256)) {
                        throw BundleException("bad player in the ByOS files: $id (dtb)")
                    }
                    spec
                }
                PlayerModel(id, Json.str(m, "name"), supported, stock, Json.optStr(m, "out_name"), ident, part,
                    Json.optStr(k, "recovery"), dtb)
            }
            if (models.isEmpty()) throw BundleException("the ByOS files name no player")
            for (key in KEYS) {
                val vals = models.mapNotNull { it.identify[key] }
                if (vals.toSet().size != vals.size) throw BundleException("two players share the same $key in the ByOS files")
            }
            return ModelTable(models)
        }

        /** The table of a bundle that predates "models": only the player of its firmware, as the R3 II (2025). */
        fun legacy(fw: FirmwareSpec): ModelTable = ModelTable(listOf(PlayerModel("r3ii_2025", "HiBy R3 II (2025)", true,
            StockFirmware(fw.label, fw.version, null, fw.build, fw.fileName, fw.size, fw.md5, fw.sha256, fw.page, fw.sources),
            fw.fileName, mapOf(WEB_HOSTNAME to "R3II_2025", RESOURCE_HOSTNAME to "HiBy R3II", CONFIG_DEVICE to "R3II_2025",
                USB_AUDIO_PRODUCT to "R3II_2025"), 5L shl 20, "none")))
    }
}

/** What a .upt file is: read from its image list and from two small files of its root file system. */
class FirmwareIdentity(
    val size: Long, val md5: String, val sha256: String,
    /** UPT (a HiBy firmware container that checks out), NOT_UPT, or DAMAGED (an image fails its own md5). */
    val container: Container,
    /** The model the table names for what the file says it is, or null. */
    val model: String?,
    /** What its root file system says: usr/share/web/hostname, usr/resource/config.json "device" and "version". */
    val webHostname: String? = null, val configDevice: String? = null, val version: String? = null,
    /** It carries etc/hibymod_build: it was made by ByOS. */
    val byos: Boolean = false,
) {
    enum class Container { UPT, NOT_UPT, DAMAGED }
}

/** Why a file cannot start a clean install (the Python twin: tools/byos_models.py check()). */
enum class FirmwareProblem {
    NOT_FIRMWARE, DAMAGED, UNKNOWN_MODEL, WRONG_MODEL, MODEL_NOT_SUPPORTED, BYOS_BUILD, WRONG_VERSION, MODIFIED,
}

/** The verdict on a file for the player [want]: null [problem] means it is that player's official firmware. */
class FirmwareVerdict(val problem: FirmwareProblem?, val identity: FirmwareIdentity, val fileModel: PlayerModel?)

object FirmwareCheck {
    /**
     * Reads what the .upt [file] is (the whole file is read once for its checksums). Never
     * throws for a file that is not a firmware: that is [FirmwareIdentity.Container.NOT_UPT].
     */
    fun identify(file: File, table: ModelTable, cancelled: () -> Boolean = { false }, id: FirmwareId? = null): FirmwareIdentity {
        val h = id ?: Patcher.identify(file, cancelled)
        fun result(c: FirmwareIdentity.Container) = FirmwareIdentity(h.size, h.md5, h.sha256, c, null)
        FileSource(file).use { src ->
            val files = try { IsoReader.list(src) } catch (e: Exception) { return result(FirmwareIdentity.Container.NOT_UPT) }
            val ue = files[Upt.UPDATE_IN] ?: return result(FirmwareIdentity.Container.NOT_UPT)
            if (ue.size > 1 shl 20) return result(FirmwareIdentity.Container.NOT_UPT)
            val imgs = try { Upt.parseUpdateIn(String(src.bytes(ue.offset, ue.size.toInt()), Charsets.UTF_8)) } catch (e: Exception) {
                return result(FirmwareIdentity.Container.NOT_UPT)
            }
            val kern = imgs.firstOrNull { it.type == "kernel" } ?: return result(FirmwareIdentity.Container.NOT_UPT)
            val rfs = imgs.firstOrNull { it.type == "rootfs" } ?: return result(FirmwareIdentity.Container.NOT_UPT)
            val root: Inode
            val img: SquashImage
            try {
                val k = Upt.openImage(src, files, kern.name, kern.md5)
                if (k.size != kern.size) return result(FirmwareIdentity.Container.DAMAGED)
                val r = Upt.openImage(src, files, rfs.name, rfs.md5)
                if (r.size != rfs.size) return result(FirmwareIdentity.Container.DAMAGED)
                img = SquashImage(r)
                root = img.readTree()
            } catch (e: Exception) {
                return result(FirmwareIdentity.Container.DAMAGED)
            }
            fun small(path: String): String? {
                var n: Inode = root
                for (p in path.split('/')) n = n.children?.get(nameKey(p)) ?: return null
                if (n.kind != Kind.FILE || n.size > 65536) return null
                return try { String(n.data ?: img.readFile(n), Charsets.UTF_8) } catch (e: Exception) { null }
            }
            val web = small("usr/share/web/hostname")?.trim()
            val res = small("usr/resource/hostname")?.trim()
            val cfg = small("usr/resource/config.json")
            fun cfgValue(key: String) = cfg?.let { Regex("\"" + Regex.escape(key) + "\"\\s*:\\s*\"([^\"\\n]{1,64})\"").find(it)?.groupValues?.get(1) }
            val device = cfgValue("device")
            val found = listOfNotNull(table.match(ModelTable.WEB_HOSTNAME, web), table.match(ModelTable.CONFIG_DEVICE, device),
                table.match(ModelTable.RESOURCE_HOSTNAME, res)).map { it.id }.toSet()
            var byos = false
            root.children?.get(nameKey("etc"))?.children?.get(nameKey("hibymod_build"))?.let { byos = true }
            return FirmwareIdentity(h.size, h.md5, h.sha256, FirmwareIdentity.Container.UPT, found.singleOrNull(),
                web, device, cfgValue("version"), byos)
        }
    }

    /** True when [id] is exactly the official firmware of [m]. */
    fun isStock(id: FirmwareId, m: PlayerModel): Boolean =
        m.supported && id.md5 == m.stock.md5 && id.sha256 == m.stock.sha256 && id.size == m.stock.size

    /**
     * The verdict for a clean install of [want] (a model id; null: the file's own player) from
     * the file [id] describes. Same order of reasons as tools/byos_models.py.
     */
    fun check(id: FirmwareIdentity, table: ModelTable, want: String?): FirmwareVerdict {
        val fid = FirmwareId(id.size, id.md5, id.sha256)
        for (m in table.models) if (isStock(fid, m)) {
            return FirmwareVerdict(if (want != null && want != m.id) FirmwareProblem.WRONG_MODEL else null, id, m)
        }
        val problem = when {
            id.container == FirmwareIdentity.Container.NOT_UPT -> FirmwareProblem.NOT_FIRMWARE
            id.container == FirmwareIdentity.Container.DAMAGED -> FirmwareProblem.DAMAGED
            id.model == null -> FirmwareProblem.UNKNOWN_MODEL
            want != null && want != id.model -> FirmwareProblem.WRONG_MODEL
            table.byId(id.model)?.supported != true -> FirmwareProblem.MODEL_NOT_SUPPORTED
            id.byos -> FirmwareProblem.BYOS_BUILD
            id.version != null && id.version != table.byId(id.model)?.stock?.version -> FirmwareProblem.WRONG_VERSION
            else -> FirmwareProblem.MODIFIED
        }
        return FirmwareVerdict(problem, id, table.byId(id.model))
    }
}

/**
 * Which player is there, from everything the app can see. A signal names a model, or says it
 * saw a player that does not tell (USB storage mode: both models give the same name). The user's
 * own choice always wins, but a detection that disagrees with it is reported, and nothing is
 * ever decided when the signals disagree or there are none: then the app asks.
 */
object ModelDetect {
    enum class Source { FILE, WIFI, ADB, USB, BYOS }

    class Signal(val source: Source, val model: String?, val detail: String)

    class Decision(
        /** The player to build for, or null: ask. */
        val model: String?,
        /** The user chose it (not detected). */
        val manual: Boolean,
        /** What was detected and agrees on [detected], or null when nothing named a model. */
        val detected: String?,
        val sources: List<Source>,
        /** Two detections disagree, or a detection disagrees with the user's choice. */
        val conflict: Boolean,
    ) {
        val ask: Boolean get() = model == null || conflict
    }

    fun decide(signals: List<Signal>, manual: String?): Decision {
        val named = signals.filter { it.model != null }
        val models = named.map { it.model!! }.toSet()
        val detected = models.singleOrNull()
        val sources = named.map { it.source }.distinct()
        if (manual != null) {
            return Decision(manual, true, detected, sources, models.isNotEmpty() && models != setOf(manual))
        }
        return Decision(detected, false, detected, sources, models.size > 1)
    }

    /** What the player's files read over ADB say (see [AdbProbe]). */
    fun fromAdb(p: AdbProbe, table: ModelTable): List<Signal> = listOfNotNull(
        p.webHostname?.let { Signal(Source.ADB, table.match(ModelTable.WEB_HOSTNAME, it)?.id, "usr/share/web/hostname=$it") },
        p.resourceHostname?.let { Signal(Source.ADB, table.match(ModelTable.RESOURCE_HOSTNAME, it)?.id, "usr/resource/hostname=$it") },
        p.configDevice?.let { Signal(Source.ADB, table.match(ModelTable.CONFIG_DEVICE, it)?.id, "config.json device=$it") },
    )

    /**
     * A USB descriptor (Windows: the "bus reported device description"). In audio (DAC) mode the
     * product string is the model name of config.json; in storage mode both models say "R1",
     * so a storage-mode descriptor names no model.
     */
    fun fromUsb(vid: Int, product: String?, audio: Boolean, table: ModelTable): Signal? {
        if (vid != HIBY_VID) return null
        val p = product?.trim().orEmpty()
        return if (audio) Signal(Source.USB, table.match(ModelTable.USB_AUDIO_PRODUCT, p)?.id, "USB audio product=$p")
        else Signal(Source.USB, null, "USB storage product=$p (the same on every model)")
    }

    /** The name the player's own Wi-Fi transfer gives (GET /hostname: usr/share/web/hostname). */
    fun fromWifi(hostname: String?, table: ModelTable): Signal? =
        hostname?.let { Signal(Source.WIFI, table.match(ModelTable.WEB_HOSTNAME, it)?.id, "/hostname=$it") }

    fun fromFile(id: FirmwareIdentity): Signal? =
        if (id.container == FirmwareIdentity.Container.UPT) Signal(Source.FILE, id.model, "firmware file: ${id.webHostname ?: id.configDevice ?: "?"}") else null

    const val HIBY_VID = 0x32BB
}

/**
 * The model files of a player read over ADB with [COMMAND]: the parser is here so byos-cli and
 * the tests share it.
 */
class AdbProbe(val webHostname: String?, val resourceHostname: String?, val configDevice: String?, val configVersion: String?,
               val byosBuild: String?) {
    companion object {
        /** One shell line: each file between markers (cat of a missing file prints nothing). */
        const val COMMAND = "for f in /usr/share/web/hostname /usr/resource/hostname /usr/resource/config.json /etc/hibymod_build; " +
            "do echo \"@@BYOS@@ \$f\"; cat \"\$f\" 2>/dev/null; echo; done; echo '@@BYOS@@ end'"

        fun parse(out: String): AdbProbe {
            val parts = HashMap<String, StringBuilder>()
            var cur: StringBuilder? = null
            for (line in out.replace("\r", "").split('\n')) {
                if (line.startsWith("@@BYOS@@ ")) {
                    cur = StringBuilder().also { parts[line.removePrefix("@@BYOS@@ ").trim()] = it }
                    continue
                }
                cur?.append(line)?.append('\n')
            }
            fun get(p: String) = parts[p]?.toString()?.trim()?.takeIf { it.isNotEmpty() }
            val cfg = get("/usr/resource/config.json")
            fun cfgValue(key: String) = cfg?.let { Regex("\"" + Regex.escape(key) + "\"\\s*:\\s*\"([^\"\\n]{1,64})\"").find(it)?.groupValues?.get(1) }
            return AdbProbe(get("/usr/share/web/hostname"), get("/usr/resource/hostname"), cfgValue("device"), cfgValue("version"),
                get("/etc/hibymod_build"))
        }
    }
}
