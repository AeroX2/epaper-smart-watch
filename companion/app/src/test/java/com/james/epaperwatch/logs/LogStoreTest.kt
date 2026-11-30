package com.james.epaperwatch.logs

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File

class LogStoreTest {
    @get:Rule val folder = TemporaryFolder()

    private fun record(seq: Long, size: Int = 32): ByteArray =
        ByteArray(size) { (it + seq).toByte() }.also { r -> for (i in 0..3) r[i] = (seq shr (8 * i)).toByte() }

    @Test fun emptyStore() {
        val store = LogStore(folder.root)
        assertEquals(0, store.count(LogKind.CLIMATE))
        assertEquals(0L, store.lastSeq(LogKind.CLIMATE))
        assertNull(store.firstRecord(LogKind.CLIMATE))
    }

    @Test fun appendAndRead() {
        val store = LogStore(folder.root)
        store.append(LogKind.CLIMATE, listOf(record(5), record(6)))
        store.append(LogKind.CLIMATE, listOf(record(7)))
        assertEquals(3, store.count(LogKind.CLIMATE))
        assertEquals(7L, store.lastSeq(LogKind.CLIMATE))
        assertArrayEquals(record(5), store.firstRecord(LogKind.CLIMATE))
        // The other log is separate.
        assertEquals(0, store.count(LogKind.POWER))
    }

    @Test fun partialRecordFromAFailedWriteIsCutOff() {
        val store = LogStore(folder.root)
        store.append(LogKind.CLIMATE, listOf(record(1)))
        File(folder.root, "climate_log.bin").appendBytes(ByteArray(11) { 0x55 })
        store.append(LogKind.CLIMATE, listOf(record(2)))
        assertEquals(64L, File(folder.root, "climate_log.bin").length())
        assertArrayEquals(record(2), store.lastRecord(LogKind.CLIMATE))
    }

    @Test fun csvHasHeaderAndOneLinePerRecord() {
        val store = LogStore(folder.root)
        store.append(LogKind.POWER, listOf(record(1, 64), record(2, 64)))
        val out = ByteArrayOutputStream()
        assertEquals(2, store.writeCsv(LogKind.POWER, out))
        val lines = out.toString(Charsets.US_ASCII).trimEnd().lines()
        assertEquals(LogCsv.POWER_HEADER, lines[0])
        assertEquals(3, lines.size)
        assertEquals("1", lines[1].substringBefore(','))
    }

    @Test fun clear() {
        val store = LogStore(folder.root)
        store.append(LogKind.POWER, listOf(record(1, 64)))
        store.clear(LogKind.POWER)
        assertEquals(0, store.count(LogKind.POWER))
    }

    @Test fun metadataRevisionFollowsWritesAndDeletesAcrossStoreInstances() {
        val writer = LogStore(folder.root)
        val reader = LogStore(folder.root)
        val initial = LogStore.revision
        writer.append(LogKind.CLIMATE, listOf(record(1)))
        val appended = LogStore.revision
        assertTrue(appended > initial)
        assertEquals(1, reader.count(LogKind.CLIMATE))
        assertEquals(appended, LogStore.revision)
        reader.clear(LogKind.CLIMATE)
        assertTrue(LogStore.revision > appended)
    }
}
