import org.gradle.api.tasks.bundling.Zip
import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

val resolvedVersionName: String =
    (project.findProperty("versionName") as? String)?.trim()?.removePrefix("v")?.takeIf { it.isNotEmpty() }
        ?: "2.1.0"

val resolvedVersionCode: Int =
    (project.findProperty("versionCode") as? String)?.trim()?.toIntOrNull()
        ?: 20100

val envKeystorePath: String? = System.getenv("KEYSTORE_PATH")?.takeIf { it.isNotBlank() && file(it).isFile }
val envKeystorePassword: String? = System.getenv("KEYSTORE_PASSWORD")?.takeIf { it.isNotBlank() }
val envKeyAlias: String? = System.getenv("KEY_ALIAS")?.takeIf { it.isNotBlank() }
val envKeyPassword: String? = System.getenv("KEY_PASSWORD")?.takeIf { it.isNotBlank() }
val hasReleaseKeystore: Boolean =
    envKeystorePath != null && envKeystorePassword != null && envKeyAlias != null && envKeyPassword != null

android {
    namespace = "li.lyc.dhcpv6"
    compileSdk = 36
    buildToolsVersion = "36.0.0"
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "li.lyc.dhcpv6"
        minSdk = 26
        targetSdk = 36
        versionCode = resolvedVersionCode
        versionName = resolvedVersionName

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-Oz", "-Wall", "-Wextra", "-fno-rtti")
                abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
            }
        }
    }

    signingConfigs {
        if (hasReleaseKeystore) {
            create("release") {
                storeFile = file(envKeystorePath!!)
                storePassword = envKeystorePassword
                keyAlias = envKeyAlias
                keyPassword = envKeyPassword
            }
        }
    }

    buildTypes {
        debug {
            isMinifyEnabled = false
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
            signingConfig = if (hasReleaseKeystore) {
                signingConfigs.getByName("release")
            } else {
                // Fallback when no release keystore secret is configured so CI/local builds always produce installable APKs
                signingConfigs.getByName("debug")
            }
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    externalNativeBuild {
        cmake {
            path = file("CMakeLists.txt")
            version = "3.22.1"
        }
    }

    packaging {
        jniLibs {
            // Ensures PackageManager extracts libdhcpv6d.so into nativeLibraryDir with 0755 permissions on Android 10-16+
            useLegacyPackaging = true
        }
        resources {
            excludes += "/META-INF/{AL2.0,LGPL2.1}"
        }
    }

    testOptions {
        unitTests.isReturnDefaultValues = true
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
    }
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.ktx)
    implementation(libs.androidx.compose.runtime)
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.androidx.compose.animation)
    implementation(libs.androidx.compose.material3)
    implementation(libs.kotlinx.coroutines.core)
    implementation(libs.kotlinx.coroutines.android)

    testImplementation(libs.junit)
}

tasks.register<Zip>("packageMagiskModule") {
    group = "distribution"
    description = "Packages KanoDHCPv6 APK + systemless daemon scripts as a flashable Magisk / KernelSU / APatch module"
    dependsOn("assembleRelease")

    archiveFileName.set("KanoDHCPv6-Magisk-KernelSU-v$resolvedVersionName.zip")
    destinationDirectory.set(layout.buildDirectory.dir("outputs/magisk"))

    from(rootProject.file("magisk-module")) {
        filesMatching("module.prop") {
            filter { line ->
                when {
                    line.startsWith("version=") -> "version=v$resolvedVersionName"
                    line.startsWith("versionCode=") -> "versionCode=$resolvedVersionCode"
                    else -> line
                }
            }
        }
    }
    from(layout.buildDirectory.dir("outputs/apk/release")) {
        include("*.apk")
        rename { "KanoDHCPv6.apk" }
        into("apk")
    }
}
