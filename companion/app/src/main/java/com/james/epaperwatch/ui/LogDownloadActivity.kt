package com.james.epaperwatch.ui

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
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
import android.widget.TextView
import android.widget.Toast
import com.james.epaperwatch.R
import com.james.epaperwatch.WatchLinkService
import com.james.epaperwatch.data.WatchState
import com.james.epaperwatch.logs.EventLog
import com.james.epaperwatch.logs.LogKind
import com.james.epaperwatch.logs.LogState
import com.james.epaperwatch.logs.LogState.Phase
import com.james.epaperwatch.logs.LogStore
import com.james.epaperwatch.logs.SendLog
import com.james.epaperwatch.ota.OtaState
import com.james.epaperwatch.protocol.Protocol
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/**
 * "Watch logs": download the watch's power and climate logs over Bluetooth and save them as
 * CSV. The download runs in [WatchLinkService] and this screen only renders [LogState], so it
 * survives rotation and the screen turning off.
 *
 * Also saves the phone's own send log ([SendLog]) as a text file.
 */
class LogDownloadActivity : Activity() {
    private lateinit var ui: Ui
    private lateinit var store: LogStore

    private lateinit var linkValue: TextView
    private val rows = HashMap<LogKind, Row>()
    private data class DisplaySummary(val count: Int, val coverage: String)
    private var summaries = emptyMap<LogKind, DisplaySummary>()
    private var loadedRevision = -1L
    private val scope = CoroutineScope(Dispatchers.Main.immediate + Job())
    private var summaryJob: Job? = null
    private lateinit var progressBar: ProgressBar
    private lateinit var progressText: TextView
    private lateinit var statusText: TextView
    private lateinit var cancelButton: Button

    /** The log whose CSV target is being picked (kept across the document picker). */
    private var saving: LogKind? = null
    /** The log currently being exported to CSV off the main thread. */
    private var exportingKind: LogKind? = null
    private var activeDialog: AlertDialog? = null

