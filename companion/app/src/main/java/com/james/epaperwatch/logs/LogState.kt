package com.james.epaperwatch.logs

import com.james.epaperwatch.data.WatchState

/**
 * Process-wide, observable state of a log download. The download itself runs in the link
 * service ([LogDownloader]); the log screen only renders this. Changes are announced through
 * [WatchState.notifyChanged].
 */
object LogState {
    enum class Phase {
        IDLE,
        /** LOG_BEGIN sent, waiting for LOG_STATE|START. */
        REQUESTING,
        RECEIVING,
        DONE,
        FAILED,
    }

    @Volatile var phase: Phase = Phase.IDLE
        private set
    @Volatile var kind: LogKind? = null
        private set
    @Volatile var message: String = ""
        private set
    /** New records kept so far in this download. */
    @Volatile var received: Int = 0
        private set
    /** The watch's upper bound for the records still to come when it started sending. */
    @Volatile var expected: Int = 0
        private set
    @Volatile var bytesPerSecond: Int = 0
        private set

    val busy: Boolean get() = phase == Phase.REQUESTING || phase == Phase.RECEIVING

    fun begin(kind: LogKind) {
        this.kind = kind
        received = 0
        expected = 0
        bytesPerSecond = 0
        setPhase(Phase.REQUESTING, "Asking the watch")
    }

    fun setPhase(phase: Phase, message: String) {
        this.phase = phase
        this.message = message
        WatchState.notifyChanged()
    }

    fun setProgress(received: Int, expected: Int, bytesPerSecond: Int) {
        this.received = received
        this.expected = expected
        this.bytesPerSecond = bytesPerSecond
        WatchState.notifyChanged()
    }

    /** Clear a finished result. */
    fun dismiss() {
        if (!busy) setPhase(Phase.IDLE, "")
    }
}
