package com.james.epaperwatch.link

import android.os.Handler
import android.os.Looper
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.james.epaperwatch.protocol.Out
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class NotificationReplayTest {
    @Test fun replayClearsBeforeSendingTheLatestSilentCopy() {
        InstrumentationRegistry.getInstrumentation().runOnMainSync {
            val writes = mutableListOf<String>()
            val channel = ReliableChannel(Handler(Looper.getMainLooper()), {}) { bytes, done ->
                writes += bytes.toString(Charsets.US_ASCII)
                done(true)
            }
            channel.start()
            try {
                channel.send(Out.hello("test")) // In flight while the listener rebinds.
                channel.send(Out.notify(7, "Chat", "Old", "", true))
                channel.send(Out.notifyClear(0))
                channel.send(Out.notify(7, "Chat", "Current", "", false))
                for (seq in 1..3) channel.onAck(seq)
                assertEquals(0, channel.pendingCount)
                assertEquals(
                    listOf("1|HELLO|2|test", "2|NOTIFY_CLEAR|0", "3|NOTIFY|7|Chat|Current||0"),
                    writes,
                )
            } finally {
                channel.stop()
            }
        }
    }
}
