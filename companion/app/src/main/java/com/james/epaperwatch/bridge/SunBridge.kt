package com.james.epaperwatch.bridge

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.location.Location
import android.location.LocationManager
import android.util.Log
import com.james.epaperwatch.data.Prefs
import com.james.epaperwatch.protocol.Out
import com.james.epaperwatch.protocol.OutMessage
import java.time.LocalDate
import java.time.ZoneId
import java.util.Locale
import kotlin.math.acos
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.tan

/** Sunrise and sunset for a place and day (NOAA's simplified solar position equations). */
object SunTimes {
    /** Minutes after local midnight, sunrise first, or null on a polar day or night. */
    fun compute(date: LocalDate, zone: ZoneId, latitude: Double, longitude: Double): Pair<Int, Int>? {
        val gamma = 2.0 * Math.PI / 365.0 * (date.dayOfYear - 1)
        val equationOfTime = 229.18 * (0.000075 + 0.001868 * cos(gamma) - 0.032077 * sin(gamma) -
            0.014615 * cos(2 * gamma) - 0.040849 * sin(2 * gamma))
        val declination = 0.006918 - 0.399912 * cos(gamma) + 0.070257 * sin(gamma) -
            0.006758 * cos(2 * gamma) + 0.000907 * sin(2 * gamma) -
            0.002697 * cos(3 * gamma) + 0.00148 * sin(3 * gamma)
        val lat = Math.toRadians(latitude)
        // 90.833 degrees: refraction and the sun's radius, the usual definition.
        val cosHourAngle = cos(Math.toRadians(90.833)) / (cos(lat) * cos(declination)) -
            tan(lat) * tan(declination)
        if (cosHourAngle !in -1.0..1.0) return null
        val hourAngle = Math.toDegrees(acos(cosHourAngle))
        val offsetMinutes =
            zone.rules.getOffset(date.atTime(12, 0).atZone(zone).toInstant()).totalSeconds / 60
        fun local(utcMinutes: Double) =
            Math.floorMod(Math.round(utcMinutes).toInt() + offsetMinutes, 1440)
        val rise = local(720.0 - 4.0 * (longitude + hourAngle) - equationOfTime)
        val set = local(720.0 - 4.0 * (longitude - hourAngle) - equationOfTime)
        return if (set - rise >= 60) rise to set else null
    }
}

/**
 * SUN source: today's sunrise and sunset at the phone's last known location. The location is
 * approximate and kept in [Prefs]; it is refreshed whenever the app is opened (background
 * location access is not needed, and a stale fix is fine: sunrise barely moves with it).
 */
class SunBridge(private val prefs: Prefs) {
    fun message(): OutMessage? {
        if (!prefs.sunEnabled) return null
        val lat = prefs.sunLatitude ?: return null
        val lon = prefs.sunLongitude ?: return null
        val (rise, set) = SunTimes.compute(LocalDate.now(), ZoneId.systemDefault(), lat, lon)
            ?: return null
        return Out.sun(rise, set)
    }

    /** Human-readable sunrise–sunset range for today, or null if no location fix is stored. */
    fun todaySummary(): String? = todaySummary(prefs)

    companion object {
        private const val TAG = "SunBridge"

        fun hasPermission(context: Context) =
            context.checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) ==
                PackageManager.PERMISSION_GRANTED

        fun todaySummary(prefs: Prefs): String? {
            val lat = prefs.sunLatitude ?: return null
            val lon = prefs.sunLongitude ?: return null
            val (rise, set) = SunTimes.compute(LocalDate.now(), ZoneId.systemDefault(), lat, lon)
                ?: return null
            return "%02d:%02d – %02d:%02d".format(Locale.US, rise / 60, rise % 60, set / 60, set % 60)
        }

        /** Stores the newest last-known fix, if any. True when the stored place changed. */
        fun refreshLocation(context: Context, prefs: Prefs): Boolean {
            if (!hasPermission(context)) return false
            val manager = context.getSystemService(LocationManager::class.java) ?: return false
            // Per provider: with approximate location only, the GPS provider can refuse,
            // and that must not discard what the others have.
            val newest: Location = manager.allProviders.mapNotNull { provider ->
                try {
                    manager.getLastKnownLocation(provider)
                } catch (e: SecurityException) {
                    Log.w(TAG, "No access to the $provider location", e)
                    null
                }
            }.maxByOrNull { it.time } ?: return false
            // 0.01 degrees is about a kilometre: plenty for sunrise, and not a precise address.
            val lat = Math.round(newest.latitude * 100) / 100.0
            val lon = Math.round(newest.longitude * 100) / 100.0
            if (lat == prefs.sunLatitude && lon == prefs.sunLongitude) return false
            prefs.setSunLocation(lat, lon)
            return true
        }
    }
}
