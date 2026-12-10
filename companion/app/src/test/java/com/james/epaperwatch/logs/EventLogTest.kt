package com.james.epaperwatch.logs

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.TimeZone

class EventLogTest {
    @get:Rule val folder = TemporaryFolder()

    private val utc = TimeZone.getTimeZone("UTC")

    private fun text(log: EventLog): String =
        ByteArrayOutputStream().also { log.writeTo(it) }.toString("UTF-8")

    @Test fun emptyLog() {
        val log = EventLog(folder.root, zone = utc)
        assertEquals(0L, log.sizeBytes())
        assertNull(log.lastModified())
        assertEquals("", text(log))
    }

    @Test fun linesAreStampedAndKeptInOrder() {
        val log = EventLog(folder.root, zone = utc)
        log.append(0L, "first")
        log.append(1_500L, "second")
        assertEquals(
            "1970-01-01 00:00:00.000 +0000  first\n1970-01-01 00:00:01.500 +0000  second\n",
            text(log),
        )
        assertEquals(text(log).length.toLong(), log.sizeBytes())
    }

    @Test fun aLineBreakInTheTextDoesNotStartANewLine() {
        val log = EventLog(folder.root, zone = utc)
        log.append(0L, "one\ntwo\r")
        assertEquals(1, text(log).count { it == '\n' })
    }

    @Test fun aFullFileBecomesThePreviousOneAndTheOldestLinesGo() {
        // Each line is 38 bytes; a file is full after three.
        val log = EventLog(folder.root, maxFileBytes = 100, zone = utc)
        for (i in 1..9) log.append(0L, "line $i")
        val lines = text(log).trim().lines().map { it.substringAfter("  ") }
        // Files of three lines: 1-3 dropped, 4-6 previous, 7-9 current.
        assertEquals(listOf("line 4", "line 5", "line 6", "line 7", "line 8", "line 9"), lines)
        assertTrue(File(folder.root, "send.1.log").exists())
    }

    @Test fun clearRemovesBothFiles() {
        val log = EventLog(folder.root, maxFileBytes = 100, zone = utc)
        for (i in 1..5) log.append(0L, "line $i")
        val before = EventLog.revision
        log.clear()
        assertEquals(0L, log.sizeBytes())
        assertFalse(File(folder.root, "send.log").exists())
        assertFalse(File(folder.root, "send.1.log").exists())
        assertTrue(EventLog.revision > before)
    }
}
