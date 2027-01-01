plugins {
    id("org.jetbrains.kotlin.jvm")
}

// The app's logic that needs no Android: the companion protocol, LoRa OTA, backup, releases, the tools.
// Used by the Android app (:app) and the Windows program (:desktop). Same packages as before, so the
// app's imports did not change.

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

kotlin {
    compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) }
}

dependencies {
    api(project(":delta"))
    api("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.9.0")
    // Android has org.json built in; the desktop program adds the jar itself
    compileOnly("org.json:json:20240303")
    testImplementation(kotlin("test"))
    testImplementation("org.json:json:20240303")
    testImplementation("org.jetbrains.kotlinx:kotlinx-coroutines-test:1.9.0")
}

tasks.test {
    useJUnitPlatform()
}
