package com.james.epaperwatch.bridge

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class EventTitleTest {
    @Test
    fun dropsBracketedAside() {
        assertEquals(
            "Singles inferno + some doubles I guess",
            EventTitle.shorten(
                "Singles inferno + some doubles I guess (Also some corporate games training)",
            ),
        )
        assertEquals("Standup", EventTitle.shorten("Standup - [Zoom]"))
    }

    @Test
    fun keepsTitlesWithoutAnAside() {
        assertEquals("Lunch", EventTitle.shorten("Lunch"))
        assertEquals("(Tentative)", EventTitle.shorten("(Tentative)"))
        assertNull(EventTitle.shorten(null))
    }
}
