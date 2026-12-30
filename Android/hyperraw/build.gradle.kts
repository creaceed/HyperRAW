plugins {
    alias(libs.plugins.android.library)
}

group = "com.creaceed"
version = "0.1.0-SNAPSHOT"

android {
    namespace = "com.creaceed.hyperraw"
    compileSdk = 37
    ndkVersion = "30.0.16248370"

    defaultConfig {
        minSdk = 23

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                arguments += "-DANDROID_STL=c++_static"
                targets += "hyperraw_jni"
            }
        }

        consumerProguardFiles("consumer-rules.pro")
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "4.1.2"
        }
    }

    publishing {
        singleVariant("release") {
            withSourcesJar()
        }
    }
}

