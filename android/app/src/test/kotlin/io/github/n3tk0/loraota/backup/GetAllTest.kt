package io.github.n3tk0.loraota.backup

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class GetAllTest {
    @Test
    fun aPageGivesValuesUnsupportedAndTooLong() {
        val p = assertNotNull(GetAll.parsePage("> 1/3 0a1b2c3d name=BG-Sevlievo\nradio=869.618,62.5,8,8\nradio.rxgain\nowner.info!"))
        assertEquals(1, p.page)
        assertEquals(3, p.pages)
        assertEquals("0a1b2c3d", p.hash)
        assertEquals("BG-Sevlievo", p.values["name"])
        assertEquals("869.618,62.5,8,8", p.values["radio"])
        assertEquals(setOf("radio.rxgain"), p.unsupported)
        assertEquals(setOf("owner.info"), p.tooLong)
    }

    @Test
    fun valuesMayHoldEqualsSpacesAndEscapes() {
        val p = assertNotNull(GetAll.parsePage("> 2/2 ffffffff guest.password=a=b c\nowner.info=line1\\nback\\\\slash"))
        assertEquals("a=b c", p.values["guest.password"])
        assertEquals("line1\nback\\slash", p.values["owner.info"])
    }

    @Test
    fun anEmptyValueIsAValue() {
        val p = assertNotNull(GetAll.parsePage("> 1/1 00000000 ro.password=\ntx=22"))
        assertEquals("", p.values["ro.password"])
        assertEquals("22", p.values["tx"])
    }

    @Test
    fun olderFirmwareAndErrorsAreNoPage() {
        assertNull(GetAll.parsePage("unknown config: all 1"))
        assertNull(GetAll.parsePage("Err - 3 pages"))
        assertNull(GetAll.parsePage("> 4/3 0a1b2c3d name=x"))      // page past the end
        assertNull(GetAll.parsePage("> 1/1 0a1b2c3d"))             // cut: a page always has a setting
        assertNull(GetAll.parsePage("> 1/1 0A1B2C3D name=x"))      // the firmware prints lower case hex
        assertNull(GetAll.parsePage("> 1/1 0a1b2c3d Name With Space"))
    }

    @Test
    fun hashReply() {
        assertEquals("deadbeef", GetAll.parseHash("> deadbeef"))
        assertEquals("deadbeef", GetAll.parseHash("> deadbeef\n"))
        assertNull(GetAll.parseHash("unknown config: cfghash"))
        assertNull(GetAll.parseHash("> 1/2 deadbeef name=x"))
    }

    @Test
    fun pagesMerge() {
        val a = assertNotNull(GetAll.parsePage("> 1/2 12345678 name=a\ncad"))
        val b = assertNotNull(GetAll.parsePage("> 2/2 12345678 tx=20\nowner.info!"))
        val m = GetAll.merge(listOf(a, b))
        assertEquals("12345678", m.hash)
        assertEquals(mapOf("name" to "a", "tx" to "20"), m.values)
        assertTrue("cad" in m.unsupported && "owner.info" in m.tooLong)
    }

    @Test
    fun theBackupKeepsItsHash() {
        val b = Backup(DeviceKind.REPEATER, "ab", "r", 1L, true, "fw", listOf(BackupItem(BackupItem.GROUP_SETTING, "tx", "tx", "22")),
            cfgHash = "0a1b2c3d")
        assertEquals("0a1b2c3d", Backup.fromJson(b.toJson()).cfgHash)
        assertEquals("0a1b2c3d", b.with(null, "f.json").cfgHash)
        val none = Backup(DeviceKind.REPEATER, "ab", "r", 1L, true, "fw", emptyList())
        assertNull(Backup.fromJson(none.toJson()).cfgHash)
    }
}
