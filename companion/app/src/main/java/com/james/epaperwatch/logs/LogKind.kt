package com.james.epaperwatch.logs

/**
 * The two logs the watch keeps in its external flash (PROTOCOL.md "Log download"). [wire] is
 * the `LOG_BEGIN` name, [recordSize] the size of one record as stored.
 */
enum class LogKind(val wire: String, val recordSize: Int, val title: String, val fileName: String) {
    POWER("POWER", 64, "Power log", "power_log"),
    CLIMATE("CLIMATE", 32, "Climate log", "climate_log"),
    ;

    companion object {
        fun fromWire(name: String): LogKind? = entries.firstOrNull { it.wire == name }
    }
}

/** Little-endian field access shared by the stream, the store and the CSV writer. */
internal object LogBytes {
    fun u8(b: ByteArray, at: Int): Int = b[at].toInt() and 0xFF
    fun s8(b: ByteArray, at: Int): Int = b[at].toInt()
    fun u16(b: ByteArray, at: Int): Int = u8(b, at) or (u8(b, at + 1) shl 8)
    fun s16(b: ByteArray, at: Int): Int = u16(b, at).toShort().toInt()
    fun u32(b: ByteArray, at: Int): Long =
        (u16(b, at).toLong()) or (u16(b, at + 2).toLong() shl 16)

    /** Every record starts with its sequence number. */
    fun seq(record: ByteArray): Long = u32(record, 0)

    /** RTC local time when written (seconds, 0 = clock not set); same offset in both kinds. */
    fun localEpoch(record: ByteArray): Long = u32(record, 4)
}
