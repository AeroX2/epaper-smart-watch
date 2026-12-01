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
 * Runs on the main thread (notification listener and link service callbacks).
 */
object AlarmSync {
    enum class Action { DISMISS, SNOOZE }

    private const val TAG = "AlarmSync"
    private const val PENDING_MS = 60_000L

    /** Words in button titles, by what the button does (clock apps do not mark them otherwise). */
    private val SNOOZE_WORDS = setOf("snooze")
    private val DISMISS_WORDS = setOf("dismiss", "stop", "off", "done")
    private val NOT_LETTERS = Regex("[^\\p{L}]+")

    /** Sends to the watch (set by the link service; null while it is not running). */
    @Volatile var sender: ((OutMessage) -> Unit)? = null

    /** Keys of ringing alarm notifications now shown. */
    private val ringing = HashSet<String>()
    /** Keys whose button was pressed for the watch: it already knows they ended. */
    private val endedByWatch = HashSet<String>()
    private var pending: Action? = null
    private var pendingAt = 0L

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
        if (ringing.add(sbn.key)) endedByWatch.remove(sbn.key)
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
        if (ringing.isEmpty()) {
            Log.i(TAG, "Phone alarm stopped on the phone; telling the watch")
            sender?.invoke(Out.alarmStop())
        }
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

    private fun press(sbn: StatusBarNotification, action: Action) {
        val button = pick(sbn.notification.actions, action)
        if (button == null) {
            Log.w(TAG, "No $action button on ${sbn.packageName}'s alarm notification")
            return
        }
        try {
            button.send()
            endedByWatch += sbn.key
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

    private fun isRingingAlarm(ownPackage: String, sbn: StatusBarNotification): Boolean {
        val n = sbn.notification ?: return false
        return sbn.packageName != ownPackage &&
            (n.category == Notification.CATEGORY_ALARM || sbn.packageName in ALARM_APPS) &&
            n.fullScreenIntent != null
    }

    /** Alarm apps whose ringing notification may not be marked as an alarm. */
    private val ALARM_APPS = setOf("com.urbandroid.sleep")
}