    private lateinit var sendLog: EventLog
    private lateinit var sendHeld: TextView
    private lateinit var sendSave: Button
    private lateinit var sendDelete: Button
    private var exportingSendLog = false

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
        sendLog = SendLog.store(this)
        saving = savedInstanceState?.getString(STATE_SAVING)?.let { LogKind.fromWire(it) }
        setContentView(build())
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        saving?.let { outState.putString(STATE_SAVING, it.wire) }
    }

    override fun onStart() {
        super.onStart()
        loadedRevision = -1L
        WatchState.addListener(stateListener)
        render()
    }

    override fun onStop() {
        WatchState.removeListener(stateListener)
        summaryJob?.cancel()
        summaryJob = null
        super.onStop()
    }

    override fun onDestroy() {
        activeDialog?.dismiss()
        activeDialog = null
        scope.cancel()
        super.onDestroy()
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
        if (requestCode == REQ_SAVE_SEND_LOG && resultCode == RESULT_OK && uri != null) {
            writeSendLog(uri)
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
        if (exportingKind != null) return
        if ((summaries[kind]?.count ?: 0) == 0) return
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
        exportingKind = kind
        render()
        Thread {
            val message = try {
                val written = app.contentResolver.openOutputStream(uri, "wt")?.use { out ->
                    LogStore(app).writeCsv(kind, out)
                }
                when (written) {
                    null -> "Could not open the file"
                    1 -> "Saved 1 record"
                    else -> "Saved %,d records".format(written)
                }
            } catch (e: Exception) {
                Log.w(TAG, "Could not write CSV", e)
                "Could not save: ${e.message ?: e.javaClass.simpleName}"
            }
            main.post {
                Toast.makeText(app, message, Toast.LENGTH_LONG).show()
                if (!isDestroyed && !isFinishing) {
                    exportingKind = null
                    render()
                }
            }
        }.start()
    }

    private fun confirmDelete(kind: LogKind) {
        val count = summaries[kind]?.count ?: 0
        if (count == 0) return
        val countText = if (count == 1) "1 record" else "%,d records".format(count)
        activeDialog?.dismiss()
        activeDialog = AlertDialog.Builder(this)
            .setTitle("Delete the phone's copy?")
            .setMessage(
                "Removes $countText of the ${kind.title.lowercase()} kept on this phone. " +
                    "The watch keeps its own copy; the next download fetches whatever it still has.",
            )
            .setPositiveButton("Delete") { _, _ ->
                scope.launch {
                    withContext(Dispatchers.IO) { store.clear(kind) }
                    loadedRevision = -1L
                    render()
                }
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun pickSendLogTarget() {
        if (exportingSendLog) return
        val stamp = SimpleDateFormat("yyyyMMdd-HHmm", Locale.US).format(Date())
        val intent = Intent(Intent.ACTION_CREATE_DOCUMENT)
            .addCategory(Intent.CATEGORY_OPENABLE)
            .setType("text/plain")
            .putExtra(Intent.EXTRA_TITLE, "phone-send-log-$stamp.txt")
        try {
            @Suppress("DEPRECATION")
            startActivityForResult(intent, REQ_SAVE_SEND_LOG)
        } catch (e: Exception) {
            toast("No file picker available")
        }
    }

    private fun writeSendLog(uri: Uri) {
        val app = applicationContext
        val main = Handler(Looper.getMainLooper())
        exportingSendLog = true
        render()
        Thread {
            val message = try {
                val bytes = app.contentResolver.openOutputStream(uri, "wt")?.use { out ->
                    SendLog.store(app).writeTo(out)
                }
                if (bytes == null) "Could not open the file" else "Saved %,d kB".format((bytes + 1023) / 1024)
            } catch (e: Exception) {
                Log.w(TAG, "Could not write the send log", e)
                "Could not save: ${e.message ?: e.javaClass.simpleName}"
            }
            main.post {
                Toast.makeText(app, message, Toast.LENGTH_LONG).show()
                if (!isDestroyed && !isFinishing) {
                    exportingSendLog = false
                    render()
                }
            }
        }.start()
    }

    private fun confirmDeleteSendLog() {
        activeDialog?.dismiss()
        activeDialog = AlertDialog.Builder(this)
            .setTitle("Delete the phone log?")
            .setMessage("Removes the record of what this phone sent to the watch. It starts again at once.")
            .setPositiveButton("Delete") { _, _ ->
                scope.launch {
                    withContext(Dispatchers.IO) { sendLog.clear() }
                    render()
                }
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
        refreshSummariesIfChanged()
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
            val summary = summaries[kind]
            val count = summary?.count ?: 0
            row.held.text = when {
                summary == null -> "—"
                count == 0 -> "None"
                count == 1 -> "1 record"
                else -> "%,d records".format(count)
            }
            row.covers.text = summary?.coverage ?: "—"
            val exportingThis = exportingKind == kind
            val downloadingThis = busy && LogState.kind == kind
            val canDownload = connected && supported && !busy && !OtaState.busy && !exportingThis
            ui.setEnabled(row.download, canDownload)
            row.download.text = if (downloadingThis) "Downloading…" else "Download from watch"
            val canEdit = count > 0 && !downloadingThis && !exportingThis
            ui.setEnabled(row.save, canEdit)
            row.save.text = if (exportingThis) "Saving…" else "Save as CSV…"
            ui.setEnabled(row.delete, canEdit)
        }

        val sendBytes = sendLog.sizeBytes()
        sendHeld.text = if (sendBytes == 0L) "None" else "%,d kB".format((sendBytes + 1023) / 1024)
        ui.setEnabled(sendSave, sendBytes > 0 && !exportingSendLog)
        sendSave.text = if (exportingSendLog) "Saving…" else "Save phone log…"
        ui.setEnabled(sendDelete, sendBytes > 0 && !exportingSendLog)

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

        statusText.setTextColor(if (phase == Phase.FAILED) ui.alert else ui.ink)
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

    private fun refreshSummariesIfChanged() {
        val revision = LogStore.revision
        if (revision == loadedRevision || summaryJob?.isActive == true) return
        // Avoid repeated disk scans on 250 ms progress ticks once initial metadata is loaded.
        if (loadedRevision != -1L && LogState.busy) return
        summaryJob = scope.launch {
            summaries = withContext(Dispatchers.IO) {
                LogKind.entries.associateWith { kind ->
                    val s = store.summary(kind)
                    DisplaySummary(s.count, coverage(s))
                }
            }
            loadedRevision = revision
            summaryJob = null
            render()
        }
    }

    /** First and last record time, in the watch's local time (the records carry no zone). */
    private fun coverage(summary: LogStore.Summary): String {
        if (summary.count == 0) return "—"
        val first = summary.firstEpoch ?: return "—"
        val last = summary.lastEpoch ?: return "—"
        if (first == 0L && last == 0L) return "Watch clock was not set"
        val format = SimpleDateFormat("d MMM HH:mm", Locale.getDefault()).apply {
            timeZone = TimeZone.getTimeZone("UTC")
        }
        return when {
            first == 0L -> "Until " + format.format(Date(last * 1000))
            last == 0L -> "From " + format.format(Date(first * 1000))
            else -> format.format(Date(first * 1000)) + " – " + format.format(Date(last * 1000))
        }
    }

    private fun progressLine(): String {
        val line = StringBuilder()
        val n = LogState.received
        line.append(if (n == 1) "1 new record" else "%,d new records".format(n))
        if (LogState.expected > 0) line.append(" of about %,d".format(LogState.expected))
        val speed = LogState.bytesPerSecond
        if (speed > 0) line.append(String.format(Locale.US, " · %.1f kB/s", speed / 1000.0))
        return line.toString()
    }

    // ------------------------------------------------------------------ layout

    private fun build(): View = ui.screen(
        scrollId = R.id.logs_scroll,
        eyebrow = "WATCH",
        title = "Watch logs",
        showBack = true,
        onBack = { finish() },
    ) {
        addView(ui.note(
            "The watch writes a power record and a climate record every minute and keeps " +
                "about three weeks of each. Download fetches the records this phone does not " +
                "have yet. Save writes everything the phone holds as CSV, the same format as " +
                "the USB dump, for tools/power_log.py and tools/climate_log.py.",
        ))
        val details = ui.column().apply { setPadding(0, ui.dp(8), 0, ui.dp(4)) }
        linkValue = ui.keyValue(details, "Watch")
        addView(details)

        addRow(this, LogKind.POWER, "Sleep, wakes, display and radio use")
        addRow(this, LogKind.CLIMATE, "Temperature, humidity and movement")

        addView(ui.section("PHONE LOG", "What this phone sent to the watch, and when"))
        addView(ui.note(
            "Every message with its outcome and timing, connection changes, Doze, and which " +
                "app each forwarded notification came from (never its text). The newest few " +
                "days are kept.",
        ))
        val sendDetails = ui.column()
        sendHeld = ui.keyValue(sendDetails, "On this phone")
        addView(sendDetails)
        sendSave = ui.button("Save phone log…", primary = false) { pickSendLogTarget() }
        sendDelete = ui.button("Delete phone log", primary = false) { confirmDeleteSendLog() }
        addView(ui.row(sendSave, sendDelete))

        progressBar = ProgressBar(this@LogDownloadActivity, null, android.R.attr.progressBarStyleHorizontal).apply {
            layoutParams = LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
            ).apply { setMargins(0, ui.dp(18), 0, ui.dp(4)) }
        }
        addView(progressBar)
        progressText = ui.label("", 12, ui.muted, mono = true).apply {
            setLineSpacing(0f, 1.2f)
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
        }
        addView(progressText)
        statusText = ui.label("", 14).apply {
            setPadding(0, ui.dp(12), 0, ui.dp(8))
            setLineSpacing(0f, 1.2f)
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
        }
        addView(statusText)
        cancelButton = ui.button("Cancel download", primary = false) { cancelOrDismiss() }
        addView(cancelButton)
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
        const val REQ_SAVE_SEND_LOG = 2
        const val STATE_SAVING = "saving"
    }
}
