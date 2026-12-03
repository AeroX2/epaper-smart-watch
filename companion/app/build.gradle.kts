import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

/**
 * Short hash of the checked-out commit, with "-dirty" when tracked files of
 * the app differ from it; "unknown" without git.
 */
fun gitCommit(): String {
    fun git(vararg args: String): String? = try {
        val process = ProcessBuilder("git", *args)
            .directory(rootDir)
            .redirectErrorStream(true)
            .start()
        val output = process.inputStream.bufferedReader().readText().trim()
        if (process.waitFor() == 0) output else null
    } catch (e: java.io.IOException) {
        null
    }
    val commit = git("rev-parse", "--short=7", "HEAD")?.takeIf { it.isNotEmpty() }
        ?: return "unknown"
    val dirty = git("status", "--porcelain", "--untracked-files=no", "--", ".")
    return if (dirty.isNullOrEmpty()) commit else "$commit-dirty"
}

android {
    namespace = "com.james.epaperwatch"
    compileSdk = 34

    defaultConfig {
        applicationId = "com.james.epaperwatch"
        minSdk = 26
        targetSdk = 34
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        versionCode = System.getenv("APP_VERSION_CODE")?.toIntOrNull() ?: 3
        // A tagged CI release is named after its tag; every other build after
        // the git commit it was built from.
        versionName = System.getenv("APP_VERSION_NAME")?.takeIf { it.isNotBlank() }
            ?: gitCommit()
    }

    // Release signing key. CI passes it in environment variables (from the
    // repository secrets); on a PC it is read from
    // ~/.android/epaper-watch-release/keystore.properties. Without either,
    // release builds come out unsigned. Keep the keystore backed up: an app
    // signed with a different key cannot be installed over this one.
    val releaseSigning = run {
        val env = System.getenv()
        val local = Properties().apply {
            val file = File(System.getProperty("user.home"),
                ".android/epaper-watch-release/keystore.properties")
            if (file.isFile) file.inputStream().use { load(it) }
        }
        val store = env["ANDROID_KEYSTORE_FILE"] ?: local.getProperty("storeFile")
        val password = env["ANDROID_KEYSTORE_PASSWORD"] ?: local.getProperty("storePassword")
        val alias = env["ANDROID_KEY_ALIAS"] ?: local.getProperty("keyAlias")
        if (store != null && password != null && alias != null && File(store).isFile) {
            signingConfigs.create("release") {
                storeFile = File(store)
                storePassword = password
                keyAlias = alias
                keyPassword = password
            }
        } else {
            null
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = releaseSigning
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    // Health Connect step sync and its suspend API.
    implementation("androidx.health.connect:connect-client:1.1.0-alpha08")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.8.1")
    // Camera remote (the watch's Camera app): preview and capture.
    implementation("androidx.activity:activity:1.8.2")
    implementation("androidx.camera:camera-camera2:1.4.2")
    implementation("androidx.camera:camera-lifecycle:1.4.2")
    implementation("androidx.camera:camera-view:1.4.2")
    // ProcessCameraProvider.getInstance() returns a Guava ListenableFuture.
    // (The standalone listenablefuture artifact resolves to an empty placeholder here.)
    implementation("com.google.guava:guava:33.2.1-android")

    testImplementation("junit:junit:4.13.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
    androidTestImplementation("androidx.test:runner:1.6.2")
}
