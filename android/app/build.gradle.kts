plugins { id("com.android.application") }
layout.buildDirectory.set(file("../../build/gradle/app"))
android {
    namespace = "com.hcu.port"
    compileSdk = 34
    ndkVersion = "29.0.14206865"
    defaultConfig {
        applicationId = "com.hcu.port"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "0.1.0-dev"
        ndk { abiFilters.add("arm64-v8a") }
        externalNativeBuild {
            cmake {
                arguments("-DANDROID_STL=c++_shared")
                providers.gradleProperty("hcuRecompObjectDir").orNull?.let {
                    arguments("-DHCU_RECOMP_OBJECT_DIR=$it")
                }
                targets("hcu", "main_hook", "hook_impl", "file_redirect_hook", "gsl_alloc_hook")
            }
        }
    }
    buildTypes {
        debug { isDebuggable = true; isJniDebuggable = false }
        release { isMinifyEnabled = false; signingConfig = signingConfigs.getByName("debug") }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.31.6"
            buildStagingDirectory = file("../../build/cxx")
        }
    }
    packaging { jniLibs { useLegacyPackaging = true } }
}
