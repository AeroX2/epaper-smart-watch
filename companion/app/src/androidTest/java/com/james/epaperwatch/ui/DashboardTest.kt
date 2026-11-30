package com.james.epaperwatch.ui

import android.view.View
import android.widget.ScrollView
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.james.epaperwatch.R
import com.james.epaperwatch.data.Prefs
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeFalse
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class DashboardTest {
    @Test fun firstRunHidesEmptyHistoryAndRestoresSettingsPosition() {
        val instrumentation = InstrumentationRegistry.getInstrumentation()
        assumeFalse(Prefs(instrumentation.targetContext).isPaired)
        ActivityScenario.launch(MainActivity::class.java).use { scenario ->
            instrumentation.waitForIdleSync()
            var position = 0
            scenario.onActivity { activity ->
                val scroll = activity.findViewById<ScrollView>(R.id.dashboard_scroll)
                for (label in listOf("Watch battery", "Last 7 days")) {
                    val matches = ArrayList<View>()
                    scroll.findViewsWithText(matches, label, View.FIND_VIEWS_WITH_TEXT)
                    assertFalse(matches.any { it.isShown })
                }
                scroll.scrollTo(0, scroll.height)
                position = scroll.scrollY
                assertTrue(position > 0)
            }
            scenario.recreate()
            instrumentation.waitForIdleSync()
            scenario.onActivity { activity ->
                assertEquals(position, activity.findViewById<ScrollView>(R.id.dashboard_scroll).scrollY)
            }
        }
    }
}
