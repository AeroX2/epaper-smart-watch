package com.james.epaperwatch.logs

import android.os.Handler
import android.os.SystemClock
import android.util.Log
import com.james.epaperwatch.link.ReliableChannel
import com.james.epaperwatch.logs.LogState.Phase
import com.james.epaperwatch.ota.OtaState
import com.james.epaperwatch.protocol.InMessage
import com.james.epaperwatch.protocol.Out
import com.james.epaperwatch.protocol.OutMessage
import com.james.epaperwatch.protocol.Protocol
import java.io.IOException

/**
 * Phone side of PROTOCOL.md "Log download". Owned by the link service and run on its handler
 * thread; publishes to [LogState] and keeps the records in [LogStore].
 *
 * Only records newer than the phone's copy are fetched. The request starts one record early
 * (`after_seq` = newest held − 1) so the first record received can be compared with the one
 * the phone already has: if they differ, or the watch's newest record is older than the
 * phone's, the watch log was erased since, so the copy is dropped and the download starts
 * from the beginning. A lost packet or a bad record resumes after the last good record.
 */
class LogDownloader(
    private val handler: Handler,
    private val store: LogStore,
    private val host: Host,
) {
    /** What a download needs from the link service. */
    interface Host {
        val sessionActive: Boolean
        /** HELLO flags include logs and the log data characteristic is subscribed. */
        val logsSupported: Boolean
        val mtu: Int
        fun sendLogControl(message: OutMessage, result: ReliableChannel.Result? = null)
        fun setLogPriority(high: Boolean)
        fun holdLogWakeLock(hold: Boolean)
    }

    private var kind: LogKind? = null
    /** Bumped for every request and at the end, so stale callbacks are ignored. */
    private var transferId = 0
    private var packet = Protocol.LOG_PACKET_MAX
    private var stream: LogStream? = null
    /** Checked records not yet written to the store. */
    private val pending = ArrayList<ByteArray>()
    /** Newest record kept (store + pending). */
    private var lastSeq = 0L
    /** The phone's newest record when the request went out: compared with the first one back. */
    private var overlap: ByteArray? = null
    private var watchNewest = 0L
    private var received = 0
    /** Sequence numbers skipped between kept records. */
    private var missing = 0L
    private var expected = 0
    private var retries = 0
    private var restartedFromZero = false
    private var saveError: String? = null

    private var startedAt = 0L
    private var lastPublish = 0L

    private val startTimeout = Runnable { retryOrFail("the watch did not start sending") }
    private val dataTimeout = Runnable { retryOrFail("the watch stopped sending") }

    /** Returns null if the download started, else why it could not. */
    fun start(kind: LogKind): String? {
        if (LogState.busy) return "A log download is already running"
        if (OtaState.busy) return "A firmware update is running"
        if (!host.sessionActive) return "Watch is not connected"
        if (!host.logsSupported) return "This watch firmware cannot send its logs over Bluetooth"
        this.kind = kind
        received = 0
        missing = 0
        expected = 0
        retries = 0
        restartedFromZero = false
        saveError = null
        pending.clear()
        packet = (host.mtu - Protocol.LOG_PACKET_OVERHEAD)
            .coerceIn(Protocol.LOG_PACKET_MIN, Protocol.LOG_PACKET_MAX)
        startedAt = SystemClock.elapsedRealtime()
        host.holdLogWakeLock(true)
        host.setLogPriority(true)
        LogState.begin(kind)
        request()
        return null
    }

    /** User pressed Cancel (or dismissed a finished result). */
    fun cancel() {
        if (LogState.busy) {
            if (host.sessionActive) host.sendLogControl(Out.logAbort())
            finish(Phase.FAILED, "Download cancelled. ${keptNote()}")
        } else {
            LogState.dismiss()
        }
    }

    /** `LOG_STATE|state|…` from the watch. */
    fun onLogState(m: InMessage) {
        when (m.str(0)) {
            // A later START replaces the transfer before it (the watch answers every
            // LOG_BEGIN, and a retry can overtake a slow first answer). One nobody waits for
            // is stopped, so the watch does not send a whole log for nothing.
            "START" -> if (LogState.busy) {
                onStart(m)
            } else if (host.sessionActive) {
                host.sendLogControl(Out.logAbort())
            }
            "END" -> if (LogState.phase == Phase.RECEIVING) onEnd(m)
            "ERROR" -> when {
                !LogState.busy -> Unit
                // Only a transfer that was sending can end this way: a late report of the
                // one a retry replaced.
                LogState.phase == Phase.REQUESTING && m.str(1) in MID_TRANSFER_ERRORS -> Unit
                else -> onError(m.str(1))
            }
            else -> Log.w(TAG, "Unknown LOG_STATE: $m")
        }
    }

    /** One notification on the log data characteristic. */
    fun onData(bytes: ByteArray) {
        val s = stream ?: return
        if (LogState.phase != Phase.RECEIVING) return
        armDataTimeout()
        when (val result = s.accept(bytes)) {
            is LogStream.Result.Broken -> retryOrFail(result.why)
            is LogStream.Result.Records -> {
                for (record in result.records) {
                    if (!take(record)) return
                }
                if (pending.size >= FLUSH_RECORDS && !flush()) {
                    finish(Phase.FAILED, saveError ?: "Could not save the log.")
                    return
                }
                publishProgress(force = false)
            }
        }
    }

    /** The BLE link (or the session on it) ended. */
    fun onLinkLost() {
        if (LogState.busy) {
            finish(Phase.FAILED, "The connection dropped. ${keptNote()} Download again to continue.")
        }
    }

    /** The service is stopping. */
    fun shutdown() {
        if (LogState.busy) finish(Phase.FAILED, "The link service stopped. ${keptNote()}")
    }

    // ------------------------------------------------------------------ transfer

    private fun request() {
        val k = kind ?: return
        if (!flush()) {
            finish(Phase.FAILED, saveError ?: "Could not save the log.")
            return
        }
        val id = ++transferId
        stream = null
        lastSeq = store.lastSeq(k)
        overlap = store.lastRecord(k)
        val after = if (lastSeq > 0) lastSeq - 1 else 0L
        handler.removeCallbacks(dataTimeout)
        handler.removeCallbacks(startTimeout)
        handler.postDelayed(startTimeout, START_TIMEOUT_MS)
        LogState.setPhase(Phase.REQUESTING, "Asking the watch")
        host.sendLogControl(Out.logBegin(k.wire, after, packet)) { outcome, reason ->
            if (id != transferId || LogState.phase != Phase.REQUESTING) return@sendLogControl
            when (outcome) {
                ReliableChannel.Outcome.ACKED -> Unit // START follows
                ReliableChannel.Outcome.NAKED -> finish(
                    Phase.FAILED,
                    if (reason == "UNKNOWN") {
                        "This watch firmware cannot send its logs. Update the watch first."
                    } else {
                        "The watch refused the request ($reason)."
                    },
                )
                ReliableChannel.Outcome.TIMED_OUT -> finish(Phase.FAILED, "The watch did not answer.")
                ReliableChannel.Outcome.CANCELLED -> Unit // link lost: onLinkLost reports it
            }
        }
    }

    private fun onStart(m: InMessage) {
        val k = kind ?: return
        if (LogKind.fromWire(m.str(1)) != k) {
            Log.i(TAG, "Ignoring $m: left over from an earlier download")
            return
        }
        if (m.int(2) != k.recordSize) {
            finish(Phase.FAILED, "The watch's ${k.title.lowercase()} records are ${m.int(2)} bytes, not ${k.recordSize}.")
            return
        }
        handler.removeCallbacks(startTimeout)
        stream = LogStream(k.recordSize)
        watchNewest = m.long(4)
        // A START that replaces a running stream keeps what that stream delivered; records it
        // repeats are skipped by sequence number, and [overlap] is still set only if no record
        // arrived to compare with it.
        expected = received + m.int(3)
        LogState.setPhase(Phase.RECEIVING, "Receiving ${k.title.lowercase()}")
        publishProgress(force = true)
        armDataTimeout()
    }

    /** Keeps a checked record; false when the download had to restart instead. */
    private fun take(record: ByteArray): Boolean {
        val seq = LogBytes.seq(record)
        val known = overlap
        if (known != null) {
            overlap = null
            if (seq == LogBytes.seq(known)) {
                if (!record.contentEquals(known)) {
                    restartFromZero("the watch log was replaced since the last download")
                    return false
                }
                return true // already held
            }
        }
        if (seq <= lastSeq) return true
        // Numbers skipped: overwritten on the watch before this download reached them, or
        // unreadable there. Not counted for a first download (the ring has long wrapped).
        if (lastSeq > 0 && seq > lastSeq + 1) missing += seq - lastSeq - 1
        pending += record
        lastSeq = seq
        received++
        retries = 0 // progress: only failures in a row count
        return true
    }

    private fun onEnd(m: InMessage) {
        handler.removeCallbacks(dataTimeout)
        val s = stream
        if (s != null && s.hasPartial) {
            retryOrFail("the last record was cut short")
            return
        }
        // The watch's last record must be the last one kept, or the tail was lost.
        // LOG_STATE|END|count|last_seq: field 0 is the state word.
        if (m.int(1) > 0 && m.long(2) != lastSeq) {
            retryOrFail("the stream ended at #$lastSeq, the watch at #${m.long(2)}")
            return
        }
        val k = kind ?: return
        // Nothing newer and the watch's newest is older than ours: its log was erased.
        if (watchNewest < store.lastSeq(k) && pending.isEmpty()) {
            restartFromZero("the watch log was erased since the last download")
            return
        }
        if (!flush()) {
            finish(Phase.FAILED, saveError ?: "Could not save the log.")
            return
        }
        val total = store.count(k)
        val news = if (received == 0) "No new records" else "%,d new records".format(received)
        val gap = if (missing > 0) {
            " %,d records were missing on the watch (overwritten before this download, or unreadable).".format(missing)
        } else {
            ""
        }
        val replaced = if (restartedFromZero) {
            " The watch's log had been erased, so the phone's copy was replaced."
        } else {
            ""
        }
        finish(Phase.DONE, "$news. The phone has %,d records of the ${k.title.lowercase()}.$gap$replaced".format(total))
    }

    private fun onError(reason: String) {
        when (reason) {
            "MTU" -> if (packet > Protocol.LOG_PACKET_MIN) {
                Log.i(TAG, "Packets of $packet bytes were cut short; using ${Protocol.LOG_PACKET_MIN}")
                packet = Protocol.LOG_PACKET_MIN
                request()
            } else {
                finish(Phase.FAILED, "The watch could not send even small packets. ${keptNote()}")
            }
            "LINK" -> retryOrFail("the watch could not send for 10 s")
            "BUSY" -> finish(Phase.FAILED, "The watch is busy with a firmware update.")
            "NOLOG" -> finish(Phase.FAILED, "The watch's log storage is not working.")
            "SUBSCRIBE" -> finish(
                Phase.FAILED,
                "Log notifications are not switched on. Switch Bluetooth off and on at the watch, then try again.",
            )
            else -> finish(Phase.FAILED, "The watch reported an error ($reason). ${keptNote()}")
        }
    }

    private fun restartFromZero(why: String) {
        val k = kind ?: return
        if (restartedFromZero) {
            finish(Phase.FAILED, "The watch log keeps changing ($why).")
            return
        }
        Log.i(TAG, "Starting over: $why")
        restartedFromZero = true
        pending.clear()
        store.clear(k)
        received = 0
        missing = 0
        request()
    }

    private fun retryOrFail(why: String) {
        if (!LogState.busy) return
        if (++retries > MAX_RETRIES) {
            if (host.sessionActive) host.sendLogControl(Out.logAbort())
            finish(Phase.FAILED, "Data kept getting lost ($why). ${keptNote()}")
            return
        }
        Log.w(TAG, "Resuming after #$lastSeq: $why")
        request()
    }

    private fun armDataTimeout() {
        handler.removeCallbacks(dataTimeout)
        handler.postDelayed(dataTimeout, DATA_TIMEOUT_MS)
    }

    /** Writes pending records to the store; false (and [saveError]) if that failed. */
    private fun flush(): Boolean {
        val k = kind ?: return true
        if (pending.isEmpty()) return true
        return try {
            store.append(k, pending)
            pending.clear()
            true
        } catch (e: IOException) {
            Log.w(TAG, "Could not save log records", e)
            saveError = "Could not save the log on the phone: ${e.message ?: e.javaClass.simpleName}"
            pending.clear()
            false
        }
    }

    private fun publishProgress(force: Boolean) {
        val k = kind ?: return
        val now = SystemClock.elapsedRealtime()
        if (!force && now - lastPublish < PUBLISH_INTERVAL_MS) return
        lastPublish = now
        val elapsed = (now - startedAt).coerceAtLeast(1)
        val speed = (received.toLong() * k.recordSize * 1000 / elapsed).toInt()
        LogState.setProgress(received, expected.coerceAtLeast(received), speed)
    }

    private fun keptNote(): String =
        if (received > 0) "The %,d records received are kept.".format(received) else ""

    /** Every exit path: timers, connection priority, wake lock, final state. */
    private fun finish(phase: Phase, message: String) {
        transferId++
        handler.removeCallbacks(startTimeout)
        handler.removeCallbacks(dataTimeout)
        val saved = flush()
        stream = null
        overlap = null
        host.setLogPriority(false)
        host.holdLogWakeLock(false)
        publishProgress(force = true)
        LogState.setPhase(if (saved) phase else Phase.FAILED, if (saved) message.trim() else saveError ?: message)
    }

    companion object {
        private const val TAG = "LogDownloader"
        private const val START_TIMEOUT_MS = 10_000L
        private const val DATA_TIMEOUT_MS = 15_000L
        private const val MAX_RETRIES = 3
        private const val FLUSH_RECORDS = 512
        private const val PUBLISH_INTERVAL_MS = 250L
        /** `LOG_STATE|ERROR` reasons that only a transfer already sending can produce. */
        private val MID_TRANSFER_ERRORS = setOf("MTU", "LINK")

        /** Longest a download may hold the CPU awake (a full power log takes a few minutes). */
        const val WAKE_LOCK_LIMIT_MS = 15L * 60 * 1000
    }
}
