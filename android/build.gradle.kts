plugins {
    id("com.android.application") version "8.9.1"
    id("org.jetbrains.kotlin.android") version "2.1.20"
}
android {
    namespace = "org.cirnobox.riox"
    compileSdk = 35
    defaultConfig {
        applicationId = "org.cirnobox.riox"
        minSdk = 30
        targetSdk = 35
        versionCode = 1
        versionName = "0.1"
        ndk { abiFilters += "arm64-v8a" }
    }
    buildFeatures { aidl = true; buildConfig = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    sourceSets["main"].jniLibs.srcDir("build/libs")
    sourceSets["main"].assets.srcDir("build/licenses")
}
dependencies {
    val offline = System.getenv("RIOX_AARS")
    if (offline != null) implementation(fileTree(offline) { include("*.aar") })
    else {
        implementation("dev.rikka.shizuku:api:13.1.5")
        implementation("dev.rikka.shizuku:provider:13.1.5")
    }
}
