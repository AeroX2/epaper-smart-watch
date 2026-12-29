package com.james.epaperwatch.bridge

import android.app.Notification
import android.app.PendingIntent
import android.os.SystemClock
import android.service.notification.StatusBarNotification
import android.util.Log
import com.james.epaperwatch.protocol.Out
import com.james.epaperwatch.protocol.OutMessage

/**
 * Keeps a ringing alarm in step between the phone and the watch (PROTOCOL.md `ALARM`,
 * `ALARM_STOP`). The watch rings at the phone's next alarm by itself; this only ends it.
 *
 * A clock app shows its ringing alarm as a notification of category alarm with a full-screen
 * intent and Dismiss / Snooze buttons. When it goes away (dismissed or snoozed on the phone),
 * the watch is told to stop. When the alarm is stopped or snoozed on the watch, the matching
 * button of that notification is pressed. The watch may ring a little before the phone, so a
 * request from the watch that finds no ringing alarm is kept for [PENDING_MS] and applied to
 * an alarm that starts ringing meanwhile.
 *
 * Sleep as Android also announces its alarm starting, snoozed and dismissed (its Intent API,
 * [onSleepAsAndroid]); those events are used as well, since its notification does not
 * reliably show a snooze. A stop that finds no session with the watch is kept for
 * [STOP_KEEP_MS] and sent first thing in the next one ([sessionMessage]).
 *
 * Runs on the main thread (notification listener, receivers and link service callbacks).
 */
object AlarmSync {
    enum class Action { DISMISS, SNOOZE }

    private const val TAG = "AlarmSync"
    private const val PENDING_MS = 60_000L
    private const val STOP_KEEP_MS = 5 * 60_000L
    /** Longest snooze Sleep as Android offers, plus margin: see [saaQuiet]. */
    private const val SAA_QUIET_MAX_MS = 90 * 60_000L

    const val SAA_PACKAGE = "com.urbandroid.sleep"
    const val SAA_ALARM_START = "com.urbandroid.sleep.alarmclock.ALARM_ALERT_START_AUTO"
    const val SAA_SNOOZED = "com.urbandroid.sleep.alarmclock.ALARM_SNOOZE_CLICKED_ACTION_AUTO"
    const val SAA_DISMISSED = "com.urbandroid.sleep.alarmclock.ALARM_ALERT_DISMISS_AUTO"

    /** Words in button titles, by what the button does (clock apps do not mark them otherwise). */
    private val SNOOZE_WORDS = setOf("snooze")
    private val DISMISS_WORDS = setOf("dismiss", "stop", "off", "done")
    private val NOT_LETTERS = Regex("[^\\p{L}]+")

    /**
     * Sends to the watch (set by the link service; null while it is not running). Returns
     * false when there is no session, so nothing was sent.
     */
    @Volatile var sender: ((OutMessage) -> Boolean)? = null

    /** Keys of ringing alarm notifications now shown. */
    private val ringing = HashSet<String>()
    /** Keys whose button was pressed for the watch: it already knows they ended. */
    private val endedByWatch = HashSet<String>()
    private var pending: Action? = null
    private var pendingAt = 0L
    /** When an ALARM_STOP found no session (0 = none waiting). */
    private var stopPendingAt = 0L
    /** When a Sleep as Android button was pressed for the watch. */
    private var saaPressedAt = 0L
    /**
     * Sleep as Android was snoozed or dismissed and has not announced a new ring: its
     * notification is not taken for a ringing alarm meanwhile (since [saaQuietAt]).
     */
    private var saaQuiet = false
    private var saaQuietAt = 0L

    /** The listener (re)connected: start from what is shown now. */
    fun seed(ownPackage: String, active: Array<StatusBarNotification>) {
        ringing.clear()
        endedByWatch.clear()
        active.filter { isRingingAlarm(ownPackage, it) }.forEach { ringing += it.key }
    }

    fun onPosted(ownPackage: String, sbn: StatusBarNotification) {
        if (!isRingingAlarm(ownPackage, sbn)) {
            // Some alarm apps (Sleep as Android) keep the notification and turn it into
            // something else once the alarm is dismissed, so it is never removed.
            if (sbn.key in ringing) onRemoved(sbn)
            return
        }
        if (ringing.add(sbn.key)) {
            endedByWatch.remove(sbn.key)
            stopPendingAt = 0 // a new ring: an older stop no longer applies
        }
        val action = pending ?: return
        if (SystemClock.elapsedRealtime() - pendingAt > PENDING_MS) {
            pending = null
            return
        }
        pending = null
        Log.i(TAG, "Applying the watch's $action to the alarm that just started")
        press(sbn, action)
    }

    fun onRemoved(sbn: StatusBarNotification) {
        if (!ringing.remove(sbn.key)) return
        if (endedByWatch.remove(sbn.key)) return
        if (ringing.isEmpty()) sendStop("Phone alarm stopped on the phone; telling the watch")
    }

