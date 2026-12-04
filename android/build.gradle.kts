// The project builds with the Android Gradle Plugin. There is no Kotlin
// plugin version pinned here beyond what the AGP brings in, to keep the
// repository buildable with whatever Gradle the developer already has.
plugins {
    id("com.android.application") version "8.5.2" apply false
    id("org.jetbrains.kotlin.android") version "2.0.21" apply false
}
