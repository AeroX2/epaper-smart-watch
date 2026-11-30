package com.james.epaperwatch.ui

import android.Manifest.permission.CAMERA
import android.Manifest.permission.WRITE_EXTERNAL_STORAGE
import org.junit.Assert.assertEquals
import org.junit.Test

class CameraPermissionsTest {
    @Test fun grantAccessToBothCameraAndGalleryOnLegacyAndroid() {
        for (sdk in 26..28) {
            assertEquals(setOf(CAMERA, WRITE_EXTERNAL_STORAGE), photoPermissions(sdk).toSet())
        }
    }

    @Test fun scopedStorageNeedsOnlyCameraAccess() {
        assertEquals(listOf(CAMERA), photoPermissions(29))
        assertEquals(listOf(CAMERA), photoPermissions(34))
    }
}