    /** One of Sleep as Android's alarm events ([SAA_ALARM_START], [SAA_SNOOZED], [SAA_DISMISSED]). */
    fun onSleepAsAndroid(action: String) {
        val now = SystemClock.elapsedRealtime()
        if (action == SAA_ALARM_START) {
            Log.i(TAG, "Sleep as Android alarm started")
            saaQuiet = false
            stopPendingAt = 0
            return
        }
        if (action != SAA_SNOOZED && action != SAA_DISMISSED) return
        val word = if (action == SAA_SNOOZED) "snoozed" else "dismissed"
        saaQuiet = true
        saaQuietAt = now
        val keys = ringing.filter { isSaaKey(it) }
        val byWatch = keys.any { it in endedByWatch } ||
            (saaPressedAt != 0L && now - saaPressedAt < PENDING_MS)
        ringing.removeAll(keys.toSet())
        endedByWatch.removeAll(keys.toSet())
        saaPressedAt = 0
        if (byWatch) {
            Log.i(TAG, "Sleep as Android alarm $word from the watch")
            return
        }
        // Another app's alarm still ringing keeps the watch going, as for notifications.
        if (ringing.isNotEmpty()) return
        // Sent even if no ringing notification was seen: a dismissed upcoming alarm or a
        // notification that never looked like an alarm still has to end it on the watch.
        sendStop("Sleep as Android alarm $word on the phone; telling the watch")
    }

    /** An ALARM_STOP that found no session and is still fresh, for the start of this one. */
    fun sessionMessage(): OutMessage? {
        val at = stopPendingAt
        stopPendingAt = 0
        if (at == 0L || SystemClock.elapsedRealtime() - at > STOP_KEEP_MS) return null
        Log.i(TAG, "Sending the ALARM_STOP that missed the last session")
        return Out.alarmStop()
    }

    /** `ALARM|DISMISS` or `ALARM|SNOOZE` from the watch. */
    fun fromWatch(word: String, active: Array<StatusBarNotification>, ownPackage: String) {
        val action = when (word) {
            "DISMISS" -> Action.DISMISS
            "SNOOZE" -> Action.SNOOZE
            else -> {
                Log.w(TAG, "Unknown alarm action from the watch: $word")
                return
            }
        }
        stopPendingAt = 0
        val targets = active.filter { isRingingAlarm(ownPackage, it) }
        if (targets.isEmpty()) {
            // Not ringing on the phone (yet): apply it if it starts within a minute.
            pending = action
            pendingAt = SystemClock.elapsedRealtime()
            return
        }
        pending = null
        targets.forEach { press(it, action) }
    }

    private fun sendStop(why: String) {
        Log.i(TAG, why)
        if (sender?.invoke(Out.alarmStop()) == true) {
            stopPendingAt = 0
            return
        }
        Log.i(TAG, "No session with the watch; keeping ALARM_STOP for the next one")
        stopPendingAt = SystemClock.elapsedRealtime()
    }

    private fun press(sbn: StatusBarNotification, action: Action) {
        val button = pick(sbn.notification.actions, action)
        if (button == null) {
            Log.w(TAG, "No $action button on ${sbn.packageName}'s alarm notification")
            return
        }
        try {
            button.send()
            endedByWatch += sbn.key
            if (sbn.packageName == SAA_PACKAGE) saaPressedAt = SystemClock.elapsedRealtime()
        } catch (e: PendingIntent.CanceledException) {
            Log.w(TAG, "$action button of ${sbn.packageName} no longer works", e)
        }
    }

    /** The button for [action], by its title; for Dismiss also "the one that is not Snooze". */
    internal fun pickIndex(titles: List<String>, action: Action): Int {
        val words = titles.map { it.lowercase().split(NOT_LETTERS).toSet() }
        val isSnooze = words.map { w -> w.any { it in SNOOZE_WORDS } }
        if (action == Action.SNOOZE) return isSnooze.indexOf(true)
        val named = words.indices.firstOrNull { i -> !isSnooze[i] && words[i].any { it in DISMISS_WORDS } }
        if (named != null) return named
        // Two buttons, one of them Snooze: the other one ends the alarm.
        return if (titles.size == 2 && isSnooze.count { it } == 1) isSnooze.indexOf(false) else -1
    }

    private fun pick(actions: Array<Notification.Action>?, action: Action): PendingIntent? {
        if (actions.isNullOrEmpty()) return null
        val index = pickIndex(actions.map { it.title?.toString().orEmpty() }, action)
        return actions.getOrNull(index)?.actionIntent
    }

    /** Notification keys are `user|package|id|tag|uid`. */
    private fun isSaaKey(key: String): Boolean = key.split('|').getOrNull(1) == SAA_PACKAGE

    private fun isRingingAlarm(ownPackage: String, sbn: StatusBarNotification): Boolean {
        val n = sbn.notification ?: return false
        if (sbn.packageName == SAA_PACKAGE && saaQuiet) {
            // Its snoozed notification can look like the ringing one: wait for its next ring.
            if (SystemClock.elapsedRealtime() - saaQuietAt < SAA_QUIET_MAX_MS) return false
            saaQuiet = false
        }
        return sbn.packageName != ownPackage &&
            (n.category == Notification.CATEGORY_ALARM || sbn.packageName in ALARM_APPS) &&
            n.fullScreenIntent != null
    }

    /** Alarm apps whose ringing notification may not be marked as an alarm. */
    private val ALARM_APPS = setOf(SAA_PACKAGE)
}
