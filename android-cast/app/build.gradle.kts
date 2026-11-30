import groovy.json.JsonOutput
import groovy.json.JsonSlurper
import java.security.MessageDigest
import java.util.HexFormat

plugins { id("com.android.application"); id("org.jetbrains.kotlin.android") }

android { namespace = "com.fuckingbms.cast"; compileSdk = 35
    defaultConfig { applicationId = "com.fuckingbms.cast.v2"; minSdk = 29; targetSdk = 35; versionCode = 17; versionName = "0.4.13"; testInstrumentationRunner = "com.fuckingbms.cast.CompanionInstrumentedChecks" }
    buildFeatures { buildConfig = true }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17" }
    testOptions { unitTests.isIncludeAndroidResources = true }
}

dependencies {
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20240303")
}

val siblingDashboard = rootProject.layout.projectDirectory.dir("../../espBmsSetting")
val localDashboardDist = rootProject.layout.projectDirectory.dir("../vercel/dist")
val dashboardDist = providers.gradleProperty("dashboardDist").map(layout.projectDirectory::dir)
    .orElse(providers.provider {
        if (siblingDashboard.asFile.isDirectory) siblingDashboard.dir("dist") else localDashboardDist
    })
val mainAssets = layout.projectDirectory.dir("src/main/assets")
val dashboardAssetsRoot = layout.buildDirectory.dir("generated/dashboard-assets")
val dashboardAssets by tasks.registering(Sync::class) {
    from(mainAssets)
    from(dashboardDist) {
        into("dashboard")
        exclude("apk/**", "firmware/**", "web/**", "instrument-themes/**")
    }
    inputs.property("dashboardSource", dashboardDist.map { it.asFile.path })
    into(dashboardAssetsRoot)

    doLast {
        val source = dashboardDist.get().asFile
        val bundled = destinationDir.resolve("dashboard")
        check(listOf("index.html", "web-update.json", "web-version.json").all { bundled.resolve(it).isFile }) {
            "Dashboard build is incomplete in $source. Build espBmsSetting or set -PdashboardDist to its dist directory."
        }
        val json = JsonSlurper()
        val manifest = json.parse(bundled.resolve("web-update.json")) as Map<*, *>
        val version = (json.parse(bundled.resolve("web-version.json")) as Map<*, *>)["version"]
        val sequence = when (val value = manifest["sequence"]) {
            is Int -> value.toLong()
            is Long -> value
            else -> null
        }
        check(version is String && version.matches(Regex("[A-Za-z0-9_-]{1,100}")) && version == manifest["version"] &&
            sequence != null && sequence in 1L..9_007_199_254_740_991L) {
            "Dashboard version or sequence is invalid in $source."
        }
        val files = manifest["files"] as? List<*> ?: error("Dashboard resource list missing in $source.")
        val paths = mutableSetOf<String>()
        val digest = MessageDigest.getInstance("SHA-256")
        val hex = HexFormat.of()
        for (file in files) {
            val entry = file as? Map<*, *> ?: error("Invalid dashboard resource entry in $source.")
            val path = entry["path"] as? String ?: error("Dashboard resource path missing in $source.")
            check(path.matches(Regex("[A-Za-z0-9_./-]+")) &&
                path.split('/').all { it.isNotEmpty() && !it.startsWith('.') } && paths.add(path)) {
                "Invalid or duplicate dashboard resource path in $source: $path"
            }
            val asset = bundled.resolve(path)
            check(asset.isFile && hex.formatHex(digest.digest(asset.readBytes())) == entry["sha256"]) {
                "Dashboard resource missing or hash mismatch in $source: $path"
            }
        }
        check(paths.containsAll(listOf("index.html", "web-version.json"))) {
            "Dashboard resource list is incomplete in $source."
        }

        val updateConfig = destinationDir.resolve("dashboard-update.json")
        val trust = json.parse(updateConfig) as Map<*, *>
        updateConfig.writeText(JsonOutput.toJson(trust + ("bundledSequence" to sequence)))
        logger.lifecycle("Dashboard APK assets: $source (version $version, sequence $sequence)")
    }
}
android.sourceSets["main"].assets.setSrcDirs(listOf(dashboardAssetsRoot))
tasks.named("preBuild").configure { dependsOn(dashboardAssets) }
