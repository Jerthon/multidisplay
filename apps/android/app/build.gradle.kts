plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

/** O mesmo aplicativo para aparelhos antigos, com as últimas bibliotecas que ainda os aceitam (decisão 0011). */
val old = providers.gradleProperty("multidisplay.antigo").get().toBoolean()
if (old) layout.buildDirectory = layout.projectDirectory.dir("build/antigo")

val abis = providers.gradleProperty("multidisplay.abis").orNull?.split(',')
    ?: listOf(if (old) "armeabi-v7a" else "arm64-v8a")
val nativeJobs = providers.gradleProperty("multidisplay.jobs").get()

// Uma versão só, a do CMakeLists.txt da raiz, para o computador e o aplicativo.
val (major, minor, patch) = Regex("""VERSION (\d+)\.(\d+)\.(\d+)""")
    .find(rootDir.resolve("../../CMakeLists.txt").readText())!!.destructured

// A assinatura de distribuição vem do ambiente (tools/android-key.sh); sem ela, o pacote sai sem assinatura.
val signingStore = providers.environmentVariable("MD_ANDROID_KEYSTORE").orNull

android {
    namespace = "br.multidisplay.android"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "br.multidisplay.android"
        minSdk = if (old) 22 else 30
        targetSdk = 36
        versionCode = major.toInt() * 10_000 + minor.toInt() * 100 + patch.toInt()
        versionName = "$major.$minor.$patch" + if (old) "-antigo" else ""
        testInstrumentationRunner = "br.multidisplay.android.CableOverAdb"
        ndk { abiFilters += abis }
        // Quem desenha os vetores é o Compose, que entende o degradê do logotipo em qualquer versão.
        vectorDrawables.useSupportLibrary = old
        externalNativeBuild {
            cmake {
                // O limite de tarefas evita que o ninja ocupe todos os núcleos da máquina.
                arguments += listOf(
                    "-DANDROID_STL=c++_static",
                    "-DANDROID_WEAK_API_DEFS=ON",
                    "-DMD_PROJECT_VERSION=$major.$minor.$patch",
                    "-DCMAKE_JOB_POOLS=leve=$nativeJobs",
                    "-DCMAKE_JOB_POOL_COMPILE=leve",
                    "-DCMAKE_JOB_POOL_LINK=leve",
                )
                targets += "multidisplay"
            }
        }
    }

    signingConfigs {
        if (signingStore != null) {
            create("distribuicao") {
                storeFile = file(signingStore)
                storePassword = System.getenv("MD_ANDROID_KEYSTORE_PASSWORD")
                // Um arquivo PKCS 12 tem uma senha só, para ele e para a chave.
                keyPassword = storePassword
                keyAlias = "multidisplay"
            }
        }
    }

    buildTypes {
        debug {
            applicationIdSuffix = ".ensaio"
            // Sem otimização, o áudio e a cifra não acompanham o tempo real.
            externalNativeBuild.cmake.arguments += "-DCMAKE_BUILD_TYPE=RelWithDebInfo"
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.findByName("distribuicao")
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            // Aceita o CMake do sistema: o do SDK é antigo para o projeto.
            version = "3.25.0+"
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

    lint {
        abortOnError = true
        // Na versão antiga, bibliotecas paradas no tempo rendem avisos inevitáveis. Uso de recurso que o
        // aparelho não tem (NewApi) é erro nas duas.
        warningsAsErrors = !old
        // Avisos sobre versões novas mudam com o calendário, não com o código. O ChromeOS não é um alvo.
        // As conferências de versão que parecem sobrar servem à versão antiga.
        disable += listOf(
            "GradleDependency", "AndroidGradlePluginVersion", "NewerVersionAvailable", "OldTargetApi", "ChromeOsAbiSupport",
            "ObsoleteSdkInt",
        )
    }

    testOptions.unitTests.isReturnDefaultValues = true

    // Exemplos conferidos também pelos testes em C++.
    sourceSets["test"].resources.directories += rootDir.resolve("../../tests/fixtures").path
    // O ícone adaptável só existe a partir do Android 8.
    if (old) listOf("debug", "release").forEach { sourceSets[it].res.directories += "src/antigo/res" }
}

kotlin {
    compilerOptions { allWarningsAsErrors = true }
}

dependencies {
    implementation(platform(if (old) libs.antigo.compose.bom else libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.compose.material3)
    implementation(if (old) libs.antigo.activity.compose else libs.activity.compose)
    implementation(if (old) libs.antigo.lifecycle.compose else libs.lifecycle.compose)
    implementation(if (old) libs.antigo.core.ktx else libs.core.ktx)
    implementation(libs.coroutines)
    implementation(if (old) libs.antigo.zxing else libs.zxing)

    testImplementation(libs.junit)
    testImplementation(libs.json)
}
