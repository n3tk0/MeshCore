pluginManagement {
    repositories {
        google()
        // Google's mirror of Maven Central first: repo.maven.apache.org answers CI runners with 429.
        maven("https://maven-central.storage-download.googleapis.com/maven2")
        mavenCentral()
        gradlePluginPortal()
    }
}
dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        // Google's mirror of Maven Central first: repo.maven.apache.org answers CI runners with 429.
        maven("https://maven-central.storage-download.googleapis.com/maven2")
        mavenCentral()
    }
}

rootProject.name = "LoraOta"
include(":delta", ":core", ":ui", ":app", ":desktop")
