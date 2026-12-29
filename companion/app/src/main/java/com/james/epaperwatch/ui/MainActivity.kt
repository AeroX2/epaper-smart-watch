package com.james.epaperwatch.ui

import android.Manifest
import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.text.format.DateUtils
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.Switch
import android.widget.TextView
import com.james.epaperwatch.R
import com.james.epaperwatch.WatchLinkService
import com.james.epaperwatch.WatchNotificationListener
import com.james.epaperwatch.bridge.CalendarBridge
import com.james.epaperwatch.bridge.FindPhoneRinger
import com.james.epaperwatch.bridge.PixelCameraShutter
import com.james.epaperwatch.bridge.SunBridge
import com.james.epaperwatch.data.Prefs
import com.james.epaperwatch.data.WatchState
import com.james.epaperwatch.health.StepSync
import com.james.epaperwatch.link.GattLink
import com.james.epaperwatch.logs.LogState
import com.james.epaperwatch.ota.OtaState
import com.james.epaperwatch.pairing.CompanionPairing
import com.james.epaperwatch.protocol.Protocol

/** Watch status, pairing, and every user-facing setting. */
class MainActivity : Activity() {
    private lateinit var ui: Ui
    private lateinit var prefs: Prefs

    private lateinit var stopRingingButton: Button
    private lateinit var transferBanner: Button
    private lateinit var dial: StatusDialView
    private lateinit var statusLine: TextView
    private lateinit var watchDetails: LinearLayout
    private lateinit var activitySection: LinearLayout
    private lateinit var batteryValue: TextView
    private lateinit var voltageValue: TextView
    private lateinit var chargingValue: TextView
    private lateinit var firmwareValue: TextView
    private lateinit var secureValue: TextView
    private lateinit var otaValue: TextView
    private lateinit var storageValue: TextView
    private lateinit var stepsValue: TextView
    private lateinit var syncValue: TextView
    private lateinit var history: HistoryChartView
    private lateinit var pairButton: Button
    private lateinit var watchActions: View

    private lateinit var vibrationSwitch: Switch
    private lateinit var quietSwitch: Switch
    private lateinit var toneButton: Button
    private lateinit var cornerButtons: List<Button>
    private lateinit var healthSwitch: Switch
    private lateinit var healthStatus: TextView
    private lateinit var accessButton: Button
    private lateinit var forwardSwitch: Switch
    private lateinit var redactSwitch: Switch
    private lateinit var messagesOnlySwitch: Switch
    private lateinit var cameraPixelSwitch: Switch
    private lateinit var cameraPixelNote: TextView
    private lateinit var callsSwitch: Switch
    private lateinit var rejectSwitch: Switch
    private lateinit var calendarSwitch: Switch
    private lateinit var sunSwitch: Switch
    private lateinit var sunStatus: TextView

    /** Set while render() or silent reverts update widgets so their listeners don't act. */
    private var rendering = false
    private var pairingInFlight = false
    private var healthChecking = false
    private var activeDialog: AlertDialog? = null
    private var lastHistory: List<Pair<String, Int>>? = null

    // Cached IPC/system checks refreshed in onCreate, onResume and after permission results.
    private var hasConnectPerm = false
    private var hasNotificationAccess = false
    private var hasShutterService = false
    private var hasPixelCamera = false
    private var hasCallPerm = false
    private var hasCalendarPerm = false
    private var hasSunPerm = false

