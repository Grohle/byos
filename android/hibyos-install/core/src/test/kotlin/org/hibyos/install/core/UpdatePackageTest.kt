package org.hibyos.install.core

import org.hibyos.install.core.btp.UpdateException
import org.hibyos.install.core.btp.UpdatePackage
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

/**
 * The release document of each player (docs/OTA.md, "Players"): format 1 is the R3 II (2025),
 * format 2 names its player; and the name a document is staged under on a device.
 */
class UpdatePackageTest {
    private val seed = ByteArray(32) { (it * 7 + 3).toByte() }
    private val keys = listOf(Hex.of(TestSigner.publicKey(seed)))

    private fun doc(format: Int, model: String?): ByteArray = TestSigner.signJson(seed,
        "{\n \"format\": $format,\n \"product\": \"hibyos\",\n" + (model?.let { " \"model\": \"$it\",\n" } ?: "") +
            " \"version\": \"1.2.6\",\n \"payload\": {\"url\": \"https://example.org/p.tar\", \"name\": \"hibyos-payload-r1-1.2.6.tar\"," +
            " \"sha256\": \"${"ab".repeat(32)}\", \"size\": 1000},\n \"signature\": \"ed25519:${"0".repeat(128)}\"\n}\n")

    @Test
    fun formatOneIsTheR3iiAndFormatTwoNamesItsPlayer() {
        assertEquals(UpdatePackage.MODEL_R3II, UpdatePackage.parse(doc(1, null), keys).model)
        assertEquals(UpdatePackage.MODEL_R3II, UpdatePackage.parse(doc(1, "r3ii_2025"), keys).model)
        assertEquals(UpdatePackage.MODEL_R1, UpdatePackage.parse(doc(2, "r1"), keys).model)
        for ((f, m) in listOf(2 to null, 1 to "r1", 3 to "r1", 2 to "")) {
            assertThrows("format $f model $m", UpdateException::class.java) { UpdatePackage.parse(doc(f, m), keys) }
        }
    }

    @Test
    fun stagedUnderThePlayersReleaseName() {
        assertEquals("hibyos-update-r1.json", UpdatePackage.stagingName("R1"))
        assertEquals("hibyos-update.json", UpdatePackage.stagingName("R3II-2025"))
        assertEquals("hibyos-update.json", UpdatePackage.stagingName(null))      // a device that names no model
        assertEquals("hibyos-update.json", UpdatePackage.stagingName("X5"))
        assertEquals(UpdatePackage.MODEL_R1, UpdatePackage.modelOfDevice(" r1 "))
        assertEquals(null, UpdatePackage.modelOfDevice("R3"))
    }
}
