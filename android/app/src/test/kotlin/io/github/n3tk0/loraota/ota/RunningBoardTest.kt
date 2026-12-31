package io.github.n3tk0.loraota.ota

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

class RunningBoardTest {
    private val envs = listOf("Xiao_nrf52_repeater", "Xiao_nrf52_solar_repeater", "RAK_4631_repeater")

    @Test
    fun theIdentNamesTheEnv() {
        assertEquals("Xiao_nrf52_solar_repeater", RunningBoard.ofIdent("v1.19.0-r12 31 Dec 2026 e68eee8|Xiao_nrf52_solar_repeater", envs))
        assertNull(RunningBoard.ofIdent("v1.18.0 1 Nov 2026|Seeed Xiao-nrf52", envs))   // older: the maker's name
        assertNull(RunningBoard.ofIdent("v1.18.0 1 Nov 2026", envs))
    }

    @Test
    fun theFileNameNamesTheEnv() {
        assertEquals("Xiao_nrf52_repeater", RunningBoard.ofFileName("Xiao_nrf52_repeater-v1.19.0-r12-e68eee8.bin", envs))
        assertEquals("Xiao_nrf52_solar_repeater", RunningBoard.ofFileName("Xiao_nrf52_solar_repeater-lite-main-934d2da.bin", envs))
        assertEquals("Xiao_nrf52_repeater", RunningBoard.ofFileName("Xiao_nrf52_repeater.bin", envs))
        assertNull(RunningBoard.ofFileName("firmware.bin", envs))
    }
}
