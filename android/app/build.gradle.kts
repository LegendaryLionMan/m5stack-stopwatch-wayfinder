plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.wayfinder.companion"
    compileSdk = 34

    defaultConfig {
        applicationId = "com.wayfinder.companion"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "1.0"

        // The Google API key is read from the user's own entry in the app, so
        // nothing secret is baked into the build. GOOGLE_MAPS_API_KEY can be
        // supplied through local.properties instead if you prefer.
        buildConfigField(
            "String",
            "GOOGLE_MAPS_API_KEY",
            "\"${project.findProperty("GOOGLE_MAPS_API_KEY") ?: ""}\"",
        )
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    // AGP 8 stopped generating BuildConfig unless it is asked for, and
    // buildConfigField above needs it.
    buildFeatures {
        buildConfig = true
    }
}

dependencies {
    // No third-party runtime dependencies on purpose: the app uses only the
    // Android framework (BluetoothGatt, LocationManager, Notification).
}