    private val stateListener: () -> Unit = { render() }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ui = Ui(this)
        prefs = Prefs(this)
        CompanionPairing.adoptExistingAssociation(this)
        refreshSystemChecks()
        setContentView(build())
        WatchLinkService.start(this)
    }

    override fun onStart() {
        super.onStart()
        WatchState.addListener(stateListener)
    }

    override fun onResume() {
        super.onResume()
        pairingInFlight = false
        refreshSystemChecks()
        // Returning from system settings (notification access, permissions) may change things.
        if (prefs.sunEnabled && hasSunPerm && SunBridge.refreshLocation(this, prefs)) {
            WatchLinkService.instance?.onSunChanged()
        }
        render()
    }

    override fun onStop() {
        WatchState.removeListener(stateListener)
        super.onStop()
    }

    override fun onDestroy() {
        activeDialog?.dismiss()
        activeDialog = null
        super.onDestroy()
    }

    @Deprecated("Platform Activity result API")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == CompanionPairing.REQUEST_ASSOCIATE) {
            pairingInFlight = false
            if (CompanionPairing.handleResult(this, resultCode, data)) toast("Watch paired")
            render()
        } else if (requestCode == REQ_HEALTH) {
            if (StepSync.permissionGranted(resultCode, data)) {
                enableHealthSync()
            } else {
                toast("Health Connect did not grant permission to write steps")
                render()
            }
        }
    }

    override fun onRequestPermissionsResult(
        requestCode: Int,
        permissions: Array<out String>,
        grantResults: IntArray,
    ) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        refreshSystemChecks()
        val granted = grantResults.isNotEmpty() && grantResults.all { it == PackageManager.PERMISSION_GRANTED }
        when (requestCode) {
            REQ_PAIR -> {
                if (hasConnectPerm) {
                    if (prefs.isPaired) WatchLinkService.reconnect(this) else pair()
                } else if (Build.VERSION.SDK_INT >= 31 &&
                    !shouldShowRequestPermissionRationale(Manifest.permission.BLUETOOTH_CONNECT)
                ) {
                    showPermissionSettingsDialog(
                        "Nearby devices permission",
                        "Nearby devices permission was denied. Allow it in App settings so the phone can talk to the watch.",
                    )
                } else {
                    toast("Nearby devices permission is needed to talk to the watch")
                }
            }
            REQ_SUN -> {
                prefs.sunEnabled = granted
                if (!granted) {
                    if (!shouldShowRequestPermissionRationale(Manifest.permission.ACCESS_COARSE_LOCATION)) {
                        showPermissionSettingsDialog(
                            "Location permission",
                            "Approximate location permission was denied. Allow it in App settings to compute local sunrise and sunset.",
                        )
                    } else {
                        toast("Location permission denied")
                    }
                }
                if (granted) SunBridge.refreshLocation(this, prefs)
                WatchLinkService.instance?.onSunChanged()
            }
            REQ_CALENDAR -> {
                prefs.calendarEnabled = granted
                if (!granted) {
                    if (!shouldShowRequestPermissionRationale(Manifest.permission.READ_CALENDAR)) {
                        showPermissionSettingsDialog(
                            "Calendar permission",
                            "Calendar permission was denied. Allow it in App settings to show your next event on the watch.",
                        )
                    } else {
                        toast("Calendar permission denied")
                    }
                }
                WatchLinkService.instance?.onCalendarSettingChanged()
            }
            REQ_CALLS -> {
                prefs.rejectCalls = granted
                if (!granted) {
                    if (Build.VERSION.SDK_INT >= 28 &&
                        !shouldShowRequestPermissionRationale(Manifest.permission.ANSWER_PHONE_CALLS)
                    ) {
                        showPermissionSettingsDialog(
                            "Phone permission",
                            "Phone permission was denied. Allow it in App settings to reject calls directly; otherwise the watch uses the call's Decline button.",
                        )
                    } else {
                        toast("Without this permission the watch uses the call's Decline button")
                    }
                }
            }
            REQ_HEALTH_RUNTIME -> {
                if (granted) enableHealthSync() else healthPermissionRefused()
            }
        }
        render()
    }

    // ------------------------------------------------------------------ helpers

    private fun refreshSystemChecks() {
        hasConnectPerm = GattLink.hasConnectPermission(this)
        hasNotificationAccess = WatchNotificationListener.isEnabled(this)
        hasShutterService = PixelCameraShutter.isEnabled(this)
        hasPixelCamera = isPackageInstalled(PixelCameraShutter.PIXEL_CAMERA)
        hasCallPerm = Build.VERSION.SDK_INT >= 28 &&
            checkSelfPermission(Manifest.permission.ANSWER_PHONE_CALLS) == PackageManager.PERMISSION_GRANTED
        hasCalendarPerm = CalendarBridge.hasPermission(this)
        hasSunPerm = SunBridge.hasPermission(this)
    }

    private fun isPackageInstalled(pkg: String): Boolean = try {
        @Suppress("DEPRECATION")
        packageManager.getPackageInfo(pkg, 0)
        true
    } catch (_: Exception) {
        false
    }

    private fun setCheckedSilently(view: Switch, checked: Boolean) {
        val prev = rendering
        rendering = true
        view.isChecked = checked
        rendering = prev
    }

    private fun showDialog(builder: AlertDialog.Builder) {
        if (isDestroyed || isFinishing) return
        activeDialog?.dismiss()
        activeDialog = builder.show()
    }

    private fun safeStartActivity(intent: Intent, fallbackMessage: String) {
        try {
            startActivity(intent)
        } catch (_: ActivityNotFoundException) {
            toast(fallbackMessage)
        } catch (_: SecurityException) {
            toast(fallbackMessage)
        }
    }

    private fun appInfoIntent(): Intent =
        Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", packageName, null))

    private fun showPermissionSettingsDialog(title: String, message: String) {
        showDialog(
            AlertDialog.Builder(this)
                .setTitle(title)
                .setMessage(message)
                .setPositiveButton("Open App settings") { _, _ ->
                    safeStartActivity(appInfoIntent(), "Could not open App settings")
                }
                .setNegativeButton("Cancel", null),
        )
    }

    // ------------------------------------------------------------------ actions

    private fun onPairClicked() {
        if (pairingInFlight) return
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= 31) needed += Manifest.permission.BLUETOOTH_CONNECT
        if (Build.VERSION.SDK_INT >= 33) needed += Manifest.permission.POST_NOTIFICATIONS
        val missing = needed.filter { checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }
        if (missing.isNotEmpty()) {
            requestPermissions(missing.toTypedArray(), REQ_PAIR)
        } else if (prefs.isPaired) {
            WatchLinkService.reconnect(this) // also ends a backoff wait or a given-up link
        } else {
            pair()
        }
    }

    private fun pair() {
        if (pairingInFlight) return
        pairingInFlight = true
        render()
        CompanionPairing.startAssociation(this) { error ->
            if (isDestroyed || isFinishing) return@startAssociation
            pairingInFlight = false
            toast(error)
            render()
        }
    }

    private fun forget() {
        showDialog(
            AlertDialog.Builder(this)
                .setTitle("Forget this watch?")
                .setMessage(
                    "The phone stops connecting to it and removes its Bluetooth pairing. " +
                        "You can pair again at any time.",
                )
                .setPositiveButton("Forget") { _, _ ->
                    val bond = CompanionPairing.disassociate(this)
                    render()
                    if (bond == CompanionPairing.BondRemoval.FAILED) {
                        showDialog(
                            AlertDialog.Builder(this)
                                .setTitle("Remove the Bluetooth pairing")
                                .setMessage(
                                    "The app could not remove the watch's Bluetooth pairing. Open " +
                                        "Android's Bluetooth settings and forget \"E-Paper Watch\" " +
                                        "there, otherwise pairing it again can fail.",
                                )
                                .setPositiveButton("Bluetooth settings") { _, _ ->
                                    safeStartActivity(
                                        Intent(Settings.ACTION_BLUETOOTH_SETTINGS),
                                        "Could not open Bluetooth settings",
                                    )
                                }
                                .setNegativeButton("Later", null),
                        )
                    }
                }
                .setNegativeButton("Cancel", null),
        )
    }

    /**
     * Runs a watch command with visible progress: the button shows [working] and is disabled
     * until the watch acknowledges, then a toast says [done] or why it failed.
     */
    private fun watchAction(
        button: Button,
        working: String,
        done: String,
        action: (WatchLinkService, (Boolean, String?) -> Unit) -> Unit,
    ) {
        val service = WatchLinkService.instance
        if (service == null || !service.sessionActive) {
            toast("Watch is not connected")
            return
        }
        val label = button.text
        ui.setBusy(button, label, working)
        action(service) { ok, why ->
            if (isDestroyed || isFinishing) return@action
            ui.setBusy(button, label, null)
            toast(if (ok) done else why ?: "That did not work")
            render()
        }
    }

    /** A setting changed on the phone: send it, or say why the watch does not have it yet. */
    private fun pushSettings() {
        val service = WatchLinkService.instance
        if (service != null && service.sessionActive) {
            service.sendSettings()
        } else {
            toast("Saved on the phone. The watch is not connected.")
        }
    }

    // ------------------------------------------------------------------ button layout

    private fun pickButtonRole(corner: Int) {
        val layout = prefs.buttonLayout
        showDialog(
            AlertDialog.Builder(this)
                .setTitle(Protocol.BUTTON_CORNERS[corner] + " button")
                .setSingleChoiceItems(Protocol.BUTTON_ROLES.toTypedArray(), layout[corner]) { dialog, which ->
                    if (which != layout[corner]) {
                        prefs.buttonLayout = Protocol.assignButton(layout, corner, which)
                        pushButtons()
                    }
                    dialog.dismiss()
                    render()
                }
                .setNegativeButton("Cancel", null),
        )
    }

    private fun pushButtons() {
        val service = WatchLinkService.instance
        if (service != null && service.sessionActive) {
            service.sendButtons()
        } else {
            toast("Saved on the phone. The watch gets it when it connects.")
        }
    }

    // ------------------------------------------------------------------ alert tone

    private fun pickTone() {
        val names = Protocol.TONE_NAMES.toTypedArray()
        showDialog(
            AlertDialog.Builder(this)
                .setTitle("Notification alert tone")
                .setSingleChoiceItems(names, prefs.tone) { dialog, which ->
                    prefs.tone = which
                    val service = WatchLinkService.instance
                    if (service != null && service.sessionActive) {
                        service.sendSettings()
                        service.previewTone(which) // lets the wearer hear it; "None" has no preview
                    } else {
                        toast("Saved on the phone. The watch is not connected.")
                    }
                    dialog.dismiss()
                    render()
                }
                .setNegativeButton("Cancel", null),
        )
    }

    // ------------------------------------------------------------------ Health Connect

    private fun onHealthSwitch(view: Switch, on: Boolean) {
        if (!on) {
            prefs.healthSync = false
            render()
            return
        }
        setCheckedSilently(view, false) // stays off until Health Connect is there and permission is granted
        when (StepSync.availability(this)) {
            StepSync.Availability.UNAVAILABLE -> toast("Health Connect is not available on this phone")
            StepSync.Availability.UPDATE_REQUIRED -> showDialog(
                AlertDialog.Builder(this)
                    .setTitle("Health Connect needed")
                    .setMessage("Install or update the Health Connect app, then switch this on again.")
                    .setPositiveButton("Open Play Store") { _, _ ->
                        safeStartActivity(StepSync.installIntent(this), "Could not open the Play Store")
                    }
                    .setNegativeButton("Cancel", null),
            )
            StepSync.Availability.AVAILABLE -> {
                if (healthChecking) return
                healthChecking = true
                healthSwitch.isEnabled = false
                StepSync.checkPermission(this) { granted ->
                    if (isDestroyed || isFinishing) return@checkPermission
                    healthChecking = false
                    healthSwitch.isEnabled = true
                    if (granted) {
                        enableHealthSync()
                    } else if (Build.VERSION.SDK_INT >= 34) {
                        // Health permissions are runtime permissions from Android 14; the
                        // library's intent only works through ComponentActivity there.
                        requestPermissions(arrayOf(StepSync.WRITE_STEPS), REQ_HEALTH_RUNTIME)
                    } else {
                        try {
                            @Suppress("DEPRECATION")
                            startActivityForResult(StepSync.permissionIntent(this), REQ_HEALTH)
                        } catch (_: Exception) {
                            toast("Could not open the Health Connect permission screen")
                        }
                    }
                    render()
                }
            }
        }
    }

    private fun enableHealthSync() {
        prefs.healthSync = true
        prefs.healthStatus = null
        StepSync.syncNow(this)
        toast("Step sync is on")
        render()
    }

    /** Android 14+: after two refusals the system stops asking, so offer the settings page. */
    private fun healthPermissionRefused() {
        showDialog(
            AlertDialog.Builder(this)
                .setTitle("Permission to write steps")
                .setMessage(
                    "Health Connect did not give this app permission to write steps. You can " +
                        "allow it in Health Connect, under this app's permissions, then switch " +
                        "step sync on again.",
                )
                .setPositiveButton("Open Health Connect") { _, _ ->
                    safeStartActivity(
                        StepSync.settingsIntent(this),
                        "Open Settings > Health Connect > App permissions",
                    )
                }
                .setNegativeButton("Cancel", null),
        )
    }

    private fun healthSummary(): String {
        if (!prefs.healthSync) return "Off. When on, the watch's daily step counts are written to Health Connect."
        val status = prefs.healthStatus
        val last = if (prefs.healthLastSync > 0) {
            "Last sync " + DateUtils.getRelativeTimeSpanString(
                prefs.healthLastSync, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS,
            )
        } else {
            "Not synced yet (waiting for steps from the watch)"
        }
        return if (status != null) "$last · $status" else last
    }

    private fun flagText(bit: Int, yes: String, no: String): String {
        val flags = prefs.watchFlags
        return when {
            flags < 0 -> "—"
            flags and bit != 0 -> yes
            else -> no
        }
    }

    private fun appVersion(): String = try {
        @Suppress("DEPRECATION")
        packageManager.getPackageInfo(packageName, 0).versionName ?: "?"
    } catch (_: Exception) {
        "?"
    }

    // ------------------------------------------------------------------ rendering

    private fun render() {
        rendering = true
        val paired = prefs.isPaired
        val reported = WatchState.link
        // Before the service reports in, a paired watch is simply "waiting".
        val stale = paired && reported == WatchState.Link.NOT_PAIRED
        val link = if (stale) WatchState.Link.WAITING else reported
        val connected = link == WatchState.Link.CONNECTED

        stopRingingButton.visibility = if (FindPhoneRinger.isRinging) View.VISIBLE else View.GONE

        when {
            OtaState.busy -> {
                transferBanner.text = "Firmware update: ${OtaState.message.ifEmpty { "In progress" }} — Tap to view"
                transferBanner.visibility = View.VISIBLE
            }
            LogState.busy -> {
                transferBanner.text = "Log download: ${LogState.message.ifEmpty { "In progress" }} — Tap to view"
                transferBanner.visibility = View.VISIBLE
            }
            else -> transferBanner.visibility = View.GONE
        }

        val headline = when {
            !paired -> "PAIR"
            prefs.watchBattery >= 0 -> "${prefs.watchBattery}%"
            connected -> "LINK"
            else -> "WAIT"
        }
        val caption = if (paired) link.label else "No watch"
        dial.update(headline, caption, connected, if (paired) prefs.watchBattery else -1)

        statusLine.text = when {
            !paired -> "Pair your watch to get started."
            !hasConnectPerm -> "Grant Nearby devices permission to connect."
            stale -> link.label
            else -> WatchState.detail.ifEmpty { link.label }
        }

        batteryValue.text = if (prefs.watchBattery >= 0) "${prefs.watchBattery}%" else "—"
        voltageValue.text = if (prefs.watchMillivolts > 0) "${prefs.watchMillivolts} mV" else "—"
        chargingValue.text = when {
            !paired -> "—"
            prefs.watchCharging == 1 -> "Charging"
            prefs.watchCharging == 0 -> "On battery"
            else -> "—"
        }
        firmwareValue.text = prefs.firmware?.ifEmpty { null } ?: "—"
        secureValue.text = flagText(Protocol.FLAG_SECURE, "Encrypted (bonded)", "Not encrypted")
        otaValue.text = flagText(Protocol.FLAG_OTA, "Supported", "Not supported")
        storageValue.text = flagText(Protocol.FLAG_STORAGE, "Working", "Not working")
        stepsValue.text = if (prefs.watchSteps >= 0) "%,d".format(prefs.watchSteps) else "—"
        syncValue.text = if (prefs.lastSync > 0) {
            DateUtils.getRelativeTimeSpanString(
                prefs.lastSync, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS,
            )
        } else {
            "Never"
        }
        watchDetails.visibility = if (paired && prefs.lastSync > 0) View.VISIBLE else View.GONE
        val days = prefs.history
        activitySection.visibility = if (paired && days.isNotEmpty()) View.VISIBLE else View.GONE
        if (days != lastHistory) {
            lastHistory = days
            history.setData(days)
        }

        pairButton.text = when {
            pairingInFlight -> "Opening pairing…"
            !paired -> "Pair watch"
            !hasConnectPerm -> "Grant Nearby devices permission"
            link == WatchState.Link.BLUETOOTH_OFF -> "Bluetooth is off — tap to retry"
            link == WatchState.Link.PAIRING_FAILED -> "Retry pairing"
            else -> "Reconnect"
        }
        ui.setEnabled(pairButton, !pairingInFlight)
        pairButton.visibility = if (paired && connected) View.GONE else View.VISIBLE
        watchActions.visibility = if (paired) View.VISIBLE else View.GONE

        vibrationSwitch.isChecked = prefs.vibration
        quietSwitch.isChecked = prefs.quiet
        val layout = prefs.buttonLayout
        cornerButtons.forEachIndexed { corner, button ->
            button.text = Protocol.BUTTON_CORNERS[corner] + "\n" + Protocol.BUTTON_ROLES[layout[corner]]
        }
        toneButton.text = "Alert tone: " +
            (Protocol.TONE_NAMES.getOrNull(prefs.tone) ?: "watch default")
        healthSwitch.isChecked = prefs.healthSync
        healthSwitch.isEnabled = !healthChecking
        healthStatus.text = healthSummary()

        accessButton.text = if (hasNotificationAccess) "Notification access: granted" else "Grant notification access"
        accessButton.setTextColor(if (hasNotificationAccess) ui.ink else ui.alert)

        val forwarding = prefs.forwardNotifications
        forwardSwitch.isChecked = forwarding
        redactSwitch.isChecked = prefs.redactCodes
        redactSwitch.alpha = if (forwarding) 1f else 0.45f
        messagesOnlySwitch.isChecked = prefs.messagesOnly
        messagesOnlySwitch.alpha = if (forwarding) 1f else 0.45f

        cameraPixelSwitch.isChecked = prefs.cameraPixel
        cameraPixelNote.text = when {
            !prefs.cameraPixel -> "The watch uses this app's own camera screen."
            !hasPixelCamera -> "Pixel Camera is not installed on this phone. " +
                "The watch uses this app's own camera screen."
            hasShutterService -> "Pixel Camera opens and the watch presses its shutter."
            else -> "Turn on \"Watch camera shutter\" under Accessibility. If Android greys it out " +
                "as a restricted setting, open App info, then the menu, then Allow restricted settings."
        }
        cameraPixelNote.setTextColor(
            if (prefs.cameraPixel && (!hasPixelCamera || !hasShutterService)) ui.alert else ui.muted,
        )

        val callsOn = prefs.forwardCalls
        callsSwitch.isChecked = callsOn
        rejectSwitch.isChecked = prefs.rejectCalls && hasCallPerm
        val canReject = Build.VERSION.SDK_INT >= 28 && callsOn
        rejectSwitch.isEnabled = canReject
        rejectSwitch.alpha = if (canReject) 1f else 0.45f

        calendarSwitch.isChecked = prefs.calendarEnabled && hasCalendarPerm
        val sunOn = prefs.sunEnabled && hasSunPerm
        sunSwitch.isChecked = sunOn
        sunStatus.text = if (!sunOn) {
            "Off."
        } else {
            SunBridge.todaySummary(prefs)?.let { "Today: $it" } ?: "No location fix yet."
        }

        rendering = false
    }

    // ------------------------------------------------------------------ layout

    private fun build(): View = ui.screen(
        scrollId = R.id.dashboard_scroll,
        eyebrow = "COMPANION / PROTOCOL V2",
        title = "E-Paper Watch",
    ) {
        stopRingingButton = ui.alertButton("Watch is finding phone — Stop ringing") {
            WatchLinkService.instance?.stopFindPhone()
            render()
        }.apply { visibility = View.GONE }
        addView(stopRingingButton)

        transferBanner = ui.button("", primary = false) {
            val target = if (OtaState.busy) {
                FirmwareUpdateActivity::class.java
            } else {
                LogDownloadActivity::class.java
            }
            startActivity(Intent(this@MainActivity, target))
        }.apply { visibility = View.GONE }
        addView(transferBanner)

        // ---- Status ----
        dial = StatusDialView(this@MainActivity)
        addView(dial, LinearLayout.LayoutParams(ui.dp(220), ui.dp(220)).apply {
            gravity = Gravity.CENTER_HORIZONTAL
        })
        statusLine = ui.label("", 13, ui.ink, mono = true).apply {
            gravity = Gravity.CENTER
            setPadding(0, ui.dp(10), 0, ui.dp(12))
        }
        addView(statusLine)
        pairButton = ui.button("Pair watch") { onPairClicked() }
        addView(pairButton)

        watchDetails = ui.column().apply { setPadding(0, ui.dp(8), 0, 0) }
        batteryValue = ui.keyValue(watchDetails, "Watch battery")
        voltageValue = ui.keyValue(watchDetails, "Voltage")
        chargingValue = ui.keyValue(watchDetails, "Power")
        firmwareValue = ui.keyValue(watchDetails, "Firmware")
        secureValue = ui.keyValue(watchDetails, "Link security")
        otaValue = ui.keyValue(watchDetails, "Bluetooth update")
        storageValue = ui.keyValue(watchDetails, "Watch storage")
        stepsValue = ui.keyValue(watchDetails, "Steps today")
        syncValue = ui.keyValue(watchDetails, "Last sync")
        addView(watchDetails)

        history = HistoryChartView(this@MainActivity)
        activitySection = ui.column().apply {
            addView(ui.section("ACTIVITY", "Last 7 days"))
            addView(history, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ui.dp(136)))
        }
        addView(activitySection)

        watchActions = ui.column().apply {
            setPadding(0, ui.dp(12), 0, 0)
            addView(ui.row(
                ui.actionButton("Find watch") { button ->
                    watchAction(button, "Calling watch…", "The watch is ringing") { service, done ->
                        service.findWatch(done)
                    }
                },
                ui.actionButton("Sync now", primary = false) { button ->
                    watchAction(button, "Syncing…", "Watch synced") { service, done ->
                        service.resync(done)
                    }
                },
            ))
            addView(ui.row(
                ui.actionButton("Refresh status", primary = false) { button ->
                    watchAction(button, "Refreshing…", "Status updated") { service, done ->
                        service.requestStatusAndHistory(done)
                    }
                },
                ui.button("Forget watch", primary = false) { forget() },
            ))
            addView(ui.actionButton("Send test notification", primary = false) { button ->
                watchAction(button, "Sending…", "Test notification sent") { service, done ->
                    service.sendTestNotification(done)
                }
            })
            addView(ui.button("Update watch firmware", primary = false) {
                startActivity(Intent(this@MainActivity, FirmwareUpdateActivity::class.java))
            })
            addView(ui.button("Download watch logs", primary = false) {
                startActivity(Intent(this@MainActivity, LogDownloadActivity::class.java))
            })
        }
        addView(watchActions)

        // ---- Watch settings ----
        addView(ui.section("WATCH", "Alerts"))
        vibrationSwitch = ui.switchRow("Vibration") { _, on ->
            if (rendering) return@switchRow
            prefs.vibration = on
            pushSettings()
        }
        quietSwitch = ui.switchRow("Quiet mode", "No buzzer for notifications, calls or alarms (vibration has its own switch)") { _, on ->
            if (rendering) return@switchRow
            prefs.quiet = on
            pushSettings()
        }
        addView(vibrationSwitch)
        addView(quietSwitch)
        toneButton = ui.button("Alert tone", primary = false) { pickTone() }
        addView(toneButton)
        addView(ui.note("The tone the watch plays for a new notification. Quiet mode silences it."))

        // ---- Button layout ----
        addView(ui.section("BUTTONS", "What each corner does"))
        cornerButtons = Protocol.BUTTON_CORNERS.indices.map { corner ->
            ui.button("", primary = false) { pickButtonRole(corner) }
        }
        addView(ui.row(cornerButtons[0], cornerButtons[1]))
        addView(ui.row(cornerButtons[2], cornerButtons[3]))
        addView(ui.button("Default layout", primary = false) {
            prefs.buttonLayout = Protocol.DEFAULT_BUTTONS
            pushButtons()
            render()
        })
        addView(ui.note(
            "Picking a role another corner has swaps the two. Holding the bottom-left button " +
                "while the watch restarts still starts its update mode.",
        ))

        // ---- Health Connect ----
        addView(ui.section("HEALTH CONNECT", "Step sync"))
        healthSwitch = ui.switchRow(
            "Sync steps to Health Connect", "One record per day from the watch's step counter",
        ) { view, on ->
            if (rendering) return@switchRow
            onHealthSwitch(view, on)
        }
        addView(healthSwitch)
        healthStatus = ui.note("")
        addView(healthStatus)

        // ---- Notifications ----
        addView(ui.section("NOTIFICATIONS", "What reaches your wrist"))
        accessButton = ui.button("Grant notification access", primary = false) {
            safeStartActivity(
                Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS),
                "Could not open Notification access settings",
            )
        }
        addView(ui.row(
            accessButton,
            ui.button("Open App info", primary = false) {
                safeStartActivity(appInfoIntent(), "Could not open App info")
            },
        ))
        addView(ui.note(
            "Notification access is needed for notifications and calls on the watch, for media " +
                "control, and for stopping or snoozing the phone's alarm from the watch. If Android " +
                "greys it out as a restricted setting, open App info, then the menu, " +
                "then Allow restricted settings.",
        ))
        addView(ui.note(
            "Alarms: the watch rings for your phone's next alarm; set alarms in the phone's clock " +
                "app. Stopping or snoozing on either one does the same on the other (the clock " +
                "app's Dismiss and Snooze buttons are found by their English names).",
        ))
        forwardSwitch = ui.switchRow("Forward notifications") { _, on ->
            if (rendering) return@switchRow
            prefs.forwardNotifications = on
            WatchNotificationListener.reevaluate()
            render()
        }
        addView(forwardSwitch)
        addView(ui.button("Choose apps and private apps", primary = false) {
            startActivity(Intent(this@MainActivity, AppFilterActivity::class.java))
        })
        messagesOnlySwitch = ui.switchRow(
            "Only messages and email",
            "Chats, texts, email and calendar reminders. Off: every app",
        ) { _, on ->
            if (rendering) return@switchRow
            prefs.messagesOnly = on
            WatchNotificationListener.reevaluate()
        }
        addView(messagesOnlySwitch)
        redactSwitch = ui.switchRow(
            "Hide one-time codes",
            "Masks 4–8 digit codes next to words like code, OTP or PIN",
        ) { _, on ->
            if (rendering) return@switchRow
            prefs.redactCodes = on
            WatchNotificationListener.reevaluate()
        }
        addView(redactSwitch)
        callsSwitch = ui.switchRow("Incoming calls", "Show the caller on the watch") { _, on ->
            if (rendering) return@switchRow
            prefs.forwardCalls = on
            render()
        }
        addView(callsSwitch)
        rejectSwitch = ui.switchRow(
            "Reject calls from the watch",
            "Needs the phone-call permission (Android 9+)",
        ) { view, on ->
            if (rendering) return@switchRow
            if (on && Build.VERSION.SDK_INT >= 28 && !hasCallPerm) {
                setCheckedSilently(view, false)
                requestPermissions(arrayOf(Manifest.permission.ANSWER_PHONE_CALLS), REQ_CALLS)
            } else {
                prefs.rejectCalls = on
            }
        }
        addView(rejectSwitch)

        // ---- Camera ----
        addView(ui.section("CAMERA", "The watch's Camera app"))
        cameraPixelSwitch = ui.switchRow(
            "Use Pixel Camera",
            "Opens Pixel Camera and presses its shutter. Needs an accessibility service",
        ) { _, on ->
            if (rendering) return@switchRow
            prefs.cameraPixel = on
            if (on && hasPixelCamera && !hasShutterService) {
                safeStartActivity(
                    Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS),
                    "Could not open Accessibility settings",
                )
            }
            render()
        }
        addView(cameraPixelSwitch)
        cameraPixelNote = ui.note("")
        addView(cameraPixelNote)
        addView(ui.row(
            ui.button("Accessibility settings", primary = false) {
                safeStartActivity(
                    Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS),
                    "Could not open Accessibility settings",
                )
            },
            ui.button("Open App info", primary = false) {
                safeStartActivity(appInfoIntent(), "Could not open App info")
            },
        ))

        // ---- Calendar ----
        addView(ui.section("CALENDAR", "Next event"))
        calendarSwitch = ui.switchRow("Show next calendar event", "Next event starting within 24 hours") { view, on ->
            if (rendering) return@switchRow
            if (on && !hasCalendarPerm) {
                setCheckedSilently(view, false)
                requestPermissions(arrayOf(Manifest.permission.READ_CALENDAR), REQ_CALENDAR)
            } else {
                prefs.calendarEnabled = on
                WatchLinkService.instance?.onCalendarSettingChanged()
            }
        }
        addView(calendarSwitch)

        // ---- Sunrise and sunset ----
        addView(ui.section("SKY", "Sunrise and sunset"))
        sunSwitch = ui.switchRow(
            "Real sunrise and sunset",
            "Dawn, dusk and night on the lake face follow your approximate location",
        ) { view, on ->
            if (rendering) return@switchRow
            if (on && !hasSunPerm) {
                setCheckedSilently(view, false)
                requestPermissions(arrayOf(Manifest.permission.ACCESS_COARSE_LOCATION), REQ_SUN)
            } else {
                prefs.sunEnabled = on
                if (on) SunBridge.refreshLocation(this@MainActivity, prefs)
                WatchLinkService.instance?.onSunChanged()
                render()
            }
        }
        addView(sunSwitch)
        sunStatus = ui.note("")
        addView(sunStatus)

        // ---- Footer ----
        addView(ui.note("E-Paper Watch companion v${appVersion()}").apply {
            gravity = Gravity.CENTER
            setPadding(0, ui.dp(24), 0, 0)
        })
    }

    companion object {
        private const val REQ_PAIR = 1
        private const val REQ_CALENDAR = 2
        private const val REQ_CALLS = 3
        private const val REQ_SUN = 4
        private const val REQ_HEALTH_RUNTIME = 6
        private const val REQ_HEALTH = 7101
    }
}
