package app.gamenative.gamefixes

import android.content.Context
import app.gamenative.BuildConfig
import app.gamenative.data.GameSource
import com.winlator.container.Container
import java.io.File
import java.security.MessageDigest
import timber.log.Timber

/**
 * Batman: Arkham Origins (Steam 209000) — Batman Origins VR, a Win32 OpenXR mod (MIT licence,
 * https://github.com/junglejuz/Batman-Arkham-Origins-VR).
 *
 * The mod is a proxy DLL plus a game DLL: the game loads `xinput1_3.dll` from its own folder, that proxy loads
 * the mod, and the mod opens its own OpenXR session and draws both eyes. The whole install is a file copy into
 * `SinglePlayer\Binaries\Win32`; no game exe, package, shader or setting is edited, so a Steam verify or an
 * update cannot corrupt the game — it can only drop our files, and this fix puts them back.
 *
 * Payload: `filesDir/batman_origins_vr/` (the same place the other fixes keep their redistributables):
 *
 *     xinput1_3.dll                 the mod's proxy
 *     batman_origins.dll            the mod itself
 *     OriginsVR/bat-wipe.bin        recorded menu transition animation
 *     OriginsVR/quest_prompts.bin   Quest button pictures (optional, cosmetic)
 *
 * No payload, no changes: a build that does not ship the payload behaves exactly as before.
 *
 * The mod also needs NVIDIA's DLSS helper on a desktop, so this fix deliberately does not copy it: there is no
 * DLSS on a headset, and the mod logs `[dlss] helper not found` and carries on with DLSS off.
 *
 * A Quest-tuned `settings.ini` is written once, into the prefix's `AppData\Local\Batman_Origins`, and only when
 * the player has none: alternate frame warping on, DLSS off, a low render scale, reflections drawn once.
 * Anything the player changes later in the in-headset VR menu is kept.
 */
private const val ORIGINS_VR_PAYLOAD = "batman_origins_vr"
private const val ORIGINS_VR_SUBDIR = "SinglePlayer/Binaries/Win32"
private const val ORIGINS_VR_EXE_SHA256 =
    "1c373ed6edd3f5d42b097fcb2fc592811671b6f7d54b764b043b01e47871e5c2"

/** Copied next to the game exe. */
private val ORIGINS_VR_BINARIES = listOf("xinput1_3.dll", "batman_origins.dll")

/** Copied into the mod's own `OriginsVR` folder next to them. */
private val ORIGINS_VR_DATA = listOf("bat-wipe.bin", "quest_prompts.bin")

private val ORIGINS_VR_QUEST_PROFILE = """
    [launch]
    resolution_scale=0.55
    dlss=0
    [stereo]
    afw=1
    [view]
    reflect_per_eye=0
    [first_person]
    on=0
    level=1
    [arms]
    on=1
""".trimIndent() + "\n"

val STEAM_Fix_209000: KeyedGameFix = object : KeyedGameFix {
    override val gameSource = GameSource.STEAM
    override val gameId = "209000"

    override fun apply(
        context: Context,
        gameId: String,
        installPath: String,
        installPathWindows: String,
        container: Container,
    ): Boolean {
        return try {
            // VR only: the mod talks to the Windows OpenXR runtime that only the XR builds (legacyXr, modernXr) carry.
            // On a normal build nothing would use it, and an untouched install stays untouched.
            // (Game fixes run before the XR session sets XR_RUNTIME_JSON, so a per-launch test is not possible here;
            // see PR.md, "Gate" for the one-line change in XServerScreen that would make it per launch.)
            if (!BuildConfig.XR_BUILD) return false
            val binDir = binariesDir(installPath) ?: return false
            val exe = File(binDir, "BatmanOrigins.exe")
            val payload = File(context.filesDir, ORIGINS_VR_PAYLOAD)
            if (!payload.isDirectory) {
                Timber.tag("GameFixes").i("Batman Origins VR payload not shipped; leaving game %s alone", gameId)
                return false
            }
            if (!exeHasKnownHash(exe)) {
                Timber.tag("GameFixes").w(
                    "Batman Origins VR: %s is not the supported build; not installing the mod",
                    exe.absolutePath,
                )
                return false
            }

            var changed = false
            for (name in ORIGINS_VR_BINARIES) {
                if (copyIfSizeDiffers(File(payload, name), File(binDir, name))) changed = true
            }
            for (name in ORIGINS_VR_DATA) {
                val from = File(payload, "OriginsVR/$name")
                if (copyIfSizeDiffers(from, File(binDir, "OriginsVR/$name"))) changed = true
            }
            for (settings in localAppDataSettings(container)) {
                if (writeQuestProfileIfAbsent(settings)) changed = true
            }
            if (changed) {
                Timber.tag("GameFixes").i("Batman Origins VR installed into %s", binDir.absolutePath)
            }
            changed
        } catch (e: Exception) {
            Timber.tag("GameFixes").e(e, "Failed to install Batman Origins VR for game $gameId")
            false
        }
    }
}

/** The folder with the game exe: the game root plus our subfolder, or the folder given already. */
private fun binariesDir(installPath: String): File? {
    val nested = File(installPath, ORIGINS_VR_SUBDIR)
    if (File(nested, "BatmanOrigins.exe").isFile) return nested
    if (File(installPath, "BatmanOrigins.exe").isFile) return File(installPath)
    return null
}

/**
 * Copies [from] to [to] unless [to] already has the same size. Size is the cheap test: it catches the case that
 * matters (a Steam update or verify removed our file), and it keeps a launch with nothing to do free.
 * Returns true when something was written.
 */
private fun copyIfSizeDiffers(from: File, to: File): Boolean {
    if (!from.isFile) {
        Timber.tag("GameFixes").w("Batman Origins VR payload file missing: %s", from.absolutePath)
        return false
    }
    if (to.isFile && to.length() == from.length()) return false
    to.parentFile?.mkdirs()
    val temp = File(to.absolutePath + ".part")
    from.copyTo(temp, overwrite = true)
    if (!temp.renameTo(to)) {
        temp.delete()
        throw IllegalStateException("Could not move ${temp.absolutePath} into place")
    }
    return true
}

/** The retail single-player exe the mod supports; any other build is left alone. */
private fun exeHasKnownHash(exe: File): Boolean {
    val digest = MessageDigest.getInstance("SHA-256")
    exe.inputStream().use { input ->
        val buffer = ByteArray(1 shl 16)
        while (true) {
            val read = input.read(buffer)
            if (read <= 0) break
            digest.update(buffer, 0, read)
        }
    }
    return digest.digest().joinToString("") { "%02x".format(it) } == ORIGINS_VR_EXE_SHA256
}

/**
 * `<prefix>/drive_c/users/<user>/AppData/Local/Batman_Origins/settings.ini` for every user in the prefix. The
 * mod's own folder may not exist yet: the mod makes it on its first launch, and we make it when we write.
 */
private fun localAppDataSettings(container: Container): List<File> {
    val users = File(container.rootDir, ".wine/drive_c/users").listFiles() ?: return emptyList()
    return users
        .filter { File(it, "AppData/Local").isDirectory }
        .map { File(it, "AppData/Local/Batman_Origins/settings.ini") }
}

/** Writes the headset profile only when the player has no settings yet. Returns true when it wrote one. */
private fun writeQuestProfileIfAbsent(settings: File): Boolean {
    if (settings.isFile) return false
    settings.parentFile?.mkdirs()
    settings.writeText(ORIGINS_VR_QUEST_PROFILE)
    Timber.tag("GameFixes").i("Wrote the Batman Origins VR headset profile to %s", settings.absolutePath)
    return true
}
