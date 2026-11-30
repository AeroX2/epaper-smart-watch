package com.james.epaperwatch.bridge

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.media.Ringtone
import android.media.RingtoneManager
import android.os.Build
import android.os.Handler
import android.os.VibrationAttributes
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.util.Log
import com.james.epaperwatch.data.Prefs
import com.james.epaperwatch.data.WatchState
import kotlin.math.ceil

/**
 * FIND_PHONE: rings the default alarm sound on the alarm stream (so it bypasses ringer mode),
 * vibrates, and shows a notification with a Stop action. Stops on FIND_PHONE|0, the Stop
 * action, or after [MAX_RING_MS].
 *
 * A phone whose alarm volume is low or zero would ring silently, so while ringing the alarm
 * stream is raised to at least [MIN_VOLUME_FRACTION] of its maximum and put back on [stop]
 * (every stop path: watch, Stop action, auto-stop, service shutdown). The previous volume is
 * also kept in prefs, so a process death while ringing is repaired by [restoreVolumeIfLeftRaised].
 */
class FindPhoneRinger(
    private val context: Context,
    private val handler: Handler,
    private val stopIntent: Intent,
) {
    private val prefs = Prefs(context)
    private var ringtone: Ringtone? = null
    private var audioFocusRequest: AudioFocusRequest? = null
    private var ringing = false
    private val autoStop = Runnable { stop() }
    private val loopCheck = object : Runnable {
        override fun run() {
            if (!ringing) return
            val tone = ringtone ?: return
            try {
                if (!tone.isPlaying) tone.play()
            } catch (e: Exception) {
                Log.w(TAG, "Ringtone replay failed", e)
            }
            handler.postDelayed(this, LOOP_CHECK_MS)
        }
    }

    fun start() {
        if (ringing) return
        ringing = true
        isRinging = true
        raiseVolume()
        val attrs = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_ALARM)
            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
            .build()
        requestAudioFocus(attrs)
        val uri = RingtoneManager.getDefaultUri(RingtoneManager.TYPE_ALARM)
            ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
        val tone = RingtoneManager.getRingtone(context, uri)
        if (tone != null) {
            tone.audioAttributes = attrs
            if (Build.VERSION.SDK_INT >= 28) {
                tone.isLooping = true
            } else {
                handler.postDelayed(loopCheck, LOOP_CHECK_MS)
            }
            try {
                tone.play()
            } catch (e: Exception) {
                Log.w(TAG, "Ringtone failed", e)
            }
        }
        ringtone = tone
        vibrate()
        showNotification()
        handler.postDelayed(autoStop, MAX_RING_MS)
        WatchState.notifyChanged()
    }

    fun stop() {
        handler.removeCallbacks(autoStop)
        handler.removeCallbacks(loopCheck)
        if (!ringing) return
        ringing = false
        isRinging = false
        try {
            ringtone?.stop()
        } catch (_: Exception) {
        }
        ringtone = null
        abandonAudioFocus()
        restoreVolume()
        vibrator()?.cancel()
        context.getSystemService(NotificationManager::class.java)?.cancel(NOTIFICATION_ID)
        WatchState.notifyChanged()
    }

    private fun requestAudioFocus(attrs: AudioAttributes) {
        val audio = context.getSystemService(AudioManager::class.java) ?: return
        val request = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT)
            .setAudioAttributes(attrs)
            .build()
        try {
            audio.requestAudioFocus(request)
            audioFocusRequest = request
        } catch (e: RuntimeException) {
            Log.w(TAG, "Could not request audio focus", e)
        }
    }

    private fun abandonAudioFocus() {
        val request = audioFocusRequest ?: return
        audioFocusRequest = null
        try {
            context.getSystemService(AudioManager::class.java)?.abandonAudioFocusRequest(request)
        } catch (e: RuntimeException) {
            Log.w(TAG, "Could not abandon audio focus", e)
        }
    }

    /** Call at service start: undo a raise that a killed process could not undo. */
    fun restoreVolumeIfLeftRaised() {
        if (!ringing) restoreVolume()
    }

    private fun raiseVolume() {
        val audio = context.getSystemService(AudioManager::class.java) ?: return
        try {
            val max = audio.getStreamMaxVolume(AudioManager.STREAM_ALARM)
            val current = audio.getStreamVolume(AudioManager.STREAM_ALARM)
            val wanted = ceil(max * MIN_VOLUME_FRACTION).toInt().coerceIn(1, max)
            if (current >= wanted) return
            audio.setStreamVolume(AudioManager.STREAM_ALARM, wanted, 0)
            prefs.findPhoneSavedVolume = current
            prefs.findPhoneRaisedVolume = wanted
        } catch (e: RuntimeException) {
            // e.g. SecurityException under some Do Not Disturb policies: ring at what we have.
            Log.w(TAG, "Could not raise the alarm volume", e)
        }
    }

    private fun restoreVolume() {
        val saved = prefs.findPhoneSavedVolume
        if (saved < 0) return
        val raised = prefs.findPhoneRaisedVolume
        prefs.findPhoneSavedVolume = -1
        val audio = context.getSystemService(AudioManager::class.java) ?: return
        try {
            // If the user changed the volume while it rang, their choice stands.
            if (audio.getStreamVolume(AudioManager.STREAM_ALARM) == raised) {
                audio.setStreamVolume(AudioManager.STREAM_ALARM, saved, 0)
            }
        } catch (e: RuntimeException) {
            Log.w(TAG, "Could not restore the alarm volume", e)
        }
    }

    private fun vibrator(): Vibrator? = if (Build.VERSION.SDK_INT >= 31) {
        context.getSystemService(VibratorManager::class.java)?.defaultVibrator
    } else {
        @Suppress("DEPRECATION")
        context.getSystemService(Context.VIBRATOR_SERVICE) as? Vibrator
    }

    private fun vibrate() {
        val vibrator = vibrator() ?: return
        val effect = VibrationEffect.createWaveform(longArrayOf(0, 700, 500), 0)
        if (Build.VERSION.SDK_INT >= 33) {
            vibrator.vibrate(effect, VibrationAttributes.createForUsage(VibrationAttributes.USAGE_ALARM))
        } else {
            @Suppress("DEPRECATION")
            vibrator.vibrate(
                effect,
                AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ALARM).build(),
            )
        }
    }

    private fun showNotification() {
        val nm = context.getSystemService(NotificationManager::class.java) ?: return
        nm.createNotificationChannel(
            NotificationChannel(CHANNEL_ID, "Find my phone", NotificationManager.IMPORTANCE_HIGH)
                .apply { setSound(null, null) },
        )
        val stop = PendingIntent.getService(
            context, 2, stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        val notification = Notification.Builder(context, CHANNEL_ID)
            .setSmallIcon(android.R.drawable.ic_lock_idle_alarm)
            .setContentTitle("Your watch is looking for this phone")
            .setContentText("Tap Stop to silence")
            .setCategory(Notification.CATEGORY_ALARM)
            .setOngoing(true)
            .setContentIntent(stop)
            .setDeleteIntent(stop)
            .addAction(Notification.Action.Builder(null, "Stop", stop).build())
            .build()
        try {
            nm.notify(NOTIFICATION_ID, notification)
        } catch (e: SecurityException) {
            Log.w(TAG, "Cannot post find-phone notification", e)
        }
    }

    companion object {
        private const val TAG = "FindPhone"
        private const val CHANNEL_ID = "find-phone"
        private const val NOTIFICATION_ID = 72
        private const val MAX_RING_MS = 2L * 60 * 1000
        private const val LOOP_CHECK_MS = 1_500L
        private const val MIN_VOLUME_FRACTION = 0.7

        /** True while Find Phone is actively ringing; observed by [com.james.epaperwatch.ui.MainActivity]. */
        @Volatile
        var isRinging: Boolean = false
            private set
    }
}
