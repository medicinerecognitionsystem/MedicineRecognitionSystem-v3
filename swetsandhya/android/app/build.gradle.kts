import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

/** The C++ core, which the server uses too. */
val core = rootProject.file("../../core")

// The four models are downloaded, not kept in Git. Without them the app would
// build and then fail at its first scan.
val coreFiles = listOf(
    "models/PP-OCRv6_det_small.onnx",
    "models/PP-OCRv6_rec_small.onnx",
    "models/PP-OCRv6_rec_tiny.onnx",
    "models/ch_ppocr_mobile_v2.0_cls_mobile.onnx",
    "data/ingredients.txt",
    "data/ingredients_extra.txt",
    "data/brands_nepal.csv",
    "data/ingredient_descriptions.db",
    "deps/android-arm64-v8a/opencv.done",
    "deps/android-x86_64/opencv.done",
)
val missing = coreFiles.filterNot { core.resolve(it).exists() }
check(missing.isEmpty()) { "Build the core's libraries first, see README.md. Missing in $core: $missing" }

android {
    namespace = "np.edu.mrs.swetsandhya"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "np.edu.mrs.swetsandhya"
        // ImageDecoder, used to convert HEIC photos, arrived in 28.
        minSdk = 28
        targetSdk = 36
        // New descriptions raise the minor number, such as from 3.0 to 3.1.
        versionCode = 1
        versionName = "1.0.0"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        ndk { abiFilters += listOf("arm64-v8a", "x86_64") }
        externalNativeBuild.cmake {
            targets += "swetsandhya"
            // Also in debug builds: without optimisation a scan takes minutes.
            arguments += listOf("-DCMAKE_BUILD_TYPE=Release", "-DANDROID_STL=c++_static")
        }
    }

    externalNativeBuild.cmake {
        path = file("src/main/cpp/CMakeLists.txt")
        version = "3.22.1"
    }

    sourceSets.named("main") {
        assets.srcDirs(core.resolve("models"), core.resolve("data"))
    }

    // Read from the APK directly, without a copy in memory.
    androidResources.noCompress += "onnx"
    // Compressed, the libraries for the other kind of processor cost little.
    packaging.jniLibs.useLegacyPackaging = true

    buildFeatures.compose = true

    // android.util.Log does nothing in unit tests, instead of throwing.
    testOptions.unitTests.isReturnDefaultValues = true

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
    }
}

dependencies {
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.material3)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.camera.camera2)
    implementation(libs.androidx.camera.view)
    implementation(libs.androidx.concurrent.futures)
    implementation(libs.kotlinx.coroutines.android)

    testImplementation(libs.junit)
    testImplementation(libs.kotlinx.coroutines.test)
    // The org.json in android.jar is a stub on the JVM.
    testImplementation(libs.json)

    androidTestImplementation(libs.androidx.test.runner)
    androidTestImplementation(libs.androidx.test.junit)
}
