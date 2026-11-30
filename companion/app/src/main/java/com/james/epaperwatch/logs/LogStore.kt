package com.james.epaperwatch.logs

import android.content.Context
import java.io.BufferedWriter
import java.io.File
import java.io.IOException
import java.io.OutputStream
import java.io.OutputStreamWriter
import java.io.RandomAccessFile

/**
 * The phone's copy of each watch log: the records exactly as the watch stores them, back to
 * back in sequence order, in the app's private files. Downloads only fetch what is newer
 * than the last record here, and the copy outlives the watch's ring (which drops its oldest
 * records after two to three weeks).
 */
class LogStore(private val dir: File) {
    constructor(context: Context) : this(File(context.applicationContext.filesDir, "logs"))

    private fun file(kind: LogKind) = File(dir, "${kind.fileName}.bin")

    fun count(kind: LogKind): Int = (file(kind).length() / kind.recordSize).toInt()

    /** Sequence number of the newest record held, 0 when there is none. */
    fun lastSeq(kind: LogKind): Long = lastRecord(kind)?.let(LogBytes::seq) ?: 0L

    fun firstRecord(kind: LogKind): ByteArray? = recordAt(kind, 0)

    fun lastRecord(kind: LogKind): ByteArray? {
        val n = count(kind)
        return if (n == 0) null else recordAt(kind, n - 1)
    }

    private fun recordAt(kind: LogKind, index: Int): ByteArray? {
        val f = file(kind)
        if (index < 0 || index >= count(kind)) return null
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
        dir.mkdirs()
        RandomAccessFile(file(kind), "rw").use { raf ->
            // An earlier append that failed part way can have left a partial record at the
            // end: cut it off, or every record after it would be misaligned.
            val whole = raf.length() / kind.recordSize * kind.recordSize
            raf.setLength(whole)
            raf.seek(whole)
            val buffer = ByteArray(records.size * kind.recordSize)
            records.forEachIndexed { i, r -> System.arraycopy(r, 0, buffer, i * kind.recordSize, r.size) }
            raf.write(buffer)
        }
    }

    fun clear(kind: LogKind) {
        file(kind).delete()
    }

    /** Writes the whole copy as CSV (header first); returns the number of records. */
    fun writeCsv(kind: LogKind, output: OutputStream): Int {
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
        return written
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
