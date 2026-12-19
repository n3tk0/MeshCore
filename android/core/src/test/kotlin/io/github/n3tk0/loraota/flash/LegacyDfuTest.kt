package io.github.n3tk0.loraota.flash

import io.github.n3tk0.loraota.ble.BleAdvert
import io.github.n3tk0.loraota.ble.BleCentral
import io.github.n3tk0.loraota.ble.BleFailed
import io.github.n3tk0.loraota.ble.GattLink
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.runTest
import java.io.ByteArrayOutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertTrue

/** A board as the bootloader sees DFU: the app on [appAddress] (or none) and the bootloader that follows it. */
private class FakeBoard(val appAddress: String, var inBootloader: Boolean, val bootOnPlusOne: Boolean,
                        val failCrc: Boolean = false, var silentReceipts: Int = 0) : BleCentral {
    var starts = 0
    var startType = -1
    val received = ByteArrayOutputStream()
    var dat = ByteArray(0)
    var expectSize = -1
    var activated = false
    var unpaired = mutableListOf<String>()
    private var prn = 0
    private var packets = 0
    private var state = "idle"
    private var notify: ((ByteArray) -> Unit)? = null
    val bootAddress get() = if (bootOnPlusOne) LegacyDfu.plusOne(appAddress) else appAddress

    override suspend fun scan(ms: Long, onAdvert: (BleAdvert) -> Unit) {
        if (inBootloader) onAdvert(BleAdvert(bootAddress, "XIAO_DFU", -50))
        else onAdvert(BleAdvert(appAddress, "MeshCore-x", -50))
    }

    override suspend fun connect(address: String, timeoutMs: Long): GattLink {
        val want = if (inBootloader) bootAddress else appAddress
        if (!address.equals(want, true)) throw BleFailed("not there: $address")
        return Link(address)
    }

    override suspend fun pair(address: String, pin: String) = true
    override suspend fun unpair(address: String) { unpaired.add(address) }
    override suspend fun isPaired(address: String) = false

    inner class Link(override val address: String) : GattLink {
        override val mtu = 23
        override var isConnected = true
        override var onDisconnect: (() -> Unit)? = null
        override suspend fun has(service: String, characteristic: String) = service == LegacyDfu.SERVICE
        override suspend fun read(service: String, characteristic: String): ByteArray =
            if (inBootloader) byteArrayOf(8, 0) else byteArrayOf(1, 0)
        override suspend fun subscribe(service: String, characteristic: String, onValue: (ByteArray) -> Unit) { notify = onValue }
        override fun close() { isConnected = false }

        private fun reply(op: Int, st: Int = 1) = notify?.invoke(byteArrayOf(0x10, op.toByte(), st.toByte()))

        override suspend fun write(service: String, characteristic: String, data: ByteArray, withResponse: Boolean) {
            if (!isConnected) throw BleFailed("gone")
            val op = data[0].toInt() and 0xff
            if (characteristic == LegacyDfu.CP) {
                if (!inBootloader) {
                    if (op == LegacyDfu.OP_START) { inBootloader = true; isConnected = false }
                    return
                }
                when (op) {
                    LegacyDfu.OP_START -> { state = "sizes"; startType = data[1].toInt(); starts++; received.reset(); dat = ByteArray(0); packets = 0 }
                    LegacyDfu.OP_INIT -> if (data[1].toInt() == 0) state = "init" else reply(LegacyDfu.OP_INIT)
                    LegacyDfu.OP_PRN -> prn = (data[1].toInt() and 0xff) or ((data[2].toInt() and 0xff) shl 8)
                    LegacyDfu.OP_RECEIVE -> state = "image"
                    LegacyDfu.OP_VALIDATE -> reply(LegacyDfu.OP_VALIDATE, if (failCrc) 5 else 1)
                    LegacyDfu.OP_ACTIVATE -> { activated = true; isConnected = false }
                }
            } else when (state) {
                "sizes" -> {
                    val at = if (startType == LegacyDfu.TYPE_BOOTLOADER) 4 else 8
                    expectSize = (data[at].toInt() and 0xff) or ((data[at + 1].toInt() and 0xff) shl 8) or
                        ((data[at + 2].toInt() and 0xff) shl 16) or ((data[at + 3].toInt() and 0xff) shl 24)
                    reply(LegacyDfu.OP_START)
                }
                "init" -> { assertTrue(data.size <= 20); dat += data }
                "image" -> {
                    assertTrue(data.size <= 20)
                    received.write(data)
                    packets++
                    if (received.size() == expectSize) reply(LegacyDfu.OP_RECEIVE)
                    else if (prn > 0 && packets % prn == 0) {
                        if (silentReceipts > 0) silentReceipts-- else notify?.invoke(byteArrayOf(0x11, 0, 0, 0, 0))
                    }
                }
            }
        }
    }
}

class LegacyDfuTest {
    private val image = ByteArray(5_003) { (it * 7).toByte() }
    private val pkg = DfuPackage(byteArrayOf(9, 8, 7), image)

