package com.james.epaperwatch.logs

import android.content.Context
import java.io.BufferedWriter
import java.io.File
import java.io.IOException
import java.io.OutputStream
import java.io.OutputStreamWriter
import java.io.RandomAccessFile
import java.util.concurrent.atomic.AtomicLong

/**
 * The phone's copy of each watch log: the records exactly as the watch stores them, back to
 * back in sequence order, in the app's private files. Downloads only fetch what is newer
 * than the last record here, and the copy outlives the watch's ring (which drops its oldest
 * records after two to three weeks).
 */
class LogStore(private val dir: File) {
    /** Lightweight metadata snapshot read under a single lock acquisition. */
    data class Summary(val count: Int, val firstEpoch: Long?, val lastEpoch: Long?)

    companion object {
        private val changes = AtomicLong()
        /** Per-kind locks shared across store instances in this process. */
        private val locks = LogKind.entries.associateWith { Any() }

        /** Observed by the log screen across the service and activity's store instances. */
        val revision: Long get() = changes.get()
    }
    constructor(context: Context) : this(File(context.applicationContext.filesDir, "logs"))

    private fun lockFor(kind: LogKind): Any = locks.getValue(kind)

    private fun file(kind: LogKind) = File(dir, "${kind.fileName}.bin")

    fun count(kind: LogKind): Int = synchronized(lockFor(kind)) {
        (file(kind).length() / kind.recordSize).toInt()
    }

    /** Sequence number of the newest record held, 0 when there is none. */
    fun lastSeq(kind: LogKind): Long = synchronized(lockFor(kind)) {
        lastRecordLocked(kind)?.let(LogBytes::seq) ?: 0L
    }

    fun firstRecord(kind: LogKind): ByteArray? = synchronized(lockFor(kind)) {
        recordAtLocked(kind, 0)
    }

    fun lastRecord(kind: LogKind): ByteArray? = synchronized(lockFor(kind)) {
        lastRecordLocked(kind)
    }

    /** Reads record count and first/last timestamps in a single synchronized pass. */
    fun summary(kind: LogKind): Summary = synchronized(lockFor(kind)) {
        val f = file(kind)
        val n = (f.length() / kind.recordSize).toInt()
        if (n <= 0) return Summary(0, null, null)
        try {
            RandomAccessFile(f, "r").use { raf ->
                val buf = ByteArray(kind.recordSize)
                raf.seek(0L)
                raf.readFully(buf)
                val first = LogBytes.localEpoch(buf)
                val last = if (n == 1) {
                    first
                } else {
                    raf.seek((n - 1).toLong() * kind.recordSize)
                    raf.readFully(buf)
                    LogBytes.localEpoch(buf)
                }
                Summary(n, first, last)
            }
        } catch (_: IOException) {
            Summary(n, null, null)
        }
    }

    private fun lastRecordLocked(kind: LogKind): ByteArray? {
        val n = (file(kind).length() / kind.recordSize).toInt()
        return if (n == 0) null else recordAtLocked(kind, n - 1)
    }

    private fun recordAtLocked(kind: LogKind, index: Int): ByteArray? {
        val f = file(kind)
        val n = (f.length() / kind.recordSize).toInt()
        if (index < 0 || index >= n) return null
        return try {
            RandomAccessFile(f, "r").use { raf ->
                raf.seek(index.toLong() * kind.recordSize)
                ByteArray(kind.recordSize).also { raf.readFully(it) }
            }
        } catch (e: IOException) {
            null // unreadable: callers treat it as no record
        }
    }

    /** Appends records the caller has already checked are newer than [lastSeq]. */
    fun append(kind: LogKind, records: List<ByteArray>) {
        if (records.isEmpty()) return
        records.forEach { require(it.size == kind.recordSize) { "record size ${it.size}" } }
        synchronized(lockFor(kind)) {
            dir.mkdirs()
            RandomAccessFile(file(kind), "rw").use { raf ->
                // An earlier append that failed part way can have left a partial record at the
                // end: cut it off, or every record after it would be misaligned.
                val whole = raf.length() / kind.recordSize * kind.recordSize
                raf.setLength(whole)
                raf.seek(whole)
                val buffer = ByteArray(records.size * kind.recordSize)
                records.forEachIndexed { i, r ->
                    System.arraycopy(r, 0, buffer, i * kind.recordSize, r.size)
                }
                try {
                    raf.write(buffer)
                } finally {
                    // A failed write can still have appended complete records.
                    changes.incrementAndGet()
                }
            }
        }
    }

    fun clear(kind: LogKind) {
        synchronized(lockFor(kind)) {
            if (file(kind).delete()) changes.incrementAndGet()
        }
    }

    /** Writes the whole copy as CSV (header first); returns the number of records. */
    fun writeCsv(kind: LogKind, output: OutputStream): Int = synchronized(lockFor(kind)) {
        val writer = BufferedWriter(OutputStreamWriter(output, Charsets.US_ASCII))
        writer.write(LogCsv.header(kind))
        writer.write("\n")
        var written = 0
        val f = file(kind)
        if (f.exists()) {
            f.inputStream().buffered().use { input ->
                val record = ByteArray(kind.recordSize)
                while (readRecord(input, record)) {
                    writer.write(LogCsv.line(kind, record))
                    writer.write("\n")
                    written++
                }
            }
        }
        writer.flush()
        written
    }

    private fun readRecord(input: java.io.InputStream, into: ByteArray): Boolean {
        var at = 0
        while (at < into.size) {
            val n = input.read(into, at, into.size - at)
            if (n < 0) return false // a trailing partial record is ignored
            at += n
        }
        return true
    }
}
