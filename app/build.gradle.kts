plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.astivale.citybuilder"
    compileSdk = 36

    defaultConfig {
        applicationId = "com.astivale.citybuilder"
        minSdk = 29
        targetSdk = 36
        versionCode = 2
        versionName = "0.0.2"

        ndk {
            // Release/shipping ABI is arm64-v8a (master plan). The
            // emulator smoke gate (docs/EMULATOR_GATE.md) builds a
            // separate x86_64 APK via -PastivaleAbi=x86_64; that
            // build is never sent to Nam or released.
            abiFilters += (project.findProperty("astivaleAbi") as String?)
                ?: "arm64-v8a"
        }
        externalNativeBuild {
            cmake {
                arguments += "-DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON"
            }
        }
    }

    buildTypes {
        debug {
            isMinifyEnabled = false
        }
        release {
            isMinifyEnabled = false
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../CMakeLists.txt")
        }
    }

    buildFeatures {
        prefab = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }
}

dependencies {
    implementation("androidx.games:games-activity:4.4.2")
    // GameActivity extends AppCompatActivity; the AppCompat theme in
    // the manifest needs the library declared explicitly.
    implementation("androidx.appcompat:appcompat:1.7.0")
}
