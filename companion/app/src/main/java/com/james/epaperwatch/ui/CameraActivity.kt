package com.james.epaperwatch.ui

import android.Manifest
import android.content.ContentValues
import android.content.pm.PackageManager
import android.content.res.ColorStateList
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.media.AudioManager
import android.media.ToneGenerator
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.MediaStore
import android.util.Log
import android.view.Gravity
import android.view.OrientationEventListener
import android.view.Surface
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import androidx.activity.ComponentActivity
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageCapture
import androidx.camera.core.ImageCaptureException
import androidx.camera.core.Preview
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.camera.view.PreviewView
import androidx.core.content.ContextCompat
import com.james.epaperwatch.bridge.CameraRemote
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

internal fun photoPermissions(sdk: Int): List<String> =
    if (sdk < Build.VERSION_CODES.Q) {
        listOf(Manifest.permission.CAMERA, Manifest.permission.WRITE_EXTERNAL_STORAGE)
    } else {
        listOf(Manifest.permission.CAMERA)
    }

/**
 * Camera screen driven by the watch's Camera app (see [CameraRemote]). Shows the back camera
 * (falling back to front if none), takes a photo on CAMERA|SHUTTER (after an optional countdown
 * with beeps) and saves it to Pictures/E-Paper Watch. It opens over the lock screen, so the
 * phone can be propped up locked; the photos are still saved to the gallery.
 */
class CameraActivity : ComponentActivity() {
    private val handler = Handler(Looper.getMainLooper())
    private lateinit var preview: PreviewView
    private lateinit var status: TextView
    private lateinit var countdownText: TextView
    private lateinit var flash: View
    private lateinit var takeButton: Button
    private lateinit var cancelButton: Button

    private var capture: ImageCapture? = null
    private var orientationListener: OrientationEventListener? = null
    private var ready = false
    private var capturing = false
    private var countdown = 0
    private var photos = 0
    private var error: String? = null
    private var closedByWatch = false
    /** Started (on screen or about to be): the camera is bound only then. */
    var visible = false
        private set
    private var reportedClosed = false
    private var beeper: ToneGenerator? = null

    private val tick = object : Runnable {
        override fun run() {
            if (isDestroyed || isFinishing) return
            countdown--
            if (countdown <= 0) {
                countdown = 0
                countdownText.visibility = View.GONE
                updateButtons()
                takePhoto()
            } else {
                countdownText.text = countdown.toString()
                beep(short = true)
                handler.postDelayed(this, 1_000L)
            }
        }
    }

    private val retryReady = Runnable {
        if (!isDestroyed && !isFinishing && ready && !capturing) {
            CameraRemote.report("READY")
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT >= 27) {
            setShowWhenLocked(true)
            setTurnScreenOn(true)
        } else {
            @Suppress("DEPRECATION")
            window.addFlags(
                WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED or
                    WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON,
            )
        }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.statusBarColor = Color.BLACK
        window.navigationBarColor = Color.BLACK
        setContentView(build())
        updateButtons()

        orientationListener = object : OrientationEventListener(this) {
            override fun onOrientationChanged(orientation: Int) {
                if (orientation == ORIENTATION_UNKNOWN) return
                val rotation = when {
                    orientation in 45..134 -> Surface.ROTATION_270
                    orientation in 135..224 -> Surface.ROTATION_180
                    orientation in 225..314 -> Surface.ROTATION_90
                    else -> Surface.ROTATION_0
                }
                capture?.targetRotation = rotation
            }
        }

        CameraRemote.report("OPENING")

        val missing = missingPermissions()
        if (missing.isEmpty()) {
            startCamera()
        } else {
            setStatus("Allow access to take and save photos")
            requestPermissions(missing.toTypedArray(), REQ_CAMERA)
        }
    }

    override fun onStart() {
        super.onStart()
        visible = true
        CameraRemote.attach(this) // also ends the wait for a screen opened from the background
        orientationListener?.enable()
    }

    override fun onResume() {
        super.onResume()
        if (!ready && error == "NO PERMISSION" && missingPermissions().isEmpty()) {
            startCamera()
        }
    }

    override fun onStop() {
        visible = false
        orientationListener?.disable()
        cancelCountdown(notifyWatch = false)
        if (!isChangingConfigurations && !isFinishing) {
            if (!closedByWatch && !reportedClosed) {
                reportedClosed = true
                CameraRemote.report("CLOSED")
            }
            finish()
        }
        super.onStop()
    }

    override fun onDestroy() {
        handler.removeCallbacksAndMessages(null)
        orientationListener?.disable()
        orientationListener = null
        beeper?.release()
        beeper = null
        CameraRemote.detach(this)
        if (!isChangingConfigurations && !closedByWatch && !reportedClosed) {
            reportedClosed = true
            CameraRemote.report("CLOSED")
        }
        super.onDestroy()
    }

