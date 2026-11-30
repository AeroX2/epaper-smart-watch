package com.james.epaperwatch.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.util.TypedValue
import android.view.View
import com.james.epaperwatch.R
import java.time.LocalDate
import java.time.format.DateTimeFormatter
import java.time.format.TextStyle
import java.util.Locale

/** Round "watch face" showing link state and the watch battery. */
class StatusDialView(context: Context) : View(context) {
    var headline = "—"
    var caption = ""
    var connected = false
    /** 0..100, or -1 if unknown. */
    var battery = -1

    private val cardColor = context.getColor(R.color.card)
    private val inkColor = context.getColor(R.color.ink)
    private val lineColor = context.getColor(R.color.line)
    private val mutedColor = context.getColor(R.color.muted)
    private val accentColor = context.getColor(R.color.cobalt_text)

    private val monoBold = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        textAlign = Paint.Align.CENTER
    }
    private val arc = RectF()

    /** Updates displayed state and refreshes accessibility description and canvas. */
    fun update(headline: String, caption: String, connected: Boolean, battery: Int) {
        this.headline = headline
        this.caption = caption
        this.connected = connected
        this.battery = battery
        contentDescription = buildString {
            if (battery >= 0) {
                append("Watch battery ").append(battery).append(" percent")
            } else {
                append(headline)
            }
            if (caption.isNotEmpty()) append(", ").append(caption)
        }
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val cx = width / 2f
        val cy = height / 2f
        val r = minOf(width, height) * 0.44f

        fillPaint.color = cardColor
        canvas.drawCircle(cx, cy, r, fillPaint)
        strokePaint.strokeWidth = r * 0.03f
        strokePaint.strokeCap = Paint.Cap.BUTT
        strokePaint.color = inkColor
        canvas.drawCircle(cx, cy, r, strokePaint)

        // Battery ring.
        val ringR = r * 0.88f
        arc.set(cx - ringR, cy - ringR, cx + ringR, cy + ringR)
        strokePaint.strokeWidth = r * 0.06f
        strokePaint.strokeCap = Paint.Cap.ROUND
        strokePaint.color = lineColor
        canvas.drawArc(arc, 135f, 270f, false, strokePaint)
        if (battery >= 0) {
            strokePaint.color = if (connected) accentColor else mutedColor
            canvas.drawArc(arc, 135f, 270f * battery.coerceIn(0, 100) / 100f, false, strokePaint)
        }

        textPaint.typeface = monoBold
        textPaint.letterSpacing = 0f
        textPaint.color = inkColor
        textPaint.textSize = r * 0.34f
        canvas.drawText(headline, cx, cy + r * 0.08f, textPaint)

        val upper = caption.uppercase(Locale.ROOT)
        textPaint.typeface = Typeface.MONOSPACE
        textPaint.letterSpacing = 0.1f
        textPaint.color = if (connected) accentColor else mutedColor
        var captionSize = r * 0.11f
        textPaint.textSize = captionSize
        // Fit within the inner chord at y = cy + 0.32r so long labels never touch the ring.
        val maxCaptionWidth = r * 1.42f
        val measured = textPaint.measureText(upper)
        if (measured > maxCaptionWidth && measured > 0f) {
            captionSize *= maxCaptionWidth / measured
            textPaint.textSize = captionSize
        }
        canvas.drawText(upper, cx, cy + r * 0.32f, textPaint)
        textPaint.letterSpacing = 0f
    }
}

/** Seven-day step bars, oldest on the left. */
class HistoryChartView(context: Context) : View(context) {
    private var days: List<Pair<String, Int>> = emptyList()
    private var dayLabels: List<String> = emptyList()

    private val inkColor = context.getColor(R.color.ink)
    private val mutedColor = context.getColor(R.color.muted)
    private val lineColor = context.getColor(R.color.line)
    private val accentColor = context.getColor(R.color.cobalt_text)

    private val barPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        textAlign = Paint.Align.CENTER
        typeface = Typeface.MONOSPACE
    }
    private val bar = RectF()
    private val parser = DateTimeFormatter.ofPattern("yyyyMMdd", Locale.US)
    private val spokenDate = DateTimeFormatter.ofPattern("EEE d MMM", Locale.getDefault())

    init {
        contentDescription = "No step history yet"
    }

    fun setData(data: List<Pair<String, Int>>) {
        days = data.takeLast(7)
        dayLabels = days.map { (day, _) -> formatDayLabel(day) }
        contentDescription = if (days.isEmpty()) {
            "No step history yet"
        } else {
            days.joinToString { (day, steps) ->
                val readable = try {
                    LocalDate.parse(day, parser).format(spokenDate)
                } catch (_: Exception) {
                    day
                }
                "$readable: $steps steps"
            }
        }
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val dm = resources.displayMetrics
        val density = dm.density
        val sp11 = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 11f, dm)
        val sp12 = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 12f, dm)

        if (days.isEmpty()) {
            textPaint.color = mutedColor
            textPaint.textSize = sp12
            canvas.drawText("No history yet", width / 2f, height / 2f, textPaint)
            return
        }
        val max = days.maxOf { it.second }.coerceAtLeast(1)
        val slot = width / 7f
        val labelH = sp11 + 8 * density
        val valueH = sp11 + 6 * density
        val chartH = (height - labelH - valueH).coerceAtLeast(4 * density)
        val minTick = 2 * density
        days.forEachIndexed { i, (_, steps) ->
            val x = slot * (i + 7 - days.size)
            val isZero = steps <= 0
            val h = if (isZero) minTick else (chartH * steps / max).coerceAtLeast(minTick)
            bar.set(x + slot * 0.2f, valueH + chartH - h, x + slot * 0.8f, valueH + chartH)
            barPaint.color = when {
                isZero -> lineColor
                i == days.lastIndex -> accentColor
                else -> inkColor
            }
            canvas.drawRoundRect(bar, 3 * density, 3 * density, barPaint)

            textPaint.color = mutedColor
            textPaint.textSize = sp11
            canvas.drawText(compact(steps), x + slot / 2, bar.top - 4 * density, textPaint)
            canvas.drawText(dayLabels[i], x + slot / 2, height - 4 * density, textPaint)
        }
    }

    private fun compact(steps: Int): String = when {
        steps >= 100_000 -> "${(steps + 500) / 1000}k"
        steps >= 10_000 -> {
            val tenths = (steps + 50) / 100
            if (tenths % 10 == 0) "${tenths / 10}k" else "${tenths / 10}.${tenths % 10}k"
        }
        else -> steps.toString()
    }

    private fun formatDayLabel(day: String): String = try {
        LocalDate.parse(day, parser).dayOfWeek.getDisplayName(TextStyle.SHORT, Locale.getDefault())
    } catch (_: Exception) {
        day.takeLast(2)
    }
}
