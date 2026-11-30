package com.james.epaperwatch.logs

import java.util.zip.CRC32

/**
 * Turns log data notifications back into records (PROTOCOL.md "Log download"): each packet is
 * a 1-byte counter followed by stream bytes; the stream is whole records back to back, each
 * ending with a CRC-32 of the bytes before it. Any gap or bad record makes the stream
 * [Result.Broken]; the caller then asks again after the last good record.
 */
class LogStream(private val recordSize: Int) {
    sealed interface Result {
        /** Complete, checked records from this packet (possibly none). */
        data class Records(val records: List<ByteArray>) : Result
        data class Broken(val why: String) : Result
    }

    init {
        require(recordSize in 8..256) { "record size $recordSize" }
    }

    private var expected = 0
    private val partial = ByteArray(recordSize)
    private var partialLength = 0
    private var broken = false

    /** Bytes of an unfinished record are pending (the stream must not end here). */
    val hasPartial: Boolean get() = partialLength > 0

    fun accept(packet: ByteArray): Result {
        if (broken) return Result.Broken("stream already broken")
        if (packet.size < 2) return fail("empty packet")
        val counter = packet[0].toInt() and 0xFF
        if (counter != expected) return fail("packet $expected missing (got $counter)")
        expected = (expected + 1) and 0xFF

        val records = ArrayList<ByteArray>()
        var at = 1
        while (at < packet.size) {
            val take = minOf(recordSize - partialLength, packet.size - at)
            System.arraycopy(packet, at, partial, partialLength, take)
            partialLength += take
            at += take
            if (partialLength == recordSize) {
                val record = partial.copyOf()
                partialLength = 0
                if (!valid(record)) return fail("a record failed its checksum")
                records += record
            }
        }
        return Result.Records(records)
    }

    private fun fail(why: String): Result {
        broken = true
        return Result.Broken(why)
    }

    private fun valid(record: ByteArray): Boolean {
        val seq = LogBytes.seq(record)
        if (seq == 0L || seq == 0xFFFFFFFFL) return false
        val crc = CRC32().apply { update(record, 0, recordSize - 4) }.value
        return crc == LogBytes.u32(record, recordSize - 4)
    }
}
