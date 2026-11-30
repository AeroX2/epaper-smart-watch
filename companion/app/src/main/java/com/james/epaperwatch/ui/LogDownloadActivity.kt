package com.james.epaperwatch.ui

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.graphics.Typeface
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import com.james.epaperwatch.WatchLinkService
import com.james.epaperwatch.data.WatchState
import com.james.epaperwatch.logs.LogBytes
import com.james.epaperwatch.logs.LogKind
import com.james.epaperwatch.logs.LogState
import com.james.epaperwatch.logs.LogState.Phase
import com.james.epaperwatch.logs.LogStore
import com.james.epaperwatch.ota.OtaState
import com.james.epaperwatch.protocol.Protocol
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/**
 * "Watch logs": download the watch's power and climate logs over Bluetooth and save them as
 * CSV. The download runs in [WatchLinkService] and this screen only renders [LogState], so it
 * survives rotation and the screen turning off.
 */
class LogDownloadActivity : Activity() {
    private lateinit var ui: Ui
    private lateinit var store: LogStore

    private lateinit var linkValue: TextView
    private val rows = HashMap<LogKind, Row>()
    private lateinit var progressBar: ProgressBar
    private lateinit var progressText: TextView
    private lateinit var statusText: TextView
    private lateinit var cancelButton: Button

    /** The log whose CSV is being saved (kept across the document picker). */
    private var saving: LogKind? = null

    private class Row(
        val held: TextView,
        val covers: TextView,
        val download: Button,
        val save: Button,
        val delete: Button,
    )

