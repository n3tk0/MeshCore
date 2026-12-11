# R8 rules for the release build (minify + shrink resources). The debug build is not minified.
# Compose, AndroidX and kotlinx.coroutines bring their own consumer rules; org.json is the Android framework's.
# No kotlinx.serialization is used. Reflection in the app: BluetoothGatt.refresh() (a framework class, not renamed).

# osmdroid (the network map): tile sources, overlays and the cache manager are created and called by name/by class
-keep class org.osmdroid.** { *; }
-dontwarn org.osmdroid.**

# Nordic DFU library, and the app's own DfuService (named in the manifest, started by class)
-keep class no.nordicsemi.android.dfu.** { *; }
-dontwarn no.nordicsemi.android.dfu.**
-keep class io.github.n3tk0.loraota.flash.DfuService { *; }

# Enum constants that are saved by name (.name / valueOf in JSON and preferences) keep their names
-keepclassmembers enum io.github.n3tk0.loraota.** {
    <fields>;
    public static **[] values();
    public static ** valueOf(java.lang.String);
}

# the delta library (module :delta) is plain Kotlin without reflection; error texts show exception class names of the JDK only
# Readable stack traces in crash reports from the field
-keepattributes SourceFile,LineNumberTable
-renamesourcefileattribute SourceFile
