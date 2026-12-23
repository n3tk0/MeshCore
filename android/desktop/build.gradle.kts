import org.jetbrains.compose.desktop.application.dsl.TargetFormat

plugins {
    id("org.jetbrains.kotlin.jvm")
    id("org.jetbrains.kotlin.plugin.compose")
    id("org.jetbrains.compose")
}

// The Windows program "MeshCore Сервиз": the Android app's logic (:core) with a Compose Desktop window and the
// Bluetooth helper (ble-helper/, C#) for the Windows Bluetooth API. Build the installer on Windows:
//   dotnet publish desktop/ble-helper -c Release -o desktop/build/helper
//   ./gradlew :desktop:packageReleaseMsi   (or :desktop:createReleaseDistributable for the zip; ProGuard)

val appVersion = System.getenv("WINAPP_VERSION")?.trim()?.removePrefix("v").takeUnless { it.isNullOrEmpty() } ?: "1.0.0"

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

kotlin {
    compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) }
}

dependencies {
    implementation(project(":core"))
    implementation(project(":ui"))
    implementation(compose.desktop.currentOs)
    implementation(compose.material3)
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-swing:1.9.0")
    implementation("org.json:json:20240303")
    implementation("net.java.dev.jna:jna-platform:5.15.0")   // Windows DPAPI for passwords and backups
    testImplementation(kotlin("test"))
}

// the Android app's texts (Bulgarian default, English) for what :core reports (Txt) and the shared words
val appStrings by tasks.registering(Copy::class) {
    from("../app/src/main/res/values/strings.xml") { rename { "strings-bg.xml" } }
    from("../app/src/main/res/values-en/strings.xml") { rename { "strings-en.xml" } }
    into(layout.buildDirectory.dir("appStrings/texts"))
}
sourceSets.main { resources.srcDir(layout.buildDirectory.dir("appStrings")) }
tasks.processResources { dependsOn(appStrings) }

tasks.test { useJUnitPlatform() }

compose.desktop {
    application {
        mainClass = "io.github.n3tk0.loraota.desktop.MainKt"
        jvmArgs += "-Dmeshcore.version=$appVersion"   // what the update check compares with
        // release build (packageReleaseMsi / createReleaseDistributable): ProGuard drops unused classes
        buildTypes.release.proguard {
            configurationFiles.from(project.file("proguard-rules.pro"))
            version.set("7.6.1")   // reads Java 21 class files too (the plugin's default stops at 18)
            obfuscate.set(false)
            optimize.set(false)
        }
        nativeDistributions {
            targetFormats(TargetFormat.Msi)
            packageName = "MeshCoreService"
            packageVersion = appVersion
            description = "MeshCore repeater updates over the companion's Bluetooth"
            vendor = "n3tk0"
            modules("java.instrument", "jdk.unsupported", "jdk.crypto.ec", "java.net.http")
            // the Bluetooth helper (MeshCoreBle.exe), put there by `dotnet publish ... -o desktop/build/helper`
            appResourcesRootDir.set(layout.buildDirectory.dir("helper-root"))
            windows {
                menuGroup = "MeshCore"
                shortcut = true
                dirChooser = true
                perUserInstall = true
                upgradeUuid = "6f0d3c52-8f4e-4b8e-9a43-3d1f5e8a2c71"
                iconFile.set(project.file("icon.ico"))
            }
        }
    }
}

// appResourcesRootDir wants <root>/windows/<files>: copy the published helper there when it exists
val helperRoot by tasks.registering(Copy::class) {
    from(layout.buildDirectory.dir("helper")) { include("MeshCoreBle.exe") }
    into(layout.buildDirectory.dir("helper-root/windows"))
}
tasks.matching { it.name == "prepareAppResources" }.configureEach { dependsOn(helperRoot) }

// jlink --compress=zip-6 for the bundled Java runtime (~20 MB less). The plugin has the setting but does not
// offer it in its DSL yet, so it is set on the task directly.
tasks.withType<org.jetbrains.compose.desktop.application.tasks.AbstractJLinkTask>().configureEach {
    @Suppress("UNCHECKED_CAST")
    val level = javaClass.getMethod("getCompressionLevel\$compose").invoke(this) as Property<Any>
    val zip = javaClass.classLoader.loadClass("org.jetbrains.compose.desktop.application.internal.RuntimeCompressionLevel")
        .enumConstants.first { it.toString() == "ZIP" }
    level.set(zip)
}
