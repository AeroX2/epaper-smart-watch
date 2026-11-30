package com.james.epaperwatch.logs

import com.james.epaperwatch.protocol.InMessage
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.util.zip.CRC32

class LogProtocolTest {
    @get:Rule val folder = TemporaryFolder()

    private fun record(seq: Long, epoch: Long, size: Int = 32): ByteArray {
        val r = ByteArray(size)
        putU32(r, 0, seq)
        putU32(r, 4, epoch)
        putU32(r, size - 4, CRC32().apply { update(r, 0, size - 4) }.value)
        return r
    }

    private fun putU32(b: ByteArray, at: Int, v: Long) {
        for (i in 0..3) b[at + i] = (v shr (8 * i)).toByte()
    }

    @Test fun logStateEndDetectsTailLossAndSequenceMismatch() {
        val stream = LogStream(32)
        val r1 = record(10, 1_700_000_000L)
        val r2 = record(11, 1_700_000_060L)
        stream.accept(byteArrayOf(0) + r1 + r2)

        assertNull(stream.endError(InMessage.parse("LOG_STATE|END|2|11".toByteArray())!!))
        // Missing tail packet: watch sent 3 records ending at 12, phone only saw 2 ending at 11.
        assertNotNull(stream.endError(InMessage.parse("LOG_STATE|END|3|12".toByteArray())!!))
        // Sequence mismatch with same count.
        assertNotNull(stream.endError(InMessage.parse("LOG_STATE|END|2|12".toByteArray())!!))
        // Negative or > u32 last_seq is rejected.
        assertNotNull(stream.endError(InMessage.parse("LOG_STATE|END|2|-1".toByteArray())!!))
        assertNotNull(stream.endError(InMessage.parse("LOG_STATE|END|2|4294967296".toByteArray())!!))
    }

    @Test fun logStateEndRejectsTruncatedTailRecord() {
        val stream = LogStream(32)
        val partial = record(1, 1_700_000_000L).copyOf(16)
        stream.accept(byteArrayOf(0) + partial)
        assertNotNull(stream.endError(InMessage.parse("LOG_STATE|END|0|0".toByteArray())!!))
    }

    @Test fun logStoreSummaryReportsCountAndEpochBounds() {
        val store = LogStore(folder.root)
        assertEquals(LogStore.Summary(0, null, null), store.summary(LogKind.CLIMATE))

        store.append(LogKind.CLIMATE, listOf(record(1, 1_700_000_000L)))
        assertEquals(
            LogStore.Summary(1, 1_700_000_000L, 1_700_000_000L),
            store.summary(LogKind.CLIMATE),
        )

        store.append(LogKind.CLIMATE, listOf(record(2, 1_700_000_060L), record(3, 1_700_000_120L)))
        assertEquals(
            LogStore.Summary(3, 1_700_000_000L, 1_700_000_120L),
            store.summary(LogKind.CLIMATE),
        )
    }
}
