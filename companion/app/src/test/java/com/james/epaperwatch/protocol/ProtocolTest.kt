package com.james.epaperwatch.protocol

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ProtocolTest {
    @Test fun encodeIncludesSequenceTypeAndFields() {
        val encoded = Out.hello("0.3.0").encode(42).toString(Charsets.US_ASCII)
        assertEquals("42|HELLO|2|0.3.0", encoded)
    }

    @Test fun encodeCapsAtMaxMessageBytes() {
        val huge = OutMessage("TEST", listOf("A".repeat(200)))
        val bytes = huge.encode(1)
        assertEquals(Protocol.MAX_MESSAGE_BYTES, bytes.size)
        assertTrue(bytes.toString(Charsets.US_ASCII).startsWith("1|TEST|AAA"))
    }

    @Test fun wireTextSanitizesAccentsPipesWhitespaceAndNonAscii() {
        assertEquals("Cafe / Bar", WireText.sanitize("Caf\u00e9 | Bar", 30))
        assertEquals("Hello world", WireText.sanitize("  Hello\n\t  world  ", 30))
        assertEquals("Hi", WireText.sanitize("Hi \uD83D\uDE00", 30))
        assertEquals("abc", WireText.sanitize("abc def", 4)) // trims trailing space after cut
        assertEquals("", WireText.sanitize(null, 10))
    }

    @Test fun timeZeroesPost2038OrNegativeTransitions() {
        val valid = Out.time(1_700_000_000L, 3600, 1_710_000_000L, 7200)
        assertEquals(listOf("1700000000", "3600", "1710000000", "7200"), valid.fields)

        val post2038 = Out.time(1_700_000_000L, 3600, Int.MAX_VALUE.toLong() + 100L, 7200)
        assertEquals("0", post2038.fields[2])

        val negative = Out.time(1_700_000_000L, 3600, -5L, 0)
        assertEquals("0", negative.fields[2])
    }

    @Test fun musicClampsPositionAndDurationToInt32Range() {
        val msg = Out.music(1, -10L, Long.MAX_VALUE, "Track", "Artist")
        assertEquals(listOf("1", "0", Int.MAX_VALUE.toString(), "Track", "Artist"), msg.fields)

        val hugePos = Out.music(2, Int.MAX_VALUE.toLong() + 50L, 120L, "T", "A")
        assertEquals(Int.MAX_VALUE.toString(), hugePos.fields[1])
        assertEquals("120", hugePos.fields[2])

        val stopped = Out.music(0, 99L, 200L, "Ignored", "Ignored")
        assertEquals(listOf("0", "0", "0", "", ""), stopped.fields)
    }

    @Test fun cameraUppercasesDetail() {
        val msg = Out.camera("ERROR", detail = "no camera")
        assertEquals(listOf("ERROR", "0", "NO CAMERA"), msg.fields)
    }

    @Test fun inMessageParseHandlesWhitespaceNullsAndMissingFields() {
        val m = InMessage.parse("  STATUS | 82 | 4050 | 1234 | 1 \u0000\n".toByteArray(Charsets.US_ASCII))!!
        assertEquals("STATUS", m.type)
        assertEquals(82, m.int(0))
        assertEquals(4050, m.int(1))
        assertEquals(1234L, m.long(2))
        assertEquals("1", m.str(3))
        assertEquals(0, m.int(9))
        assertEquals("", m.str(9))

        assertNull(InMessage.parse(ByteArray(0)))
        assertNull(InMessage.parse("  \u0000 \r\n ".toByteArray(Charsets.US_ASCII)))
    }

    @Test fun supersedingPreservesAlertBitForQueuedNotify() {
        val alerting = Out.notify(7, "Chat", "Alex", "Hi", alert = true)
        val silentUpdate = Out.notify(7, "Chat", "Alex", "Hi there", alert = false)
        val merged = silentUpdate.superseding(alerting)
        assertEquals("1", merged.fields[4])
        assertEquals("Hi there", merged.fields[3])

        val alreadySilent = Out.notify(7, "Chat", "Alex", "Old", alert = false)
        assertEquals("0", silentUpdate.superseding(alreadySilent).fields[4])
    }
}
