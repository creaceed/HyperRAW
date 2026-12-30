plugins {
    alias(libs.plugins.android.application)
}

android {
    namespace = "com.creaceed.hyperraw.sample"
    compileSdk = 37

    defaultConfig {
        applicationId = "com.creaceed.hyperraw.sample"
        minSdk = 23
        targetSdk = 37
        versionCode = 1
        versionName = "0.1.0"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    implementation(project(":hyperraw"))
}

