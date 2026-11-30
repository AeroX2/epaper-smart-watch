package com.james.epaperwatch.ui

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.os.Build
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.style.ForegroundColorSpan
import android.text.style.RelativeSizeSpan
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Switch
import android.widget.TextView
import android.widget.Toast
import com.james.epaperwatch.R

/** Shows a long toast on [this] context. */
fun Context.toast(message: String) = Toast.makeText(this, message, Toast.LENGTH_LONG).show()

/** Tiny programmatic view kit in the app's paper / ink / cobalt style (light & dark aware). */
class Ui(private val context: Context) {
    val paper: Int = context.getColor(R.color.paper)
    val card: Int = context.getColor(R.color.card)
    val ink: Int = context.getColor(R.color.ink)
    val muted: Int = context.getColor(R.color.muted)
    val line: Int = context.getColor(R.color.line)
    val cobalt: Int = context.getColor(R.color.cobalt)
    val cobaltText: Int = context.getColor(R.color.cobalt_text)
    val onPrimary: Int = context.getColor(R.color.on_primary)
    val alert: Int = context.getColor(R.color.alert)
    val ripplePrimary: Int = context.getColor(R.color.ripple_primary)
    val rippleSecondary: Int = context.getColor(R.color.ripple_secondary)

    private val condensedBold: Typeface = Typeface.create("sans-serif-condensed", Typeface.BOLD)
    private val mediumTypeface: Typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)

    fun dp(value: Int): Int = (value * context.resources.displayMetrics.density + 0.5f).toInt()

    fun column(): LinearLayout = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL }

    /**
     * Pads [view] by its base padding plus system bars (and display cutouts on API 30+).
     */
    fun applySystemBarInsets(
        view: View,
        baseLeft: Int = view.paddingLeft,
        baseTop: Int = view.paddingTop,
        baseRight: Int = view.paddingRight,
        baseBottom: Int = view.paddingBottom,
    ) {
        view.setPadding(baseLeft, baseTop, baseRight, baseBottom)
        view.setOnApplyWindowInsetsListener { v, insets ->
            val left: Int
            val top: Int
            val right: Int
            val bottom: Int
            if (Build.VERSION.SDK_INT >= 30) {
                val bars = insets.getInsets(
                    WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout(),
                )
                left = bars.left
                top = bars.top
                right = bars.right
                bottom = bars.bottom
            } else {
                @Suppress("DEPRECATION")
                left = insets.systemWindowInsetLeft
                @Suppress("DEPRECATION")
                top = insets.systemWindowInsetTop
                @Suppress("DEPRECATION")
                right = insets.systemWindowInsetRight
                @Suppress("DEPRECATION")
                bottom = insets.systemWindowInsetBottom
            }
            v.setPadding(baseLeft + left, baseTop + top, baseRight + right, baseBottom + bottom)
            insets
        }
        view.requestApplyInsets()
    }

    /**
     * Shared screen chrome: scrollable container with a stable [scrollId] (preserving scroll
     * position across rotation), system bar insets, optional Back action, eyebrow and title.
     */
    fun screen(
        scrollId: Int,
        eyebrow: String,
        title: String,
        showBack: Boolean = false,
        onBack: (() -> Unit)? = null,
        content: LinearLayout.() -> Unit,
    ): ScrollView {
        val root = column().apply {
            setBackgroundColor(paper)
            applySystemBarInsets(this, dp(22), dp(24), dp(22), dp(40))
        }
        if (showBack && onBack != null) {
            val back = TextView(context).apply {
                text = "← Back"
                textSize = 14f
                setTextColor(cobaltText)
                typeface = mediumTypeface
                gravity = Gravity.CENTER_VERTICAL
                minHeight = dp(48)
                minimumHeight = dp(48)
                minWidth = dp(48)
                minimumWidth = dp(48)
                setPadding(0, dp(4), dp(16), dp(4))
                contentDescription = "Navigate up"
                background = RippleDrawable(ColorStateList.valueOf(rippleSecondary), null, null)
                isClickable = true
                isFocusable = true
                setOnClickListener {
                    it.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
                    onBack()
                }
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                ).apply { bottomMargin = dp(4) }
            }
            root.addView(back)
        }
        root.addView(eyebrow(eyebrow))
        root.addView(label(title, if (showBack) 30 else 32).apply {
            typeface = condensedBold
            setPadding(0, dp(4), 0, dp(if (showBack) 8 else 16))
            if (Build.VERSION.SDK_INT >= 28) isAccessibilityHeading = true
        })
        root.content()
        return ScrollView(context).apply {
            id = scrollId
            isFillViewport = true
            setBackgroundColor(paper)
            addView(
                root,
                ViewGroup.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                ),
            )
        }
    }

    fun label(value: CharSequence, size: Int, color: Int = ink, mono: Boolean = false): TextView =
        TextView(context).apply {
            text = value
            textSize = size.toFloat()
            setTextColor(color)
            includeFontPadding = false
            if (mono) typeface = Typeface.MONOSPACE
        }

    fun eyebrow(value: String): TextView = label(value, 11, cobaltText, mono = true).apply {
        letterSpacing = 0.14f
    }

    fun section(title: String, subtitle: String): View = column().apply {
        setPadding(0, dp(30), 0, dp(10))
        if (Build.VERSION.SDK_INT >= 28) isAccessibilityHeading = true
        addView(eyebrow(title))
        addView(label(subtitle, 19).apply {
            typeface = condensedBold
            setPadding(0, dp(3), 0, 0)
        })
    }

    fun note(value: CharSequence): TextView = label(value, 12, muted).apply {
        setPadding(0, dp(2), 0, dp(8))
        setLineSpacing(0f, 1.15f)
    }

    fun button(text: String, primary: Boolean = true, action: () -> Unit): Button =
        actionButton(text, primary) { action() }

    /**
     * A button whose action gets the button itself, so it can show that it is working (see
     * [setBusy]). Every button ripples and gives a haptic tick when pressed, so a press is
     * never silent.
     */
    fun actionButton(text: String, primary: Boolean = true, action: (Button) -> Unit): Button =
        Button(context).apply {
            this.text = text
            isAllCaps = false
            textSize = 14f
            setTextColor(if (primary) onPrimary else ink)
            val fill = GradientDrawable().apply {
                setColor(if (primary) cobalt else line)
                cornerRadius = dp(6).toFloat()
            }
            val ripple = if (primary) ripplePrimary else rippleSecondary
            background = RippleDrawable(ColorStateList.valueOf(ripple), fill, null)
            stateListAnimator = null
            setPadding(dp(12), dp(4), dp(12), dp(4))
            setOnClickListener {
                it.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
                action(this)
            }
            // At least 50 dp, taller when a large font size or a second line needs it.
            minHeight = dp(50)
            minimumHeight = dp(50)
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { setMargins(0, dp(4), 0, dp(4)) }
        }

    /** Prominent alert-colored button (e.g. "Stop ringing"). */
    fun alertButton(text: String, action: () -> Unit): Button =
        actionButton(text, primary = true) { action() }.apply {
            setTextColor(onPrimary)
            val fill = GradientDrawable().apply {
                setColor(alert)
                cornerRadius = dp(6).toFloat()
            }
            background = RippleDrawable(ColorStateList.valueOf(ripplePrimary), fill, null)
        }

    /** Consistent enabled/disabled visual state for buttons. */
    fun setEnabled(button: Button, enabled: Boolean) {
        button.isEnabled = enabled
        button.alpha = if (enabled) 1f else 0.42f
    }

    /** Shows [working] on a disabled, dimmed button; `null` restores [label] and enables it. */
    fun setBusy(button: Button, label: CharSequence, working: CharSequence?) {
        button.isEnabled = working == null
        button.alpha = if (working == null) 1f else 0.55f
        button.text = working ?: label
    }

    fun row(vararg views: View): LinearLayout = LinearLayout(context).apply {
        orientation = LinearLayout.HORIZONTAL
        isBaselineAligned = false
        layoutParams = LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
        ).apply { setMargins(0, dp(4), 0, dp(4)) }
        views.forEachIndexed { index, view ->
            addView(view, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1f).apply {
                if (index > 0) marginStart = dp(8)
            })
        }
    }

    fun switchRow(title: String, subtitle: String? = null, onChange: (Switch, Boolean) -> Unit): Switch =
        Switch(context).apply {
            text = if (subtitle == null) {
                title
            } else {
                SpannableStringBuilder(title).apply {
                    append('\n')
                    val start = length
                    append(subtitle)
                    setSpan(RelativeSizeSpan(0.82f), start, length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
                    setSpan(ForegroundColorSpan(muted), start, length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE)
                }
            }
            textSize = 15f
            setTextColor(ink)
            minHeight = dp(48)
            minimumHeight = dp(48)
            setPadding(0, dp(10), 0, dp(10))
            setOnCheckedChangeListener { view, checked -> onChange(view as Switch, checked) }
        }

    /** A two-column "label  value" line grouped for accessibility. Returns the value view. */
    fun keyValue(parent: LinearLayout, key: String): TextView {
        val value = label("—", 14, ink, mono = true).apply { gravity = Gravity.END }
        val line = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(5), 0, dp(5))
            isFocusable = true
            if (Build.VERSION.SDK_INT >= 28) isScreenReaderFocusable = true
            addView(label(key, 13, muted), LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            addView(value)
        }
        parent.addView(line)
        return value
    }
}
