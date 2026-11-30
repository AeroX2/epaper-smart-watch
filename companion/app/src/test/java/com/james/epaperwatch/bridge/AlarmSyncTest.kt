package com.james.epaperwatch.bridge

import com.james.epaperwatch.bridge.AlarmSync.Action
import org.junit.Assert.assertEquals
import org.junit.Test

class AlarmSyncTest {
    private fun dismiss(vararg titles: String) = AlarmSync.pickIndex(titles.toList(), Action.DISMISS)
    private fun snooze(vararg titles: String) = AlarmSync.pickIndex(titles.toList(), Action.SNOOZE)

    @Test fun googleClock() {
        assertEquals(0, snooze("Snooze", "Dismiss"))
        assertEquals(1, dismiss("Snooze", "Dismiss"))
    }

    @Test fun otherWordings() {
        assertEquals(0, dismiss("Stop", "Snooze"))
        assertEquals(1, dismiss("Snooze 10 min", "Turn off"))
        assertEquals(0, snooze("SNOOZE", "STOP"))
    }

    @Test fun unknownDismissWordWithSnoozeBeside() {
        // Two buttons, one is Snooze: the other ends the alarm.
        assertEquals(1, dismiss("Snooze", "Beenden"))
    }

    @Test fun nothingToPress() {
        assertEquals(-1, snooze("Dismiss"))
        assertEquals(-1, dismiss("Open", "Share", "Later"))
        assertEquals(-1, dismiss())
    }

    @Test fun wholeWordsOnly() {
        assertEquals(-1, dismiss("Office", "Stopwatch", "Snooze"))
    }
}
