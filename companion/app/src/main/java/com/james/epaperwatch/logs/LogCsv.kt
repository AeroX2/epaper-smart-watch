package com.james.epaperwatch.logs

import com.james.epaperwatch.logs.LogBytes.s16
import com.james.epaperwatch.logs.LogBytes.s8
import com.james.epaperwatch.logs.LogBytes.u16
import com.james.epaperwatch.logs.LogBytes.u32
import com.james.epaperwatch.logs.LogBytes.u8

/**
 * The same CSV the watch prints on its USB console (`c` / `*`, between the BEGIN and END
 * lines), so `code/tools/power_log.py --csv` and `climate_log.py --csv` read the phone's copy.
 * Record layouts: `code/include/watch_power_log.h`, `code/include/watch_climate_log.h`.
 */
object LogCsv {
    const val POWER_HEADER =
        "seq,local_epoch,uptime_s,interval_s,type,flags,stop_ms,idle_ms," +
            "awake_ms,sleeps,stops,wake_rtc,wake_button,wake_accel,wake_battery," +
            "wake_radio,wake_usb,wake_other,battery_mv,battery_pct,busy_seen," +
            "blocks_seen,renders,display_cs,ble_rx,ble_tx"

    const val CLIMATE_HEADER =
        "seq,local_epoch,uptime_s,temperature_c,humidity_pct,pressure_pa," +
            "accel_x_g,accel_y_g,accel_z_g,accel_temp_c,steps,battery_mv,renders," +
            "flags"

    fun header(kind: LogKind): String = when (kind) {
        LogKind.POWER -> POWER_HEADER
        LogKind.CLIMATE -> CLIMATE_HEADER
    }

    fun line(kind: LogKind, record: ByteArray): String = when (kind) {
        LogKind.POWER -> powerLine(record)
        LogKind.CLIMATE -> climateLine(record)
    }

    fun powerLine(r: ByteArray): String {
        val fields = ArrayList<Long>(26)
        fields += u32(r, 0) // seq
        fields += u32(r, 4) // local_epoch
        fields += u32(r, 8) // uptime_s
        fields += u16(r, 12).toLong() // interval_s
        fields += u8(r, 14).toLong() // type
        fields += u8(r, 15).toLong() // flags
        fields += u32(r, 16) // stop_ms
        fields += u32(r, 20) // idle_ms
        fields += u32(r, 24) // awake_ms
        fields += u16(r, 28).toLong() // sleeps
        fields += u16(r, 30).toLong() // stops
        for (cause in 0 until 7) fields += u16(r, 32 + cause * 2).toLong() // wake[]
        fields += u16(r, 46).toLong() // battery_mv
        fields += u8(r, 48).toLong() // battery_pct
        fields += u8(r, 49).toLong() // busy_seen
        fields += u16(r, 50).toLong() // blocks_seen
        fields += u16(r, 52).toLong() // renders
        fields += u16(r, 54).toLong() // display_cs
        fields += u16(r, 56).toLong() // ble_rx
        fields += u16(r, 58).toLong() // ble_tx
        return fields.joinToString(",")
    }

    fun climateLine(r: ByteArray): String = listOf(
        u32(r, 0).toString(), // seq
        u32(r, 4).toString(), // local_epoch
        u32(r, 8).toString(), // uptime_s
        fixed(s16(r, 12).toLong(), 100, 2), // temperature, 0.01 C
        fixed(u16(r, 14).toLong(), 100, 2), // humidity, 0.01 %RH
        (u16(r, 16) * 2L).toString(), // pressure, units of 2 Pa
        fixed(s8(r, 18) * 15625L, 1_000_000, 6), // accel x, 1/64 g
        fixed(s8(r, 19) * 15625L, 1_000_000, 6),
        fixed(s8(r, 20) * 15625L, 1_000_000, 6),
        fixed(s8(r, 21) * 5L, 10, 1), // die temperature, 0.5 C
        u16(r, 22).toString(), // steps
        u16(r, 24).toString(), // battery_mv
        u8(r, 26).toString(), // renders
        u8(r, 27).toString(), // flags
    ).joinToString(",")

    /** Fixed point as the firmware prints it: sign, whole part, zero-padded fraction. */
    internal fun fixed(value: Long, scale: Long, places: Int): String {
        val sign = if (value < 0) "-" else ""
        val magnitude = kotlin.math.abs(value)
        val fraction = (magnitude % scale).toString().padStart(places, '0')
        return "$sign${magnitude / scale}.$fraction"
    }
}
