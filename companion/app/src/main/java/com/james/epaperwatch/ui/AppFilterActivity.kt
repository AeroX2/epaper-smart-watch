package com.james.epaperwatch.ui

import android.app.Activity
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.Editable
import android.text.TextUtils
import android.text.TextWatcher
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.Switch
import android.widget.TextView
import com.james.epaperwatch.R
import com.james.epaperwatch.WatchNotificationListener
import com.james.epaperwatch.data.Prefs

/**
 * Per-app notification filter: every app that has posted a forwardable notification, with a
 * search box, a "forward" switch and a "hide text" (private) checkbox.
 */
class AppFilterActivity : Activity() {
    private lateinit var ui: Ui
    private lateinit var prefs: Prefs
    private lateinit var statusWarning: TextView
    private lateinit var searchBox: EditText
    private lateinit var listContainer: LinearLayout
    private var changed = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ui = Ui(this)
        prefs = Prefs(this)

        setContentView(
            ui.screen(
                scrollId = R.id.app_filter_scroll,
                eyebrow = "NOTIFICATIONS",
                title = "Apps",
                showBack = true,
                onBack = { finish() },
            ) {
                addView(ui.note(
                    "Apps appear here after they post a notification. Switch an app off to stop " +
                        "forwarding it. \"Hide text\" sends only the app and title, never the message.",
                ))

                statusWarning = ui.label("", 13, ui.alert).apply {
                    setPadding(0, ui.dp(4), 0, ui.dp(10))
                    setLineSpacing(0f, 1.2f)
                    visibility = View.GONE
                }
                addView(statusWarning)

                searchBox = EditText(this@AppFilterActivity).apply {
                    hint = "Filter apps…"
                    setTextColor(ui.ink)
                    setHintTextColor(ui.muted)
                    textSize = 15f
                    isSingleLine = true
                    minHeight = ui.dp(48)
                    minimumHeight = ui.dp(48)
                    setPadding(ui.dp(12), ui.dp(10), ui.dp(12), ui.dp(10))
                    background = GradientDrawable().apply {
                        setColor(ui.card)
                        setStroke(ui.dp(1), ui.line)
                        cornerRadius = ui.dp(6).toFloat()
                    }
                    layoutParams = LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                    ).apply { setMargins(0, ui.dp(4), 0, ui.dp(12)) }
                    addTextChangedListener(object : TextWatcher {
                        override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) = Unit
                        override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) = Unit
                        override fun afterTextChanged(s: Editable?) = populateApps()
                    })
                }
                addView(searchBox)

                listContainer = ui.column()
                addView(listContainer)
            },
        )
    }

    override fun onResume() {
        super.onResume()
        val access = WatchNotificationListener.isEnabled(this)
        val forwarding = prefs.forwardNotifications
        statusWarning.text = when {
            !access -> "Notification access is off. Grant it on the main screen so apps can be forwarded."
            !forwarding -> "Notification forwarding is currently switched off on the main screen."
            else -> ""
        }
        statusWarning.visibility = if (statusWarning.text.isNotEmpty()) View.VISIBLE else View.GONE
        populateApps()
    }

    override fun onPause() {
        super.onPause()
        if (changed) {
            WatchNotificationListener.reevaluate()
            changed = false
        }
    }

    private fun populateApps() {
        listContainer.removeAllViews()
        val allApps = prefs.knownApps.entries.sortedBy { it.value.lowercase() }
        searchBox.visibility = if (allApps.isEmpty()) View.GONE else View.VISIBLE
        if (allApps.isEmpty()) {
            listContainer.addView(
                ui.label("No apps yet. Grant notification access and wait for a notification.", 14, ui.muted).apply {
                    setPadding(0, ui.dp(20), 0, 0)
                },
            )
            return
        }
        val query = searchBox.text?.toString()?.trim()?.lowercase().orEmpty()
        val filtered = if (query.isEmpty()) {
            allApps
        } else {
            allApps.filter { (pkg, label) ->
                label.lowercase().contains(query) || pkg.lowercase().contains(query)
            }
        }
        if (filtered.isEmpty()) {
            listContainer.addView(
                ui.label("No apps match \"$query\".", 14, ui.muted).apply {
                    setPadding(0, ui.dp(12), 0, 0)
                },
            )
            return
        }
        val denied = prefs.deniedApps
        val private = prefs.privateApps
        for ((pkg, label) in filtered) {
            listContainer.addView(appRow(pkg, label, pkg !in denied, pkg in private))
        }
    }

    private fun appRow(pkg: String, label: String, forwarded: Boolean, hidden: Boolean): LinearLayout {
        val names = ui.column().apply {
            addView(ui.label(label, 15).apply {
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            })
            addView(ui.label(pkg, 11, ui.muted, mono = true).apply {
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                setPadding(0, ui.dp(2), 0, 0)
            })
        }
        val hide = CheckBox(this).apply {
            text = "Hide text"
            textSize = 13f
            setTextColor(ui.muted)
            minHeight = ui.dp(48)
            minimumHeight = ui.dp(48)
            contentDescription = "Hide text for $label"
            isChecked = hidden
            isEnabled = forwarded
            alpha = if (forwarded) 1f else 0.45f
            setOnCheckedChangeListener { _, on ->
                prefs.setPrivate(pkg, on)
                changed = true
            }
        }
        val forward = Switch(this).apply {
            isChecked = forwarded
            minHeight = ui.dp(48)
            minimumHeight = ui.dp(48)
            minWidth = ui.dp(48)
            minimumWidth = ui.dp(48)
            contentDescription = "Forward $label"
            setOnCheckedChangeListener { _, on ->
                prefs.setDenied(pkg, !on)
                hide.isEnabled = on
                hide.alpha = if (on) 1f else 0.45f
                changed = true
            }
        }
        val topRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            addView(names, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f).apply {
                marginEnd = ui.dp(12)
            })
            addView(forward)
        }
        return ui.column().apply {
            setPadding(0, ui.dp(8), 0, ui.dp(8))
            addView(topRow)
            addView(hide, LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { topMargin = ui.dp(2) })
            addView(View(this@AppFilterActivity).apply {
                setBackgroundColor(ui.line)
                layoutParams = LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ui.dp(1),
                ).apply { topMargin = ui.dp(6) }
            })
        }
    }
}
