package com.james.epaperwatch.logs

import com.james.epaperwatch.protocol.InMessage
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.zip.CRC32

class LogStreamTest {
    /** A record as the watch stores it: seq, filler, CRC-32 of the rest. */
    private fun record(seq: Long, size: Int = 32): ByteArray {
        val r = ByteArray(size) { (it * 13 + seq.toInt()).toByte() }
        putU32(r, 0, seq)
        putU32(r, size - 4, CRC32().apply { update(r, 0, size - 4) }.value)
        return r
    }

    private fun putU32(b: ByteArray, at: Int, v: Long) {
        for (i in 0..3) b[at + i] = (v shr (8 * i)).toByte()
    }

    /** Splits the stream into packets of [packet] bytes, each with its counter first. */
    private fun packets(stream: ByteArray, packet: Int, firstCounter: Int = 0): List<ByteArray> {
        val payload = packet - 1
        return stream.toList().chunked(payload).mapIndexed { i, chunk ->
            byteArrayOf(((firstCounter + i) and 0xFF).toByte()) + chunk.toByteArray()
        }
    }

    private fun records(result: LogStream.Result): List<ByteArray> =
        (result as LogStream.Result.Records).records

    @Test fun recordsSplitAcrossPackets() {
        val sent = (1L..10L).map { record(it) }
        val stream = LogStream(32)
        val got = packets(sent.reduce { a, b -> a + b }, packet = 20).flatMap { records(stream.accept(it)) }
        assertEquals(10, got.size)
        sent.zip(got).forEach { (a, b) -> assertArrayEquals(a, b) }
        assertFalse(stream.hasPartial)
    }

    @Test fun severalRecordsInOnePacket() {
        val sent = (1L..5L).map { record(it, 64) }
        val stream = LogStream(64)
        val got = packets(sent.reduce { a, b -> a + b }, packet = 180).flatMap { records(stream.accept(it)) }
        assertEquals(listOf(1L, 2L, 3L, 4L, 5L), got.map(LogBytes::seq))
    }

    @Test fun counterWrapsAt256() {
        val sent = (1L..300L).map { record(it) }
        val stream = LogStream(32)
        val got = packets(sent.reduce { a, b -> a + b }, packet = 33).flatMap { records(stream.accept(it)) }
        assertEquals(300, got.size)
    }

    @Test fun missingPacketBreaksTheStream() {
        val all = packets((1L..4L).map { record(it) }.reduce { a, b -> a + b }, packet = 20)
        val stream = LogStream(32)
        stream.accept(all[0])
        assertTrue(stream.accept(all[2]) is LogStream.Result.Broken)
        // Stays broken until the caller starts a new stream.
        assertTrue(stream.accept(all[3]) is LogStream.Result.Broken)
    }

    @Test fun corruptRecordBreaksTheStream() {
        val bad = record(2)
        bad[10] = (bad[10] + 1).toByte()
        val stream = LogStream(32)
        val result = stream.accept(byteArrayOf(0) + record(1) + bad)
        assertTrue(result is LogStream.Result.Broken)
    }

    @Test fun cutShortRecordIsPending() {
        val stream = LogStream(32)
        val r = record(1)
        assertTrue(records(stream.accept(byteArrayOf(0) + r.copyOf(20))).isEmpty())
        assertTrue(stream.hasPartial)
    }

    @Test fun erasedSeqIsRejected() {
        val r = ByteArray(32) { 0xFF.toByte() }
        assertTrue(LogStream(32).accept(byteArrayOf(0) + r) is LogStream.Result.Broken)
    }

    @Test fun endChecksTheCountAndLastSequenceOfThisRequest() {
        val stream = LogStream(32)
        stream.accept(byteArrayOf(0) + record(40) + record(42))
        fun end(wire: String) = stream.endError(InMessage.parse(wire.toByteArray())!!)
        assertEquals(null, end("LOG_STATE|END|2|42"))
        assertTrue(end("LOG_STATE|END|3|43") != null)
        assertTrue(end("LOG_STATE|END|2|43") != null)
        assertTrue(end("LOG_STATE|END|3|42") != null)
        assertTrue(end("LOG_STATE|END|garbled|42") != null)
        val empty = LogStream(32)
        assertEquals(null, empty.endError(InMessage.parse("LOG_STATE|END|0|102".toByteArray())!!))
    }
}
