package org.hibyos.install.connected

import org.hibyos.install.R
import org.hibyos.install.core.SendItem
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files

/**
 * The remembered HiBy ("ByOS link"): the app connects to it by itself when it starts, comes
 * back to the front or joins another Wi-Fi; it never asks to pair again while the pairing is
 * good, says quietly when the player is not around, and respects Disconnect.
 */
class RememberedTest {
    /** [queued]: jobs wait until [run] (to see the state while a connection is under way). */
    private class Env(val c: FakeConnector, val queued: Boolean = false) : SyncEnv {
        val jobs = ArrayList<() -> Unit>()
        var clock = 1_000_000L
        override fun connector(): SyncConnector = c
        override val clientName = "Test phone"
        override val cacheDir: File = Files.createTempDirectory("remembered").toFile()
        override fun post(f: () -> Unit) = f()
        override fun execute(f: () -> Unit) {
            if (queued) jobs += f else f()
        }
        override fun readLibrary(file: File): List<Track> = emptyList()
        override fun pickFiles() {}
        override fun pickFolder() {}
        override fun byosFiles(): List<SendItem>? = null
        override fun now(): Long = clock
        override fun sleep(ms: Long) {
            clock += ms
        }

        fun run() {
            while (jobs.isNotEmpty()) jobs.removeAt(0)()
        }
    }

    /** A connector that already paired with the player (as after an earlier session). */
    private fun pairedConnector(): FakeConnector = FakeConnector().apply {
        pairedIds[device.deviceId] = PairedDevice(device.deviceId, device.name, device.host)
    }

    @Test
    fun connectsByItselfWhenTheAppStarts() {
        val c = pairedConnector()
        val m = ConnectedModel(Env(c))
        assertEquals(1, m.state.paired.size)
        m.autoConnect(force = true)
        val l = m.state.link as Link.Connected
        assertEquals("R3II_2025", l.device.name)
        assertTrue(l.device.paired)
        assertEquals(0, c.pairings)
        assertNull(m.state.error)
    }

    @Test
    fun theQuietConnectionLeavesTheAppUsable() {
        val c = pairedConnector()
        val env = Env(c, queued = true)
        val m = ConnectedModel(env)
        m.autoConnect(force = true)
        val l = m.state.link as Link.Connecting
        assertTrue(l.quiet)
        // tabs and screens can still be used while the app looks for the player
        assertFalse(m.state.busy)
        // tapping that same player makes it the user's own connection, without a second attempt
        m.connectTo(SyncDevice(c.device.host, 7340, c.device.deviceId, c.device.name, false, true, true))
        assertFalse((m.state.link as Link.Connecting).quiet)
        assertTrue(m.state.busy)
        assertEquals(1, env.jobs.size)
        env.run()
        assertTrue(m.state.link is Link.Connected)
        assertEquals(1, c.connects)
    }

    @Test
    fun aPlayerThatIsNotAroundIsOnlyNoted() {
        val c = pairedConnector()
        c.down = true
        val m = ConnectedModel(Env(c))
        m.autoConnect(force = true)
        assertEquals(Link.Idle, m.state.link)
        assertNull(m.state.error)
        assertEquals("R3II_2025", m.state.autoMiss)
        // still remembered: no pairing is offered
        assertEquals(1, m.state.paired.size)
        assertEquals(0, c.pairings)
        // the HiBy comes back on another Wi-Fi: the phone's new network finds it
        c.down = false
        m.networkChanged()
        assertTrue(m.state.link is Link.Connected)
        assertNull(m.state.autoMiss)
    }

    @Test
    fun aPlayerThatMovedIsFoundAgainAfterTheConnectionDrops() {
        val c = pairedConnector()
        val m = ConnectedModel(Env(c))
        m.autoConnect(force = true)
        assertTrue(m.state.link is Link.Connected)
        // the session is lost (the HiBy restarted and got another address from DHCP)
        c.sessions.last().close()
        c.device = c.device.copy(host = "192.168.1.44")
        m.refreshSpace()
        assertEquals(Link.Idle, m.state.link)
        // the remembered address is old, but the connection screen's player still has the id
        c.pairedIds[c.device.deviceId] = PairedDevice(c.device.deviceId, c.device.name, "192.168.1.44")
        m.networkChanged()
        assertTrue(m.state.link is Link.Connected)
        assertEquals(0, c.pairings)
    }

    @Test
    fun disconnectIsRespected() {
        val c = pairedConnector()
        val env = Env(c)
        val m = ConnectedModel(env)
        m.autoConnect(force = true)
        assertTrue(m.state.link is Link.Connected)
        m.disconnect()
        env.clock += 60_000
        m.autoConnect()
        m.networkChanged()
        assertEquals(Link.Idle, m.state.link)
        assertEquals(1, c.connects)
        // the user connects again: from then on the app does it by itself again
        m.connectTo(SyncDevice(c.device.host, 7340, c.device.deviceId, c.device.name, false, true, true))
        assertTrue(m.state.link is Link.Connected)
        m.disconnect()
        m.connectTo(SyncDevice(c.device.host, 7340, c.device.deviceId, c.device.name, false, true, true))
        assertEquals(3, c.connects)
    }

    @Test
    fun automaticAttemptsAreSpacedOut() {
        val c = pairedConnector()
        c.down = true
        val env = Env(c)
        val m = ConnectedModel(env)
        m.autoConnect(force = true)
        c.down = false
        // coming back to the front a moment later does not try again at once
        m.autoConnect()
        assertEquals(Link.Idle, m.state.link)
        env.clock += ConnectedModel.AUTO_GAP_MS
        m.autoConnect()
        assertTrue(m.state.link is Link.Connected)
    }

    @Test
    fun aPlayerThatForgotThePhoneIsReportedNotPairedByItself() {
        val c = pairedConnector()
        c.forgotten = true
        val m = ConnectedModel(Env(c))
        m.autoConnect(force = true)
        assertEquals(Link.Idle, m.state.link)
        assertEquals(R.string.sync_err_forgotten, m.state.error?.title)
        assertEquals(0, c.pairings)
        // the keys stay: tapping the player offers the pairing
        assertEquals(1, m.state.paired.size)
        m.connectTo(SyncDevice(c.device.host, 7340, c.device.deviceId, c.device.name, false, true, true))
        assertTrue(m.state.link is Link.Pairing)
    }

    @Test
    fun nothingHappensWithoutARememberedPlayer() {
        val c = FakeConnector()
        val m = ConnectedModel(Env(c))
        m.autoConnect(force = true)
        assertEquals(Link.Idle, m.state.link)
        assertEquals(0, c.connects)
        assertEquals(0, c.pairings)
    }

    @Test
    fun theLastUsedPlayerIsTheOneLookedFor() {
        val c = pairedConnector()
        c.pairedIds["fedcba9876543210"] = PairedDevice("fedcba9876543210", "Old R3", "192.168.1.99")
        // the connector keeps the most recently used player last
        val first = c.pairedIds.remove(c.device.deviceId)!!
        c.pairedIds[c.device.deviceId] = first
        val m = ConnectedModel(Env(c))
        m.autoConnect(force = true)
        assertEquals("R3II_2025", (m.state.link as Link.Connected).device.name)
    }
}