    @Deprecated("Platform permission API")
    override fun onRequestPermissionsResult(
        requestCode: Int, permissions: Array<out String>, grantResults: IntArray,
    ) {
        @Suppress("DEPRECATION")
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode != REQ_CAMERA) return
        if (missingPermissions().isEmpty()) {
            startCamera()
        } else {
            fail("NO PERMISSION", "Permission to take and save photos is required")
        }
    }

    private fun missingPermissions() = photoPermissions(Build.VERSION.SDK_INT).filter {
        checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED
    }

    // ---- driven by CameraRemote

    /** Tell the watch where things stand (it reopened the app). */
    fun reportState() {
        when {
            error != null -> CameraRemote.report("ERROR", detail = error!!)
            countdown > 0 -> CameraRemote.report("COUNTDOWN", countdown)
            !ready -> CameraRemote.report("OPENING")
            photos > 0 -> CameraRemote.report("SAVED", photos)
            else -> CameraRemote.report("READY")
        }
    }

    fun shutter(delaySeconds: Int) {
        if (!ready || capturing || countdown > 0) {
            reportState()
            return
        }
        handler.removeCallbacks(retryReady)
        if (delaySeconds <= 0) {
            takePhoto()
            return
        }
        countdown = delaySeconds
        countdownText.text = countdown.toString()
        countdownText.visibility = View.VISIBLE
        updateButtons()
        beep(short = true)
        CameraRemote.report("COUNTDOWN", countdown)
        handler.postDelayed(tick, 1_000L)
    }

    private fun cancelCountdown(notifyWatch: Boolean) {
        if (countdown <= 0) return
        handler.removeCallbacks(tick)
        countdown = 0
        countdownText.visibility = View.GONE
        updateButtons()
        if (notifyWatch && ready) {
            setStatus("Countdown cancelled")
            CameraRemote.report("READY")
        }
    }

    fun closeFromWatch() {
        closedByWatch = true
        finish()
    }

    // ---- camera

    private fun startCamera() {
        setStatus("Starting the camera…")
        val future = ProcessCameraProvider.getInstance(this)
        future.addListener({
            if (isDestroyed || isFinishing) return@addListener
            try {
                val provider = future.get()
                val selector = when {
                    provider.hasCamera(CameraSelector.DEFAULT_BACK_CAMERA) -> CameraSelector.DEFAULT_BACK_CAMERA
                    provider.hasCamera(CameraSelector.DEFAULT_FRONT_CAMERA) -> CameraSelector.DEFAULT_FRONT_CAMERA
                    else -> {
                        fail("NO CAMERA", "No camera available on this phone")
                        return@addListener
                    }
                }
                val previewUse = Preview.Builder().build().also {
                    it.setSurfaceProvider(preview.surfaceProvider)
                }
                val captureUse = ImageCapture.Builder()
                    .setCaptureMode(ImageCapture.CAPTURE_MODE_MINIMIZE_LATENCY)
                    .build()
                provider.unbindAll()
                provider.bindToLifecycle(this, selector, previewUse, captureUse)
                capture = captureUse
                ready = true
                error = null
                updateButtons()
                setStatus("Press select on the watch to take a photo")
                CameraRemote.report("READY")
            } catch (e: Exception) {
                Log.w(TAG, "Camera start failed", e)
                fail("CAMERA BUSY", "The camera could not be started")
            }
        }, ContextCompat.getMainExecutor(this))
    }

    private fun takePhoto() {
        if (capturing) return
        val use = capture ?: return
        countdown = 0
        capturing = true
        updateButtons()
        val name = "EPW_" + SimpleDateFormat("yyyyMMdd_HHmmss_SSS", Locale.US).format(Date())
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, name)
            put(MediaStore.MediaColumns.MIME_TYPE, "image/jpeg")
            if (Build.VERSION.SDK_INT >= 29) {
                put(MediaStore.MediaColumns.RELATIVE_PATH, "Pictures/E-Paper Watch")
            }
        }
        val options = ImageCapture.OutputFileOptions.Builder(
            contentResolver, MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values,
        ).build()
        beep(short = false)
        flash()
        use.takePicture(options, ContextCompat.getMainExecutor(this), object : ImageCapture.OnImageSavedCallback {
            override fun onImageSaved(output: ImageCapture.OutputFileResults) {
                if (isDestroyed || isFinishing) return
                capturing = false
                updateButtons()
                photos++
                val destination = if (Build.VERSION.SDK_INT >= 29) "Pictures/E-Paper Watch" else "the gallery"
                setStatus("Saved $photos photo" + (if (photos == 1) "" else "s") + " to $destination")
                CameraRemote.report("SAVED", photos)
            }

            override fun onError(exception: ImageCaptureException) {
                if (isDestroyed || isFinishing) return
                capturing = false
                updateButtons()
                Log.w(TAG, "Photo failed", exception)
                setStatus("The photo could not be saved")
                CameraRemote.report("ERROR", detail = "PHOTO FAILED")
                // The camera is still usable: let the next press try again.
                handler.removeCallbacks(retryReady)
                handler.postDelayed(retryReady, 2_000L)
            }
        })
    }

    private fun fail(code: String, message: String) {
        ready = false
        capturing = false
        error = code
        updateButtons()
        setStatus(message)
        CameraRemote.report("ERROR", detail = code)
    }

    private fun updateButtons() {
        val canTake = ready && !capturing && countdown == 0
        takeButton.isEnabled = canTake
        takeButton.alpha = if (canTake) 1f else 0.45f
        cancelButton.visibility = if (countdown > 0) View.VISIBLE else View.GONE
    }

    // ---- views

    private fun build(): View {
        val ui = Ui(this)
        val root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        preview = PreviewView(this).apply {
            scaleType = PreviewView.ScaleType.FILL_CENTER
        }
        root.addView(preview, FrameLayout.LayoutParams(-1, -1))

        flash = View(this).apply {
            setBackgroundColor(Color.WHITE)
            alpha = 0f
        }
        root.addView(flash, FrameLayout.LayoutParams(-1, -1))

        countdownText = TextView(this).apply {
            setTextColor(Color.WHITE)
            textSize = 120f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            setShadowLayer(12f, 0f, 0f, Color.BLACK)
            visibility = View.GONE
        }
        root.addView(countdownText, FrameLayout.LayoutParams(-1, -1))

        val pad = dp(16)
        val bottom = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            setBackgroundColor(0x99000000.toInt())
        }
        ui.applySystemBarInsets(bottom, pad, pad, pad, pad)
        status = TextView(this).apply {
            setTextColor(Color.WHITE)
            textSize = 16f
            gravity = Gravity.CENTER
        }
        bottom.addView(status)

        val buttons = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        takeButton = overlayButton("Take photo", primary = true) { shutter(0) }
        cancelButton = overlayButton("Cancel", primary = false) { cancelCountdown(notifyWatch = true) }.apply {
            visibility = View.GONE
        }
        val closeButton = overlayButton("Close", primary = false) { finish() }

        buttons.addView(takeButton, overlayButtonParams(first = true))
        buttons.addView(cancelButton, overlayButtonParams(first = false))
        buttons.addView(closeButton, overlayButtonParams(first = false))
        bottom.addView(buttons, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(12) })
        root.addView(
            bottom,
            FrameLayout.LayoutParams(-1, -2, Gravity.BOTTOM),
        )
        return root
    }

    private fun overlayButton(label: String, primary: Boolean, onClick: () -> Unit): Button =
        Button(this).apply {
            text = label
            isAllCaps = false
            textSize = 14f
            setTextColor(Color.WHITE)
            val fill = GradientDrawable().apply {
                setColor(if (primary) 0xFF3B6FD4.toInt() else 0x55FFFFFF)
                cornerRadius = dp(6).toFloat()
            }
            background = RippleDrawable(ColorStateList.valueOf(0x66FFFFFF), fill, null)
            stateListAnimator = null
            minHeight = dp(48)
            minimumHeight = dp(48)
            setPadding(dp(16), dp(4), dp(16), dp(4))
            setOnClickListener { onClick() }
        }

    private fun overlayButtonParams(first: Boolean) =
        LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply {
            if (!first) marginStart = dp(10)
        }

    private fun setStatus(text: String) {
        status.text = text
    }

    private fun flash() {
        flash.animate().cancel()
        flash.alpha = 0.8f
        flash.animate().alpha(0f).setDuration(250L).start()
    }

    private fun beep(short: Boolean) {
        try {
            val tones = beeper ?: ToneGenerator(AudioManager.STREAM_SYSTEM, 80).also { beeper = it }
            tones.startTone(
                if (short) ToneGenerator.TONE_PROP_BEEP else ToneGenerator.TONE_PROP_ACK,
                if (short) 120 else 200,
            )
        } catch (e: RuntimeException) {
            Log.w(TAG, "Beep failed", e)
        }
    }

    private fun dp(value: Int) = (value * resources.displayMetrics.density).toInt()

    private companion object {
        const val TAG = "CameraActivity"
        const val REQ_CAMERA = 31
    }
}
