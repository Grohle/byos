package org.hibyos.install.core.backup

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

/**
 * The backup made by the HiBy's own code (sample.tar comes from tests/backup_test.c with
 * BAK_FIXTURE: src/backup_core.inc.c built on the PC) is read, checked and summed up the same way
 * here; damaged and hostile copies are refused like on the HiBy.
 */
class ByosBackupTest {
    private val sample: ByteArray = javaClass.getResourceAsStream("/backup/sample.tar")!!.readBytes()

    @Test fun readsTheHibysBackup() {
        var settings = ""
        val c = ByosBackup.check(sample) { settings = it }
        assertEquals("ByOS 1.2.0", c.info.version)
        assertTrue(c.info.secrets)
        assertEquals(c.entries.size, c.info.files)
        assertTrue(settings.startsWith("#BYOS-SETTINGS 1"))
        assertTrue(c.entries.any { it.name == "data/peq/Truthear Hexa.peq" })
        // scrobble.conf, the Spotify token, a free-music password and the Jamendo key
        assertEquals(4, c.contents[ByosBackup.Kind.ACCOUNTS])
        assertEquals(1, c.contents[ByosBackup.Kind.PODCASTS])
        assertEquals(1, c.contents[ByosBackup.Kind.STORE])
        assertEquals(1, c.contents[ByosBackup.Kind.RADIO])
        assertEquals(1, c.contents[ByosBackup.Kind.HEADPHONES])
        assertEquals(1, c.contents[ByosBackup.Kind.MUSIC_SOURCES])
    }

    @Test fun peeksTheInfo() {
        val info = ByosBackup.peekInfo(sample.copyOf(1024))
        assertNotNull(info)
        assertEquals("HiBy R3 II", info!!.model)
        assertNull(ByosBackup.peekInfo(ByteArray(1024)))
    }

    private fun refused(b: ByteArray, what: String) {
        try { ByosBackup.check(b); fail("accepted: $what") } catch (e: ByosBackup.BackupException) { }
    }

    @Test fun refusesDamagedCopies() {
        refused(sample.copyOf(sample.size / 2), "cut in half")
        refused(sample.copyOf(sample.size - 1100), "cut at the end")
        val flip = sample.copyOf(); flip[2560 + 5] = (flip[2560 + 5].toInt() xor 0x5a).toByte(); refused(flip, "a data byte")
        val head = sample.copyOf(); head[1024 + 3] = (head[1024 + 3].toInt() xor 0x5a).toByte(); refused(head, "a header byte")
        refused(ByteArray(4096), "zeros")
    }

    @Test fun namesFollowTheHibysRules() {
        assertEquals(false, ByosBackup.allowed("hibymod/shell/launcher.conf"))
        assertEquals(false, ByosBackup.allowed("peq/Hexa.peq"))
        assertEquals(true, ByosBackup.allowed("hibymod/scrobble.conf"))
        assertEquals(true, ByosBackup.allowed("hibymod/appdata/freemusic/pw_12"))
        assertNull(ByosBackup.allowed("hibymod/shell/hibyshell"))
        assertNull(ByosBackup.allowed("hibymod/appdata/../shell/hibyshell"))
        assertNull(ByosBackup.allowed("/etc/passwd"))
        assertNull(ByosBackup.allowed("hibymod/appdata/x.tmp"))
        assertNull(ByosBackup.allowed("hibymod/appdata/podcasts/cache/a"))
        assertNull(ByosBackup.allowed("hibymod/appdatax/y"))
    }

    @Test fun backupNames() {
        assertTrue(ByosBackup.isBackupName("byos-backup-20261215-1042.tar"))
        assertTrue(ByosBackup.isBackupName("byos-backup-auto-20261208-2100.tar"))
        assertTrue(ByosBackup.isBackupName("byos-backup-before-restore-20261214-1810-2.tar"))
        assertFalse(ByosBackup.isBackupName("../byos-backup-20261215-1042.tar"))
        assertFalse(ByosBackup.isBackupName("byos-backup-20261215-1042.tar.tmp"))
        assertEquals(ByosBackup.Origin.AUTOMATIC, ByosBackup.origin("byos-backup-auto-20261208-2100.tar"))
        assertEquals("20261208-2100", ByosBackup.stamp("byos-backup-auto-20261208-2100.tar"))
        assertEquals("byos-backup-20261215-1042.tar", ByosBackup.importName("2026-12-15T10:42:07Z"))
    }
}