    private val stateListener: () -> Unit = { render() }
    /** Kind -> record count and the coverage text worked out for it. */
    private val coverageCache = HashMap<LogKind, Pair<Int, String>>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ui = Ui(this)
        store = LogStore(this)
        saving = savedInstanceState?.getString(STATE_SAVING)?.let { LogKind.fromWire(it) }
        window.statusBarColor = Ui.PAPER
        window.navigationBarColor = Ui.PAPER
        setContentView(build())
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        saving?.let { outState.putString(STATE_SAVING, it.wire) }
    }

    override fun onStart() {
        super.onStart()
        WatchState.addListener(stateListener)
        render()
    }

    override fun onStop() {
        WatchState.removeListener(stateListener)
        super.onStop()
    }

    @Deprecated("Platform Activity result API")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        val kind = saving
        val uri = data?.data
        if (requestCode == REQ_SAVE && resultCode == RESULT_OK && kind != null && uri != null) {
            writeCsv(kind, uri)
        }
        saving = null
    }

    // ------------------------------------------------------------------ actions

    private fun download(kind: LogKind) {
        val service = WatchLinkService.instance
        val error = if (service == null) "Watch is not connected" else service.startLogDownload(kind)
        if (error != null) toast(error)
        render()
    }

    private fun pickCsvTarget(kind: LogKind) {
        if (store.count(kind) == 0) return
        saving = kind
        val stamp = SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(Date())
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT)
            .addCategory(Intent.CATEGORY_OPENABLE)
            .setType("text/csv")
            .putExtra(Intent.EXTRA_TITLE, "${kind.fileName}-$stamp.csv")
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(intent, REQ_SAVE)
        } catch (e: Exception) {
            saving = null
            toast("No file picker available")
        }
    }

    /** Off the main thread: a full power log is about 2 MB of CSV. */
    private fun writeCsv(kind: LogKind, uri: Uri) {
        val app = applicationContext
        val main = Handler(Looper.getMainLooper())
        Thread {
            val message = try {
                val written = app.contentResolver.openOutputStream(uri, "wt")?.use { out ->
                    LogStore(app).writeCsv(kind, out)
                }
                if (written == null) "Could not open the file" else "Saved %,d records".format(written)
            } catch (e: Exception) {
                Log.w(TAG, "Could not write CSV", e)
                "Could not save: ${e.message ?: e.javaClass.simpleName}"
            }
            main.post { toast(message) }
        }.start()
    }

    private fun confirmDelete(kind: LogKind) {
        AlertDialog.Builder(this)
            .setTitle("Delete the phone's copy?")
            .setMessage(
                "Removes the %,d records of the ${kind.title.lowercase()} kept on this phone. ".format(store.count(kind)) +
                    "The watch keeps its own copy; the next download fetches whatever it still has.",
            )
            .setPositiveButton("Delete") { _, _ ->
                store.clear(kind)
                render()
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun cancelOrDismiss() {
        WatchLinkService.instance?.cancelLogDownload() ?: LogState.dismiss()
        render()
    }

    // ------------------------------------------------------------------ rendering

    private fun render() {
        val service = WatchLinkService.instance
        val connected = service?.sessionActive == true
        val supported = service?.logsSupported == true
        // The watch offers logs, but the phone did not find their characteristic.
        val offered = (service?.helloFlags ?: 0) and Protocol.FLAG_LOGS != 0
        val phase = LogState.phase
        val busy = LogState.busy

        linkValue.text = when {
            !connected -> "Not connected"
            supported -> "Ready"
            offered -> "Log characteristic missing"
            else -> "No log download (update the watch)"
        }

        for ((kind, row) in rows) {
            val count = store.count(kind)
            row.held.text = if (count == 0) "None" else "%,d records".format(count)
            // Reading the first and last record opens the file: only when the copy changed
            // (this runs several times a second during a download).
            val cached = coverageCache[kind]
            row.covers.text = if (cached != null && cached.first == count) {
                cached.second
            } else {
                coverage(kind).also { coverageCache[kind] = count to it }
            }
            val canDownload = connected && supported && !busy && !OtaState.busy
            setEnabled(row.download, canDownload)
            row.download.text = if (busy && LogState.kind == kind) "Downloading…" else "Download from watch"
            val canEdit = count > 0 && !(busy && LogState.kind == kind)
            setEnabled(row.save, canEdit)
            setEnabled(row.delete, canEdit)
        }

        val showProgress = phase == Phase.REQUESTING || phase == Phase.RECEIVING
        progressBar.visibility = if (showProgress) View.VISIBLE else View.GONE
        progressText.visibility = if (showProgress) View.VISIBLE else View.GONE
        if (showProgress) {
            val expected = LogState.expected
            progressBar.isIndeterminate = phase == Phase.REQUESTING || expected <= 0
            progressBar.max = expected.coerceAtLeast(1)
            progressBar.progress = LogState.received.coerceAtMost(progressBar.max)
            progressText.text = progressLine()
        }

        statusText.setTextColor(if (phase == Phase.FAILED) Ui.ALERT else Ui.INK)
        statusText.text = when (phase) {
            Phase.IDLE -> when {
                !connected -> "Connect the watch to download its logs."
                !supported && offered -> "The watch offers its logs, but this phone still has the " +
                    "watch's old service list. Switch Bluetooth off and on on the phone, then " +
                    "reconnect."
                !supported -> "This watch firmware cannot send its logs over Bluetooth. " +
                    "Update the watch, or read the logs over USB (tools/power_log.py)."
                else -> ""
            }
            else -> LogState.message
        }

        cancelButton.visibility = if (phase == Phase.IDLE) View.GONE else View.VISIBLE
        cancelButton.text = if (busy) "Cancel download" else "Dismiss"
    }

    private fun setEnabled(button: Button, enabled: Boolean) {
        button.isEnabled = enabled
        button.alpha = if (enabled) 1f else 0.4f
    }

    /** First and last record time, in the watch's local time (the records carry no zone). */
    private fun coverage(kind: LogKind): String {
        val first = store.firstRecord(kind)?.let(LogBytes::localEpoch) ?: return "—"
        val last = store.lastRecord(kind)?.let(LogBytes::localEpoch) ?: return "—"
        if (first == 0L || last == 0L) return "Watch clock was not set"
        val format = SimpleDateFormat("d MMM HH:mm", Locale.getDefault()).apply {
            timeZone = TimeZone.getTimeZone("UTC")
        }
        return format.format(Date(first * 1000)) + " – " + format.format(Date(last * 1000))
    }

    private fun progressLine(): String {
        val line = StringBuilder()
        line.append("%,d new records".format(LogState.received))
        if (LogState.expected > 0) line.append(" of about %,d".format(LogState.expected))
        val speed = LogState.bytesPerSecond
        if (speed > 0) line.append(String.format(Locale.US, " · %.1f kB/s", speed / 1000.0))
        return line.toString()
    }

    private fun toast(message: String) = Toast.makeText(this, message, Toast.LENGTH_LONG).show()

    // ------------------------------------------------------------------ layout

    private fun build(): View {
        val root = ui.column().apply {
            setPadding(ui.dp(22), ui.dp(24), ui.dp(22), ui.dp(40))
            setBackgroundColor(Ui.PAPER)
        }
        root.addView(ui.eyebrow("WATCH"))
        root.addView(ui.label("Watch logs", 30).apply {
            setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD))
            setPadding(0, ui.dp(4), 0, ui.dp(8))
        })
        root.addView(ui.note(
            "The watch writes a power record and a climate record every minute and keeps " +
                "about three weeks of each. Download fetches the records this phone does not " +
                "have yet. Save writes everything the phone holds as CSV, the same format as " +
                "the USB dump, for tools/power_log.py and tools/climate_log.py.",
        ))
        val details = ui.column().apply { setPadding(0, ui.dp(8), 0, ui.dp(4)) }
        linkValue = ui.keyValue(details, "Watch")
        root.addView(details)

        addRow(root, LogKind.POWER, "Sleep, wakes, display and radio use")
        addRow(root, LogKind.CLIMATE, "Temperature, humidity and movement")

        progressBar = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { setMargins(0, ui.dp(18), 0, ui.dp(4)) }
        }
        root.addView(progressBar)
        progressText = ui.label("", 12, Ui.MUTED, mono = true).apply { setLineSpacing(0f, 1.2f) }
        root.addView(progressText)
        statusText = ui.label("", 14).apply {
            setPadding(0, ui.dp(12), 0, ui.dp(8))
            setLineSpacing(0f, 1.2f)
        }
        root.addView(statusText)
        cancelButton = ui.button("Cancel download", primary = false) { cancelOrDismiss() }
        root.addView(cancelButton)

        return ScrollView(this).apply {
            isFillViewport = true
            setBackgroundColor(Ui.PAPER)
            addView(root, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        }
    }

    private fun addRow(root: LinearLayout, kind: LogKind, subtitle: String) {
        root.addView(ui.section(kind.title.uppercase(Locale.ROOT), subtitle))
        val details = ui.column()
        val held = ui.keyValue(details, "On this phone")
        val covers = ui.keyValue(details, "Covers")
        root.addView(details)
        val download = ui.button("Download from watch") { download(kind) }
        root.addView(download)
        val save = ui.button("Save as CSV…", primary = false) { pickCsvTarget(kind) }
        val delete = ui.button("Delete phone copy", primary = false) { confirmDelete(kind) }
        root.addView(ui.row(save, delete))
        rows[kind] = Row(held, covers, download, save, delete)
    }

    private companion object {
        const val TAG = "LogDownload"
        const val REQ_SAVE = 1
        const val STATE_SAVING = "saving"
    }
}