    @Test
    fun flashesABootloaderDirectly() = runBlocking {
        val b = FakeBoard("AA:BB:CC:DD:EE:01", inBootloader = true, bootOnPlusOne = false)
        LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, pkg, paired = false)
        assertContentEquals(image, b.received.toByteArray())
        assertContentEquals(byteArrayOf(9, 8, 7), b.dat)
        assertTrue(b.activated)
    }

    @Test
    fun appJumpsAndBootloaderIsFoundOnAddressPlusOne() = runBlocking {
        val b = FakeBoard("AA:BB:CC:DD:EE:FF", inBootloader = false, bootOnPlusOne = true)
        var last = 0
        val bootAddr = LegacyDfu(b, {}, { s, _ -> last = s }).flash(b.appAddress, pkg, paired = false)
        assertEquals("AA:BB:CC:DD:EE:00", b.bootAddress)   // wraps in the last byte, as the bootloader does
        assertEquals(b.bootAddress, bootAddr)
        assertContentEquals(image, b.received.toByteArray())
        assertEquals(image.size, last)
        assertTrue(b.unpaired.isEmpty())
    }

    @Test
    fun pairedCompanionWhoseBootloaderKeepsTheAddressIsUnpaired() = runBlocking {
        val b = FakeBoard("AA:BB:CC:DD:EE:10", inBootloader = false, bootOnPlusOne = false)
        LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, pkg, paired = true)
        assertEquals(listOf("AA:BB:CC:DD:EE:10"), b.unpaired)
        assertContentEquals(image, b.received.toByteArray())
    }

    @Test
    fun longInitPacketGoesIn20ByteWrites() = runBlocking {
        val b = FakeBoard("AA:BB:CC:DD:EE:01", inBootloader = true, bootOnPlusOne = false)
        val dat = ByteArray(45) { it.toByte() }
        LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, DfuPackage(dat, image), paired = false)
        assertContentEquals(dat, b.dat)
    }

    @Test
    fun missingReceiptIsATryThatFailedNotAStop() = runTest {
        // a lost receipt: the 30 s wait ends as a failed try (retried), not as a cancellation
        val b = FakeBoard("AA:BB:CC:DD:EE:01", inBootloader = true, bootOnPlusOne = false, silentReceipts = 1)
        LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, pkg, paired = false)
        assertEquals(2, b.starts)
        assertContentEquals(image, b.received.toByteArray())
        assertTrue(b.activated)
    }

    @Test
    fun refusedValidationFails() {
        val b = FakeBoard("AA:BB:CC:DD:EE:01", inBootloader = true, bootOnPlusOne = false, failCrc = true)
        assertFailsWith<LegacyDfu.DfuFailed> { runBlocking { LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, pkg, paired = false) } }
    }

    @Test
    fun readsTheApplicationOfADfuZip() {
        val bytes = ByteArrayOutputStream().also { out ->
            ZipOutputStream(out).use { z ->
                z.putNextEntry(ZipEntry("manifest.json"))
                z.write("""{"manifest":{"application":{"bin_file":"fw.bin","dat_file":"fw.dat"}}}""".toByteArray())
                z.putNextEntry(ZipEntry("fw.bin")); z.write(image)
                z.putNextEntry(ZipEntry("fw.dat")); z.write(byteArrayOf(1, 2))
            }
        }.toByteArray()
        val p = DfuPackage.read(bytes)
        assertContentEquals(image, p.bin)
        assertContentEquals(byteArrayOf(1, 2), p.dat)
    }

    @Test
    fun flashesABootloaderPackage() = runBlocking {
        val bytes = ByteArrayOutputStream().also { out ->
            ZipOutputStream(out).use { z ->
                z.putNextEntry(ZipEntry("manifest.json"))
                z.write("""{"manifest":{"bootloader":{"bin_file":"bl.bin","dat_file":"bl.dat"},"dfu_version":0.5}}""".toByteArray())
                z.putNextEntry(ZipEntry("bl.bin")); z.write(image)
                z.putNextEntry(ZipEntry("bl.dat")); z.write(byteArrayOf(1, 2))
            }
        }.toByteArray()
        val p = DfuPackage.read(bytes)
        assertTrue(p.isBootloader)
        val b = FakeBoard("AA:BB:CC:DD:EE:01", inBootloader = false, bootOnPlusOne = true)
        LegacyDfu(b, {}, { _, _ -> }).flash(b.appAddress, p, paired = false)
        assertEquals(LegacyDfu.TYPE_BOOTLOADER, b.startType)
        assertContentEquals(image, b.received.toByteArray())
        assertTrue(b.activated)
        assertContentEquals(byteArrayOf(0, 0, 0, 0, 0x8b.toByte(), 0x13, 0, 0, 0, 0, 0, 0), LegacyDfu.sizes(5003, LegacyDfu.TYPE_BOOTLOADER))
    }

    @Test
    fun sizePacketHasTheAppLast() {
        assertContentEquals(byteArrayOf(0, 0, 0, 0, 0, 0, 0, 0, 0x8b.toByte(), 0x13, 0, 0), LegacyDfu.sizes(5003))
    }
}
