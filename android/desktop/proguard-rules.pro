# ProGuard for the release build (createReleaseDistributable / packageReleaseMsi): shrinks only, no renaming.
# Compose and Skiko bring their own rules with the Compose Gradle plugin.

# Texts.bind() numbers the Txt ids by reflection
-keep class io.github.n3tk0.loraota.Txt { *; }

# JNA (Windows DPAPI, SetThreadExecutionState): structures and interfaces by reflection
-keep class com.sun.jna.* { *; }
-keep class com.sun.jna.ptr.** { *; }
-keep class com.sun.jna.win32.** { *; }
-keep class * extends com.sun.jna.Structure { *; }
-keep class * implements com.sun.jna.** { *; }
-keep interface * extends com.sun.jna.Library { *; }
-keep class io.github.n3tk0.loraota.desktop.PowerKeeper** { *; }
-dontwarn com.sun.jna.**

# the COM port functions of kernel32
-keep class io.github.n3tk0.loraota.desktop.WinSerial** { *; }

# msi.dll (is this the installed or the portable copy?)
-keep class io.github.n3tk0.loraota.desktop.InstallKind** { *; }

# Dispatchers.Main on Swing comes through ServiceLoader
-keep class kotlinx.coroutines.swing.SwingDispatcherFactory { *; }
-keep class kotlinx.coroutines.internal.MainDispatcherFactory { *; }

# org.json (backups, releases, helper protocol)
-keep class org.json.** { *; }

-dontwarn kotlinx.coroutines.debug.**
-dontwarn org.slf4j.**
-dontwarn java.lang.invoke.**
-dontwarn kotlinx.datetime.**
-dontwarn kotlinx.serialization.**
