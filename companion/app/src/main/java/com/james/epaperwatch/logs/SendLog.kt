package com.james.epaperwatch.logs

import android.content.Context
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.OutputStream
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicLong

/**
 * A text log kept in two files: lines are appended to the current file, and when it is full
 * it becomes the previous file (replacing the one before). So between one and two files' worth
 * of the newest lines are always kept. Each line is `date time zone  text`.
 *
 * Pure JVM code (unit tested in `EventLogTest`).
 */
class EventLog(
    private val dir: File,
    private val maxFileBytes: Long = MAX_FILE_BYTES,
    zone: TimeZone = TimeZone.getDefault(),
) {
    private val current = File(dir, "send.log")
    private val previous = File(dir, "send.1.log")
    private val format = SimpleDateFormat("yyyy-MM-dd HH:mm:ss.SSS Z", Locale.US).apply { timeZone = zone }

    /** Append one line for something that happened at [timeMs] (wall clock). */
    @Synchronized
    fun append(timeMs: Long, text: String) {
        dir.mkdirs()
        if (current.length() >= maxFileBytes) {
            previous.delete()
            if (!current.renameTo(previous)) current.delete()
        }
        val line = format.format(Date(timeMs)) + "  " + text.replace('\n', ' ').replace('\r', ' ') + "\n"
        try {
            FileOutputStream(current, true).use { it.write(line.toByteArray(Charsets.UTF_8)) }
        } finally {
            changes.incrementAndGet()
        }
    }

    @Synchronized
    fun sizeBytes(): Long = previous.length() + current.length()

    /** Time of the last line written, null when the log is empty. */
    @Synchronized
    fun lastModified(): Long? = current.lastModified().takeIf { it > 0L && current.length() > 0L }

    /** Copies everything kept, oldest line first; returns the number of bytes. */
    @Synchronized
    fun writeTo(output: OutputStream): Long {
        var written = 0L
        for (file in listOf(previous, current)) {
            if (file.exists()) file.inputStream().use { written += it.copyTo(output) }
        }
        output.flush()
        return written
    }

    @Synchronized
    fun clear() {
        previous.delete()
        current.delete()
        changes.incrementAndGet()
    }

    companion object {
        /** Two files of this size: about 25 000 lines, several days of normal use. */
        const val MAX_FILE_BYTES = 1024L * 1024

        private val changes = AtomicLong()

        /** Changes with every write or clear, in any instance; the log screen observes it. */
        val revision: Long get() = changes.get()
    }
}

/**
 * The phone's record of what it sent to the watch and what became of it: every message with
 * its outcome and timing, link and session changes, notifications as they arrive, and Doze
 * going on and off. logcat holds only the last seconds of this on a busy phone; this file
 * holds days, and "Save phone log" on the Watch logs screen exports it.
 *
 * Message types, app package names and timings only, never a notification's text.
 *
 * [add] may be called from any thread and never blocks: lines are stamped at once and written
 * in order on a background thread. Before [init] (unit tests) it does nothing.
 */
object SendLog {
    @Volatile
    private var log: EventLog? = null
    private val writer = Executors.newSingleThreadExecutor { task ->
        Thread(task, "send-log").apply { isDaemon = true }
    }

    fun init(context: Context) {
        if (log == null) synchronized(this) { if (log == null) log = store(context) }
    }

    /** The log's files, for the screen that saves or deletes them. */
    fun store(context: Context): EventLog = EventLog(File(context.applicationContext.filesDir, "sendlog"))

    fun add(text: String) {
        val target = log ?: return
        val now = System.currentTimeMillis()
        writer.execute {
            try {
                target.append(now, text)
            } catch (_: IOException) {
                // Storage full or unavailable: a diagnostic log must not take the link down.
            } catch (_: SecurityException) {
            }
        }
    }
}
