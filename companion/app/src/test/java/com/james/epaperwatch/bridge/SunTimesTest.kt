package com.james.epaperwatch.bridge

import java.time.LocalDate
import java.time.ZoneId
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class SunTimesTest {
    private fun hm(h: Int, m: Int) = h * 60 + m

    @Test
    fun sydneyInSummer() {
        // Published times for 29 Nov 2026: about 05:38 and 19:51 (AEDT).
        val (rise, set) = SunTimes.compute(
            LocalDate.of(2026, 11, 29), ZoneId.of("Australia/Sydney"), -33.87, 151.21,
        )!!
        assertEquals(hm(5, 38).toDouble(), rise.toDouble(), 3.0)
        assertEquals(hm(19, 51).toDouble(), set.toDouble(), 3.0)
    }

    @Test
    fun londonInWinter() {
        // 21 Dec: about 08:04 and 15:54 (GMT).
        val (rise, set) = SunTimes.compute(
            LocalDate.of(2026, 12, 21), ZoneId.of("Europe/London"), 51.51, -0.13,
        )!!
        assertEquals(hm(8, 4).toDouble(), rise.toDouble(), 3.0)
        assertEquals(hm(15, 54).toDouble(), set.toDouble(), 3.0)
    }

    @Test
    fun polarNightHasNone() {
        assertNull(SunTimes.compute(LocalDate.of(2026, 12, 21), ZoneId.of("UTC"), 78.2, 15.6))
    }
}
