plugins {
    id("org.jetbrains.kotlin.jvm")
    // Gradle's own plugin: test helpers (synthetic audio, a fake BTP/1 device) shared with :cli tests
    `java-test-fixtures`
}

kotlin {
    jvmToolchain(21)
    compilerOptions {
        jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17)
    }
}

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

dependencies {
    testImplementation("junit:junit:4.13.2")
}

// The ByOS Spotify Client ID (docs/COMPANION_SYNC.md 4.1): never in the repository. When the file
// exists on the build machine (BYOS_SPOTIFY_CLIENT_ID_FILE, or ~/.hibyos/spotify_client_id.txt),
// it becomes the resource the apps read (SpotifyClientId.builtIn); without it the apps only use the
// Client ID each user pastes. The generated folder is under build/, which git ignores.
val spotifyIdOut = layout.buildDirectory.dir("generated/companion")
val spotifyClientId by tasks.registering {
    val src = File(System.getenv("BYOS_SPOTIFY_CLIENT_ID_FILE") ?: (System.getProperty("user.home") + "/.hibyos/spotify_client_id.txt"))
    inputs.property("present", src.isFile)
    if (src.isFile) inputs.file(src)
    outputs.dir(spotifyIdOut)
    doLast {
        val d = spotifyIdOut.get().asFile.resolve("org/hibyos/companion"); d.deleteRecursively(); d.mkdirs()
        if (src.isFile) {
            val id = src.readText().trim().lowercase()
            require(Regex("^[0-9a-f]{32}$").matches(id)) { "${src.path} does not hold a Spotify Client ID (32 hex digits)" }
            d.resolve("spotify_client_id.txt").writeText(id)
        }
    }
}
sourceSets.main { resources.srcDir(spotifyClientId) }

tasks.test {
    useJUnit()
    maxHeapSize = "256m"   // the patcher must work in a phone-sized heap
    // optional inputs for the tests that need the real (not redistributable) firmware
    listOf("HIBYOS_FIRMWARE", "HIBYOS_REPO", "HIBYOS_PYTHON", "HIBYOS_EXPORT_PYTHON", "HIBYOS_SD", "HIBYOS_WORK", "HIBYOS_KEY_WORK",
        "HIBYOS_KERNEL").forEach { k ->
        System.getenv(k)?.let { environment(k, it) }
    }
    testLogging {
        events("passed", "skipped", "failed")
        showStandardStreams = true
        exceptionFormat = org.gradle.api.tasks.testing.logging.TestExceptionFormat.FULL
    }
    outputs.upToDateWhen { false }
}
