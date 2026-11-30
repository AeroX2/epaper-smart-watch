package com.james.epaperwatch.bridge

import android.Manifest
import android.content.ContentUris
import android.content.Context
import android.content.pm.PackageManager
import android.database.ContentObserver
import android.os.CancellationSignal
import android.os.Handler
import android.os.OperationCanceledException
import android.provider.CalendarContract
import android.util.Log
import com.james.epaperwatch.data.Prefs
import com.james.epaperwatch.protocol.Out
import com.james.epaperwatch.protocol.OutMessage
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * EVENT source: the next visible, non-all-day, non-declined event starting within 24 h.
 * Watches the calendar provider and re-evaluates when the reported event starts. That moment
 * can be hours away, so it is armed through [scheduleWake] (a Doze-safe alarm owned by the
 * service, which then calls [refresh] again) rather than a Handler delay.
 */
class CalendarBridge(
    private val context: Context,
    private val handler: Handler,
    private val scheduleWake: (delayMs: Long) -> Unit,
    private val cancelWake: () -> Unit,
    private val onChange: () -> Unit,
) {
    private var observing = false
    private data class Event(val begin: Long, val title: String)
    private val scope = CoroutineScope(Dispatchers.Main.immediate + Job())
    private var query: Job? = null
    private var cancellation: CancellationSignal? = null
    private var next: Event? = null
    val loading: Boolean get() = cancellation != null
    private val notify = Runnable { onChange() }

    private val observer = object : ContentObserver(handler) {
        override fun onChange(selfChange: Boolean) {
            handler.removeCallbacks(notify)
            handler.postDelayed(notify, 2_000L)
        }
    }

    fun isEnabled(): Boolean = Prefs(context).calendarEnabled && hasPermission(context)

    /** Start or stop observing according to the current setting. */
    fun refreshRegistration() {
        if (isEnabled() && !observing) {
            try {
                context.contentResolver.registerContentObserver(
                    CalendarContract.CONTENT_URI, true, observer,
                )
                observing = true
            } catch (e: SecurityException) {
                Log.w(TAG, "Calendar observer refused", e)
            }
        } else if (!isEnabled() && observing) {
            context.contentResolver.unregisterContentObserver(observer)
            observing = false
        }
    }

    fun stop() {
        disconnect()
        scope.cancel()
        if (observing) context.contentResolver.unregisterContentObserver(observer)
        observing = false
    }

    fun disconnect() {
        cancelPending()
        next = null
    }

    private fun cancelPending() {
        query?.cancel()
        query = null
        cancellation?.cancel()
        cancellation = null
        handler.removeCallbacks(notify)
        cancelWake()
    }

    /** Last known, unexpired event for the ordered session burst and state retries. */
    fun eventMessage(): OutMessage {
        val event = next?.takeIf { it.begin >= System.currentTimeMillis() && isEnabled() }
        return Out.event((event?.begin ?: 0L) / 1000, EventTitle.shorten(event?.title))
    }

    fun refresh(onReady: (OutMessage) -> Unit) {
        cancelPending()
        if (!isEnabled()) {
            next = null
            onReady(eventMessage())
            return
        }
        val signal = CancellationSignal()
        cancellation = signal
        query = scope.launch {
            val event = withContext(Dispatchers.IO) { loadNext(signal) }
            cancellation = null
            next = event
            event?.let {
                scheduleWake((it.begin - System.currentTimeMillis() + 1000L).coerceAtLeast(1000L))
            }
            onReady(eventMessage())
        }
    }

    private fun loadNext(signal: CancellationSignal): Event? {
        val now = System.currentTimeMillis()
        val uri = CalendarContract.Instances.CONTENT_URI.buildUpon().also {
            ContentUris.appendId(it, now)
            ContentUris.appendId(it, now + DAY_MS)
        }.build()
        val projection = arrayOf(CalendarContract.Instances.BEGIN, CalendarContract.Instances.TITLE)
        val selection = "${CalendarContract.Instances.VISIBLE} = 1 AND " +
            "${CalendarContract.Instances.ALL_DAY} = 0 AND " +
            "${CalendarContract.Instances.BEGIN} >= ? AND " +
            "${CalendarContract.Instances.SELF_ATTENDEE_STATUS} != " +
            "${CalendarContract.Attendees.ATTENDEE_STATUS_DECLINED} AND " +
            "(${CalendarContract.Instances.STATUS} IS NULL OR " +
            "${CalendarContract.Instances.STATUS} != ${CalendarContract.Events.STATUS_CANCELED})"
        try {
            context.contentResolver.query(
                uri, projection, selection, arrayOf(now.toString()),
                "${CalendarContract.Instances.BEGIN} ASC", signal,
            )?.use { cursor ->
                if (cursor.moveToFirst()) {
                    val begin = cursor.getLong(0)
                    val title = cursor.getString(1)
                    return Event(begin, title?.takeIf { it.isNotBlank() } ?: "Event")
                }
            }
        } catch (_: OperationCanceledException) {
            return null
        } catch (e: Exception) {
            Log.w(TAG, "Calendar query failed", e)
        }
        return null
    }

    companion object {
        private const val TAG = "CalendarBridge"
        private const val DAY_MS = 24L * 60 * 60 * 1000

        fun hasPermission(context: Context) =
            context.checkSelfPermission(Manifest.permission.READ_CALENDAR) ==
                PackageManager.PERMISSION_GRANTED
    }
}

/**
 * The watch has two short lines for an event, so a title loses any bracketed aside:
 * "Singles (Also corporate games training)" becomes "Singles". A title that is only
 * a bracket is kept as it is.
 */
object EventTitle {
    fun shorten(title: String?): String? {
        if (title == null) return null
        val cut = title.indexOfAny(charArrayOf('(', '['))
        if (cut <= 0) return title
        val kept = title.substring(0, cut).trimEnd(' ', '-', ':', ',', '/', '|')
        return kept.ifBlank { title }
    }
}
