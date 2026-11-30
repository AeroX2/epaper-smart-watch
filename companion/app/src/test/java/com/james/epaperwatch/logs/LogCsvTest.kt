package com.james.epaperwatch.logs

import org.junit.Assert.assertEquals
import org.junit.Test

class LogCsvTest {
    private fun putU16(b: ByteArray, at: Int, v: Int) {
        b[at] = v.toByte()
        b[at + 1] = (v shr 8).toByte()
    }

    private fun putU32(b: ByteArray, at: Int, v: Long) {
        for (i in 0..3) b[at + i] = (v shr (8 * i)).toByte()
    }

    @Test fun powerLineMatchesTheConsoleDump() {
        val r = ByteArray(64)
        putU32(r, 0, 42) // seq
        putU32(r, 4, 1_764_000_000) // local_epoch
        putU32(r, 8, 3600) // uptime_s
        putU16(r, 12, 60) // interval_s
        r[14] = 2 // type
        r[15] = 0xA1.toByte() // flags
        putU32(r, 16, 59_000) // stop_ms
        putU32(r, 20, 700) // idle_ms
        putU32(r, 24, 300) // awake_ms
        putU16(r, 28, 12) // sleeps
        putU16(r, 30, 10) // stops
        for (i in 0 until 7) putU16(r, 32 + i * 2, i + 1) // wake[]
        putU16(r, 46, 4012) // battery_mv
        r[48] = 87 // battery_pct
        r[49] = 0x10 // busy_seen
        putU16(r, 50, 0x8001) // blocks_seen
        putU16(r, 52, 1) // renders
        putU16(r, 54, 65) // display_cs
        putU16(r, 56, 3) // ble_rx
        putU16(r, 58, 65535) // ble_tx
        assertEquals(
            "42,1764000000,3600,60,2,161,59000,700,300,12,10,1,2,3,4,5,6,7,4012,87,16,32769,1,65,3,65535",
            LogCsv.powerLine(r),
        )
        assertEquals(26, LogCsv.POWER_HEADER.split(',').size)
    }

    @Test fun climateLineMatchesTheConsoleDump() {
        val r = ByteArray(32)
        putU32(r, 0, 7) // seq
        putU32(r, 4, 1_764_000_060) // local_epoch
        putU32(r, 8, 120) // uptime_s
        putU16(r, 12, -5) // temperature_cc: -0.05 C
        putU16(r, 14, 4507) // humidity_cp: 45.07 %
        putU16(r, 16, 50_650) // pressure_2pa: 101300 Pa
        r[18] = -64 // -1 g
        r[19] = 1 // 1/64 g
        r[20] = 0
        r[21] = -3 // -1.5 C
        putU16(r, 22, 15) // steps
        putU16(r, 24, 3999) // battery_mv
        r[26] = 2 // renders
        r[27] = 0x83.toByte() // flags
        assertEquals(
            "7,1764000060,120,-0.05,45.07,101300,-1.000000,0.015625,0.000000,-1.5,15,3999,2,131",
            LogCsv.climateLine(r),
        )
        assertEquals(14, LogCsv.CLIMATE_HEADER.split(',').size)
    }

    @Test fun fixedPoint() {
        assertEquals("0.05", LogCsv.fixed(5, 100, 2))
        assertEquals("-12.30", LogCsv.fixed(-1230, 100, 2))
        assertEquals("0.0", LogCsv.fixed(0, 10, 1))
    }
}
