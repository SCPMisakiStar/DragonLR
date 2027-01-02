package com.dragonlr.bt3;
import com.tenkaichiduo.ttt.TttBootFileStore;
import com.tenkaichiduo.ttt.TttDiagnostics;
import com.tenkaichiduo.ttt.TttEngineInstaller;
import com.tenkaichiduo.ttt.TttGameActivity;
import com.tenkaichiduo.ttt.TttSettings;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.ClipboardManager;
import android.content.ClipData;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.content.pm.ActivityInfo;
import android.database.Cursor;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.media.MediaPlayer;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.TextureView;
import android.util.Base64;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.BufferedReader;
import java.io.FileInputStream;
import java.io.InputStreamReader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.io.OutputStreamWriter;
import android.util.AtomicFile;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.ArrayList;
import java.util.List;
import java.lang.ref.WeakReference;
import java.nio.charset.StandardCharsets;

public class LauncherActivity extends Activity {
    static {
        System.loadLibrary("SDL3");
        System.loadLibrary("main");
    }

    private static native byte[] nativeGetCharacterCatalog(String charactersDirectory);

    private static final int NORMAL_COLOR = Color.WHITE;
    private static final int HIGHLIGHT_COLOR = Color.rgb(255, 207, 80);
    private static final int DISABLED_COLOR = Color.rgb(195, 195, 195);

    // The Launcher language is independent from the in-game language.
    // "auto" follows Android; "es" and "en" are explicit user overrides.
    private static final String PREFS_LAUNCHER_LANGUAGE = "dragonlr_launcher_language";
    private static final String PREF_LAUNCHER_LANGUAGE = "language";

    private String launcherLanguage() {
        String choice = getSharedPreferences(PREFS_LAUNCHER_LANGUAGE, MODE_PRIVATE)
                .getString(PREF_LAUNCHER_LANGUAGE, "auto");
        if ("es".equals(choice) || "en".equals(choice)) return choice;
        java.util.Locale deviceLocale = getResources().getConfiguration().getLocales().get(0);
        return deviceLocale != null && "es".equals(deviceLocale.getLanguage()) ? "es" : "en";
    }

    private void setLauncherLanguage(String language) {
        getSharedPreferences(PREFS_LAUNCHER_LANGUAGE, MODE_PRIVATE).edit()
                .putString(PREF_LAUNCHER_LANGUAGE, language).apply();
        // Rebuild the settings screen so both the panel and the main menu labels refresh.
        showSettingsMenu(7);
    }

    private String launcherPanelLabel(String value) {
        if (value == null || "es".equals(launcherLanguage())) return value;
        int separator = value.indexOf(" · ");
        if (separator > 0) {
            return launcherText(value.substring(0, separator)) + " · "
                    + launcherText(value.substring(separator + 3));
        }
        return launcherText(value);
    }

    private String launcherText(String value) {
        if (value == null) return null;
        if ("es".equals(launcherLanguage())) return value;
        // Selected menu entries prepend a checkmark; translate the label without losing it.
        if (value.startsWith("✓  ")) return "✓  " + launcherText(value.substring(3));
        String translated = ENGLISH_LAUNCHER_TEXT.get(value);
        if (translated != null) return translated;
        // Status dialogs often contain several independently generated Spanish lines.
        // Translate each line so a translated first line does not leave the rest in Spanish.
        if (value.indexOf('\n') >= 0) {
            String[] lines = value.split("\n", -1);
            StringBuilder localized = new StringBuilder(value.length() + 16);
            for (int i = 0; i < lines.length; i++) {
                if (i > 0) localized.append('\n');
                localized.append(launcherText(lines[i]));
            }
            return localized.toString();
        }
        // Many Launcher labels and operation results append a live value (percent,
        // filename, version, byte count or exception). Translate the stable prefix
        // instead of requiring an exact match for every possible runtime value.
        String bestKey = null;
        String bestValue = null;
        for (Map.Entry<String, String> entry : ENGLISH_LAUNCHER_TEXT.entrySet()) {
            String key = entry.getKey();
            if (key.length() > 0 && value.startsWith(key)
                    && (bestKey == null || key.length() > bestKey.length())) {
                bestKey = key;
                bestValue = entry.getValue();
            }
        }
        if (bestKey != null) return bestValue + launcherText(value.substring(bestKey.length()));
        return value.replace(" · ACTIVADO", " · ON")
                .replace(" · DESACTIVADO", " · OFF")
                .replace("ACTIVADO", "ON").replace("DESACTIVADO", "OFF")
                .replace("INSTALADO", "INSTALLED").replace("OCULTA", "HIDDEN")
                .replace(": supera el búfer del juego (", ": exceeds the game buffer (")
                .replace(" no pertenece al casillero ", " does not belong to character slot ")
                .replace(" ya existe un reemplazo de otro mod en ", " already has another mod's replacement at ")
                .replace(". Quítalo primero para no pisarlo.", ". Remove it first to avoid overwriting it.")
                .replace("tabla de bloques inválida", "invalid block table")
                .replace("offsets fuera de orden o fuera del archivo", "offsets are out of order or outside the file")
                .replace("el último offset no coincide con el tamaño", "the last offset does not match the file size")
                .replace("el modelo no tiene tercer bloque", "the model has no third block")
                .replace("el tercer bloque no es un modelo (pmdl)", "the third block is not a model (pmdl)")
                .replace("demasiado corto", "too short").replace("vacío", "empty")
                .replace(" archivos del casillero ", " files for character slot ")
                .replace(" del manifest.", " from the manifest.");
    }

    private String launcherTttImportMessage(String value) {
        if (value == null) return null;
        return launcherText(value.replace("ISO de juego guardada (", "Game ISO saved (")
                .replace("ELF descifrado guardado en almacenamiento privado (", "Decrypted ELF saved to private storage (")
                .replace("EBOOT original guardado en almacenamiento privado (", "Original EBOOT saved to private storage (")
                .replace("). Origen: ", "). Source: ")
                .replace("). Nombre de origen: ", "). Source filename: ")
                .replace("desconocido", "unknown"));
    }

    private String launcherTextLines(String value) {
        if (value == null) return null;
        String[] lines = value.split("\\n", -1);
        StringBuilder translated = new StringBuilder(value.length());
        for (int i = 0; i < lines.length; i++) {
            if (i > 0) translated.append('\n');
            String line = launcherText(lines[i]);
            line = line.replace(" bytes importados", " bytes imported")
                    .replace("no seleccionada", "not selected")
                    .replace("no seleccionado", "not selected");
            translated.append(line);
        }
        return translated.toString();
    }

    private static final Map<String, String> ENGLISH_LAUNCHER_TEXT = createEnglishLauncherText();

    private static Map<String, String> createEnglishLauncherText() {
        Map<String, String> map = new LinkedHashMap<>();
        String[][] entries = {
            {"Drivers","Drivers"},
            {"Predeterminado del sistema","System default"},
            {"Usa el controlador Vulkan/OpenGL ES que Android proporciona al dispositivo. Es la opción segura y permanece disponible como recuperación. Los paquetes externos descargados todavía no se pueden activar.","Uses the Vulkan/OpenGL ES driver supplied by Android for this device. This is the safe option and remains available for recovery. Downloaded external packages cannot be activated yet."},
            {"Controlador seleccionado: Predeterminado del sistema.","Selected driver: System default."},
            {"Detectando GPU y controladores...","Detecting GPU and graphics drivers..."},
            {"Descargar MaliSX2 (Mali)","Download MaliSX2 (Mali)"},
            {"Descargar Turnip estable (Adreno)","Download stable Turnip (Adreno)"},
            {"Descargar Turnip AIO experimental (Adreno)","Download experimental Turnip AIO (Adreno)"},
            {"Paquetes descargados","Downloaded packages"},
            {"Actualizar detección","Refresh detection"},
            {"Opciones de desarrollador de Android","Android developer options"},
            {"No hay paquetes de drivers descargados.","No driver packages downloaded."},
            {"Los ZIP se guardan en el almacenamiento privado de la aplicación y se verifican con SHA-256. Aún no están activados.","ZIP files are stored in the app's private storage and verified with SHA-256. They are not activated yet."},
            {"Descarga iniciada. Puedes seguir usando el launcher.","Download started. You can keep using the launcher."},
            {"Descarga completada: ","Download complete: "},
            {"Descarga fallida: ","Download failed: "},
            {"Eliminar paquete · ","Delete package · "},
            {"¿Eliminar este paquete descargado?","Delete this downloaded package?"},
            {"Paquete eliminado.","Package deleted."},
            {"No se pudo eliminar el paquete.","Could not delete the package."},
            {"Descargado y verificado; pendiente de integración del cargador nativo.","Downloaded and verified; native loader integration is still pending."},
            {"Actualizar detección","Refresh detection"},
            {"Opciones de desarrollador de Android","Android developer options"},
            {"GPU / RENDERER","GPU / RENDERER"},
            {"Fabricante:","Vendor:"},
            {"Renderer:","Renderer:"},
            {"OpenGL ES:","OpenGL ES:"},
            {"DISPOSITIVO","DEVICE"},
            {"SoC:","SoC:"},
            {"Hardware:","Hardware:"},
            {"Android:","Android:"},
            {"ABI:","ABI:"},
            {"OpenGL ES anunciado:","Reported OpenGL ES:"},
            {"VULKAN","VULKAN"},
            {"Soporte declarado: Vulkan ","Declared support: Vulkan "},
            {"Soporte Vulkan: hardware anunciado; versión no disponible","Vulkan support: hardware reported; version unavailable"},
            {"Soporte Vulkan: no anunciado por Android","Vulkan support: not reported by Android"},
            {"Nivel Vulkan declarado:","Declared Vulkan level:"},
            {"CONTROLADOR ACTIVO","ACTIVE DRIVER"},
            {"Se utiliza el controlador gráfico proporcionado por Android/el fabricante.","Using the graphics driver supplied by Android/the device manufacturer."},
            {"Los paquetes externos todavía no se instalan ni activan desde el launcher.","External driver packages cannot be installed or activated from the launcher yet."},
            {"Quitar reemplazo","Remove replacement"},
            {"No se puede acceder al almacenamiento de la app.","Could not access app storage."},
            {"Un frame de cada 30 espera a que la GPU esté libre y mide su tiempo a solas, y lo escribe en el registro (gpu-alone). Provoca un tirón pequeño cada segundo; úsalo solo para enviar registros. En Vulkan, 10 frames después se mide otro con todos los recortes a 1 píxel (gpu-lab) para separar el coste de relleno del coste por draw, y otro sin ningún draw (gpu-lab-nodraw) para medir solo los pases, otro sin cargar ni guardar adjuntos (gpu-lab-nopass) otro sin repetir nada, solo las subidas (gpu-lab-uploads) y otro sin copias ni efectos (gpu-lab-nonative); también se mide el frame sin los personajes (gpu-lab-nofighters), sin el escenario (gpu-lab-nostage), sin sus abanicos (gpu-lab-nofans) y sin los dibujos planos (gpu-lab-no2d), que además se parten en los que leen un frame buffer (gpu-lab-nofbtex), los que cubren más de un cuarto de la imagen (gpu-lab-nobig) y los que van a otros buffers de trabajo (gpu-lab-nowork), para ver cuánto cuesta cada clase: esos frames se ven mal a propósito. Con OpenGL ES no hay tirón: se mide un frame de cada 4 con una consulta asíncrona de la GPU (gpu-gl), si el driver la ofrece.","One frame out of every 30 waits for the GPU to become idle, measures its standalone time, and writes it to the log (gpu-alone). This causes a small stutter every second; use it only when collecting logs. On Vulkan, 10 frames later another frame is measured with all draws reduced to 1 pixel (gpu-lab) to separate fill cost from draw cost, along with a frame with no draws (gpu-lab-nodraw) to measure passes only, one without loading or storing attachments (gpu-lab-nopass), one without repeating anything and measuring uploads only (gpu-lab-uploads), and one without copies or effects (gpu-lab-nonative). It also measures frames without characters (gpu-lab-nofighters), the stage (gpu-lab-nostage), stage fans (gpu-lab-nofans), and flat drawings (gpu-lab-no2d). The latter are further split into those that read a framebuffer (gpu-lab-nofbtex), cover more than a quarter of the image (gpu-lab-nobig), or target other work buffers (gpu-lab-nowork), to estimate the cost of each category. These frames are intentionally rendered incorrectly. With OpenGL ES there is no stutter: one frame in four is measured using an asynchronous GPU query (gpu-gl), if supported by the driver."},
            {"Aviso: no todos los recursos declarados pudieron revalidarse. Actualiza el catálogo y revisa el paquete.","Warning: not all declared resources could be revalidated. Refresh the catalog and review the package."},
            {"Se aceptan .pak basados en ZIP que contengan character.json y sus recursos, o la carpeta raíz del personaje.","ZIP-based .pak files containing character.json and its resources are supported, as is the character's root folder."},
            {"Los .pak propietarios de otros motores/juegos requieren un extractor específico.","Proprietary .pak files from other engines/games require a dedicated extractor."},
            {"Para un Mod Lua completo, selecciona la carpeta raíz que contiene mod.lua. También puedes añadir archivos .lua individuales.","For a complete Lua mod, select the root folder containing mod.lua. You can also add individual .lua files."},
            {"Puedes importar archivos individuales o seleccionar la carpeta raíz del mod para conservar su estructura interna.","You can import individual files or select the mod's root folder to preserve its internal structure."},
            {"Todavía no hay carpetas de Mods Lua instaladas.","There are no Lua Mod folders installed yet."},
            {"Solo Android. Se aplica al backend gráfico activo. Normal conserva el límite de 32 creaciones de texturas por frame. Experimental permite hasta 96, manteniendo el mismo límite de memoria de 16 MB por frame. Puede reducir los aplazamientos y los reemplazos blancos durante cargas intensas, pero también aumentar los picos de trabajo del controlador gráfico. Si aparecen tirones, errores gráficos o cierres, vuelve a Normal. Se aplica dinámicamente durante la ejecución.","Android only. Applies to the active graphics backend. Normal keeps the limit at 32 texture creations per frame. Experimental allows up to 96 while keeping the same 16 MB memory limit per frame. It may reduce deferrals and white replacements under heavy loads, but can also increase graphics-driver workload spikes. If stuttering, visual errors, or crashes occur, switch back to Normal. Applies dynamically at runtime."},
            {"Solo Vulkan. Omite la comparación de profundidad cuando el estado es ALWAYS, el dibujo no escribe profundidad y no usa stencil. Es una operación redundante por definición; no modifica la profundidad almacenada ni el orden de dibujo. Puede no aportar FPS en GPU móviles basadas en tiles. Desactivado por defecto y requiere reiniciar.","Vulkan only. Skips the depth comparison when the state is ALWAYS, the draw does not write depth, and stencil is not used. The comparison is redundant by definition; stored depth and draw order are unchanged. It may not improve FPS on tile-based mobile GPUs. Disabled by default; requires a restart."},
            {"Solo funciona con Vulkan. Reduce a la mitad el tamaño de los índices transferidos cuando el frame tiene como máximo 65.536 vértices VU; requiere una conversión en CPU y podría no mejorar el rendimiento en todos los equipos. Si se supera ese límite, el motor vuelve automáticamente a índices de 32 bits. Desactivado por defecto y requiere reiniciar el juego.","Vulkan only. Halves the size of transferred indices when a frame has at most 65,536 VU vertices. This requires CPU conversion and may not improve performance on every device. If the limit is exceeded, the engine automatically falls back to 32-bit indices. Disabled by default; requires a game restart."},
            {"Solo Vulkan. El juego calcula un color medio de la escena con unos 14 pases minúsculos de 64x64; cada pase cuesta lo mismo a la GPU sin importar su tamaño. Esta opción recorta esa cadena (Mínima deja 3 pases, A la mitad deja la mitad). El color medio queda algo menos asentado, así que el brillo de las auras puede cambiar un poco: compara un combate con y sin ella. Se aplica al instante.","Vulkan only. The game calculates an average scene color using about 14 tiny 64x64 passes; each pass costs the GPU roughly the same regardless of its size. This option shortens that chain (Minimum leaves 3 passes; Half leaves half). The average color may be less stable, so aura brightness can change slightly. Compare a battle with and without it. Applies immediately."},
            {"Mantiene en caché hasta cuatro destinos GS usados recientemente por la preparación VU0. Cada acierto comprueba que la ranura siga apuntando al mismo framebuffer y actualiza su último uso; las asignaciones, liberaciones, generaciones y estados stale siguen pasando por la ruta original. Desactivado por defecto. Requiere reiniciar el juego.","Caches up to four recently used GS targets for VU0 preparation. Each hit verifies that the slot still points to the same framebuffer and updates its last-use time; allocations, releases, generations, and stale states continue through the original path. Disabled by default. Requires a game restart."},
            {"Cada dos segundos escribe en el registro una línea por medida (busca \"perf:\"): duración del tick del juego, su trabajo propio, el fotograma del renderizador y el intervalo entre imágenes, con un pequeño histograma. Sirve para localizar tirones en combate y enviar registros; casi no consume. Se aplica al instante.","Every two seconds, writes one line per metric to the log (search for \"perf:\"): game tick duration, game-only work, renderer frame time, and frame interval, with a small histogram. Useful for locating combat stutter and sharing logs; it has very low overhead. Applies immediately."},
            {"Para comparar rendimiento: activa las estadísticas, juega un combate de un minuto y envía el registro desde Historial. Cambiar de ajuste con el juego en segundo plano se aplica en un segundo.","To compare performance: enable statistics, play a one-minute battle, and share the log from History. Changing this setting while the game is in the background takes effect within one second."},
            {"Diagnóstico","Diagnostics"},
            {"No se pudo exportar la configuración.","Could not export settings."},
            {"El EBOOT debe estar descifrado (ELF MIPS). El descifrado automático aún no existe. La ISO es obligatoria: el motor lee los datos del juego de ella.","The EBOOT must be decrypted (MIPS ELF). Automatic decryption is not available yet. An ISO is required because the engine reads the game data from it."},
            {"Se aplican al iniciar Tag Team. Con un mando conectado los controles táctiles se ocultan.","These settings take effect when Tag Team starts. Touch controls are hidden when a controller is connected."},
            {"Aún no hay registros de Tag Team. Se crea uno cada vez que pulsas Iniciar.","There are no Tag Team logs yet. A log is created each time you press Start."},
            {"Se borra el motor descargado. Tus archivos importados (EBOOT, ISO) se conservan. Podrás volver a descargarlo.","The downloaded engine will be removed. Your imported files (EBOOT, ISO) will be kept. You can download it again later."},
            {"Se buscará el paquete ARM64 en GitHub Releases. Se descargará fuera de la APK, se verificará su SHA-256 y se instalará en el almacenamiento privado. El EBOOT y los datos del juego no se descargan.","The ARM64 package will be searched for in GitHub Releases. It will be downloaded separately from the APK, its SHA-256 will be verified, and it will be installed in private storage. The EBOOT and game data are not downloaded."},
            {"Comprobando publicación y preparando la descarga…","Checking the release and preparing the download…"},
            {"Módulos adicionales para ampliar la experiencia de DragonLR.","Additional modules to expand the DragonLR experience."},
            {"Las versiones se obtienen del repositorio TenkaichiDuo-Content. Si todavía no hay etiquetas publicadas, se ofrece la versión actual de desarrollo.","Versions are retrieved from the TenkaichiDuo-Content repository. If no releases have been tagged yet, the current development version is offered."},
            {"El módulo se carga mediante el sistema de Mods Lua al iniciar el juego. Se instala en el almacenamiento privado de la app (no se ve desde el explorador de archivos) y también aparece en F1 > Mods.","The module is loaded through the Lua Mods system when the game starts. It is installed in the app's private storage (not visible in file browsers) and also appears under F1 > Mods."},
            {"Formato aceptado: recursos de textura en el formato binario nativo que espera cada ruta/ID de BT3 (por ejemplo, recursos internos identificados como #AMT). No se convierten imágenes PNG/JPG automáticamente; deben estar preparadas para el cargador original.","Accepted format: texture resources in the native binary format expected by each BT3 path/ID (for example, internal resources identified as #AMT). PNG/JPG images are not converted automatically; they must be prepared for the original loader."},
            {"Formato: recursos de modelos y skins en los formatos ya implementados por DragonLR; la asignación al personaje debe ser automática.","Format: model and skin resources in the formats already supported by DragonLR; character assignment should be automatic."},
            {"Formato aceptado: archivos de voz en el formato nativo que espera cada ruta/ID del juego. Esta sección no convierte MP3/WAV ni valida la extensión: el recurso debe ser compatible con el cargador original.","Accepted format: voice files in the native format expected by each game path/ID. This section does not convert MP3/WAV or validate the extension; the resource must be compatible with the original loader."},
            {"Formatos: .mp3, .wav, .flac y .adx; también .m4a, que se convierte a WAV durante la importación. Las canciones nuevas se detectan al iniciar el juego.","Formats: .mp3, .wav, .flac, and .adx; .m4a is also supported and converted to WAV during import. New songs are detected when the game starts."},
            {"Catálogo de paquetes validados mediante el mismo verificador nativo del motor. Esta vista es informativa: no selecciona personajes ni modifica partidas.","Catalog of packages validated by the same native verifier used by the engine. This view is informational: it does not select characters or modify save data."},
            {"Copia los archivos originales de un personaje (modelos de sus trajes, animaciones, parámetros y bancos de voz) desde tu juego ya instalado a un ZIP con un manifiesto. No convierte ni cambia nada y se queda en este teléfono. Sirve para estudiar el formato y para tener la base de tus propios personajes.","Copies a character's original files (costume models, animations, parameters, and voice banks) from your installed game into a ZIP with a manifest. It does not convert or modify anything, and the archive stays on this phone. It is useful for studying the format and as a starting point for your own characters."},
            {"El número es el casillero del personaje en la pantalla de selección; los nombres vienen de la lista del roster. Las formas (transformaciones y fusiones) no tienen casillero propio.","The number is the character's slot on the selection screen; names come from the roster list. Forms (transformations and fusions) do not have their own slots."},
            {"Instala un ZIP como el que extrae esta pantalla, con sus archivos editados. Sustituye los del mismo casillero (no añade personajes a la selección). Se comprueba que cada archivo pertenezca al casillero, que quepa en el búfer del juego y que tenga la estructura correcta; eso no garantiza que se vea o juegue bien.","Installs a ZIP like the one exported by this screen, containing edited files. It replaces files in the same character slot (it does not add characters to the selection). Each file is checked for the correct slot, size limits, and structure; this does not guarantee that it will look or play correctly."},
            {"Mod Lua activado para el próximo inicio.","Lua mod enabled for the next launch."},
            {"Se eliminará ","The following will be deleted: "},
            {" de la biblioteca y también sus archivos de juego instalados. Esta acción no se puede deshacer."," from the library, along with its installed game files. This action cannot be undone."},
            {"Eliminar","Delete"},
            {"Reemplazar","Replace"},
            {"Instalar","Install"},
            {"Descargar","Download"},
            {"Actualizar","Update"},
            {"Abrir","Open"},
            {"Cerrar","Close"},
            {"COPIAR INFORME","COPY REPORT"},
            {"CERRAR","CLOSE"},
            {"COMPARTIR","SHARE"},
            {"GUARDAR .TXT","SAVE .TXT"},
            {"COPIAR","COPY"},
            {"ACEPTAR","OK"},
            {"JUGAR","PLAY"},
            {"VOLVER","BACK"},
            {"‹  VOLVER","‹  BACK"},
            {"‹ VOLVER","‹ BACK"},
            {"Info","Info"},
            {"Debug","Debug"},
            {"MISC","MISC"},
            {"Gameplay","Gameplay"},
            {"Iniciar Tag Team (experimental)","Start Tag Team (experimental)"},
            {"Motor TTTRecomp","TTTRecomp engine"},
            {"Archivos del juego","Game files"},
            {"Ajustes de TTT","TTT settings"},
            {"Registros de TTT","TTT logs"},
            {"Descargar/actualizar motor","Download/update engine"},
            {"Estado del motor","Engine status"},
            {"Eliminar motor","Remove engine"},
            {"Importar EBOOT ELF descifrado","Import decrypted EBOOT ELF"},
            {"Registro de actualización","Update log"},
            {"Inicia Budokai Tenkaichi 3 con la ISO seleccionada.","Launch Budokai Tenkaichi 3 with the selected ISO."},
            {"Administra las imágenes ISO de tu biblioteca.","Manage the ISO images in your library."},
            {"Información técnica del dispositivo.","Device technical information."},
            {"Diagnóstico y métricas disponibles.","Available diagnostics and metrics."},
            {"Registros de sesiones y errores guardados.","Saved session and error logs."},
            {"Ajustes de inicio compartidos con el motor y el menú del juego.","Startup settings shared with the engine and in-game menu."},
            {"La partida utilizará la instalación que esté seleccionada en Biblioteca.","The game will use the installation selected in Library."},
            {"PERSONAJES","CHARACTERS"},
            {"PERSONAJE %d","CHARACTER %d"},
            {"EXTRAER PERSONAJE","EXTRACT CHARACTER"},
            {"REEMPLAZAR PERSONAJE (EXPERIMENTAL)","REPLACE CHARACTER (EXPERIMENTAL)"},
            {"INSTALAR PAQUETE (ZIP)…","INSTALL PACKAGE (ZIP)…"},
            {"Preparando catálogo...","Preparing catalog..."},
            {"No se recibió el catálogo.","Catalog was not received."},
            {"No se recibió la ruta del paquete.","The package path was not received."},
            {"No se guardó ninguna referencia.","No baseline was saved."},
            {"Referencia local guardada para la versión ","Local baseline saved for version "},
            {"La referencia guardada no coincide con esta versión o estructura. No se comparó.","The saved baseline does not match this version or structure. No comparison was made."},
            {"El catálogo recibido no tiene un formato válido.","The received catalog has an invalid format."},
            {"CREAR / COMPARAR REFERENCIA LOCAL","CREATE / COMPARE LOCAL BASELINE"},
            {"RECALCULAR HUELLAS SHA-256","RECALCULATE SHA-256 HASHES"},
            {"COMPROBANDO ARCHIVOS...","CHECKING FILES..."},
            {"No se puede crear una referencia con recursos incompletos.","A baseline cannot be created while resources are incomplete."},
            {"Se guardarán las huellas actuales de este paquete en los datos privados de la aplicación. Esta referencia representa tu aceptación local; no es una firma oficial ni demuestra el origen del paquete.","The current hashes for this package will be saved in the app's private data. This is your local acceptance record; it is not an official signature and does not prove the package's origin."},
            {"Se eliminarán los archivos instalados de este módulo. Los demás mods no se modificarán.","The installed files for this module will be deleted. Other mods will not be changed."},
            {"Se borrarán solo los mapas que instaló este paquete. Tus demás escenarios no se tocan.","Only the maps installed by this package will be removed. Your other stages will remain untouched."},
            {"Se descargarán ","The following will be downloaded: "},
            {"No se pudo cambiar el estado del módulo.","Could not change module state."},
            {"No se pudo eliminar el módulo.","Could not remove the module."},
            {"No se encontraron paquetes válidos. Comprueba que cada carpeta incluya un character.json compatible.","No valid packages were found. Make sure each folder contains a compatible character.json."},
            {"EXPORTAR CONFIGURACIÓN","EXPORT SETTINGS"},
            {"IMPORTAR CONFIGURACIÓN","IMPORT SETTINGS"},
            {"Incluye los ajustes del juego y del Launcher (controles táctiles, sonido, capas). No incluye rutas, archivos del dispositivo, tu biblioteca ni datos de diagnóstico, así que el archivo sirve en otro teléfono.","Includes game and Launcher settings (touch controls, sound, and layers). It does not include paths, device files, your library, or diagnostic data, so the file can be used on another phone."},
            {"Un perfil guarda todos tus ajustes actuales para volver a ellos cuando quieras. Los perfiles se guardan solo en este dispositivo; usa Exportar para llevarlos a otro.","A profile saves all your current settings so you can restore them later. Profiles are stored only on this device; use Export to transfer one to another device."},
            {"Aplicar","Apply"},
            {"Ya existe","Already exists"},
            {"Nombre del perfil","Profile name"},
            {"Guardar perfil","Save profile"},
            {"Guardar","Save"},
            {"Escribe un nombre (letras, números, espacio, . _ -).","Enter a name (letters, numbers, spaces, . _ -)."},
            {"¿Reemplazar el perfil \"","Replace profile \""},
            {"Se reemplazarán tus ajustes actuales por los de ","Your current settings will be replaced with those from "},
            {"Algunos cambios se aplican al iniciar el juego de nuevo.","Some changes take effect the next time you start the game."},
            {"No se pudo preparar la exportación.","Could not prepare the export."},
            {"El perfil está dañado.","The profile is corrupted."},
            {"No se pudo completar la acción.","Could not complete the action."},
            {"No se pudo guardar el perfil.","Could not save the profile."},
            {"No se pudo aplicar la configuración.","Could not apply the settings."},
            {"No se pudo guardar el ajuste.","Could not save the setting."},
            {"Ajuste guardado. Se aplicará al iniciar el juego.","Setting saved. It will take effect when the game starts."},
            {"Configuración exportada.","Settings exported."},
            {"Configuración aplicada.","Settings applied."},
            {"No se pudo acceder al almacenamiento de ajustes.","Could not access settings storage."},
            {"Relación de aspecto","Aspect ratio"},
            {"4:3 · Original","4:3 · Original"},
            {"Estirados","Stretched"},
            {"Resolución, calidad visual de escenarios, proporción y sincronización.","Resolution, stage visual quality, aspect ratio, and synchronization."},
            {"Activa, desactiva y ajusta los efectos gráficos del juego.","Enable, disable, and adjust the game's visual effects."},
            {"Controla por separado cada grupo de sonido.","Control each audio group separately."},
            {"Personaliza los controles táctiles de la pantalla.","Customize the on-screen touch controls."},
            {"Ajustes para equilibrar fluidez y calidad visual.","Settings to balance performance and visual quality."},
            {"Configura el HUD, los menús y los elementos de la interfaz.","Configure the HUD, menus, and interface elements."},
            {"Selecciona un idioma instalado para los textos del juego.","Choose an installed language for in-game text."},
            {"Exporta, importa o guarda tu configuración como perfiles.","Export, import, or save your settings as profiles."},
            {"Opciones que modifican los controles y la experiencia de juego.","Options that change controls and the gameplay experience."},
            {"1x = 512 × 448 (resolución original). De 0.25x a 4x hay pasos de 0.25x; después se conservan 5x, 6x, 7x y 8x. Las escalas inferiores a 1x reducen la resolución interna.","1x = 512 × 448 (original resolution). From 0.25x to 4x, steps are 0.25x; 5x, 6x, 7x, and 8x are also available. Scales below 1x reduce internal resolution."},
            {"Calidad de escenarios","Stage quality"},
            {"100% conserva los escenarios originales. Al bajar el nivel se simplifican progresivamente las texturas, elementos animados y capas visuales; 0% aplica un aspecto más plano y tipo plástico. No modifica colisiones ni funcionamiento de objetos.","100% preserves the original stages. Lower values progressively simplify textures, animated elements, and visual layers; 0% gives them a flatter, plastic-like look. Collisions and object behavior are unchanged."},
            {"Filtrado 2D suave","Smooth 2D filtering"},
            {"Android mantiene el juego en pantalla completa e inmersiva.","Android keeps the game in immersive fullscreen mode."},
            {"Reducción de efectos","Effect reduction"},
            {"100% conserva los efectos originales. Los niveles inferiores reducen gradualmente los filtros gráficos configurables; 0% desactiva estos filtros. El ajuste se guarda y se aplica al iniciar el juego.","100% preserves the original effects. Lower values gradually reduce configurable visual filters; 0% disables these filters. The setting is saved and applied when the game starts."},
            {"Contorno","Outline"},
            {"Tinte de profundidad","Depth tint"},
            {"Resplandor y brillo","Glow and glare"},
            {"Desenfoque de distancia","Distance blur"},
            {"Desenfoque de movimiento","Motion blur"},
            {"Clima","Weather"},
            {"La reducción de efectos también limita impactos visuales de combate. No modifica daño, colisiones ni lógica de combate. 100% conserva todos los efectos; valores menores reducen su frecuencia. Por debajo de 100% puede cambiar la apariencia.","Effect reduction also limits combat visual impacts. It does not change damage, collisions, or combat logic. 100% preserves all effects; lower values reduce their frequency. Appearance may change below 100%."},
            {"Efectos","Effects"},
            {"La música sigue la velocidad del juego","Music follows game speed"},
            {"Los niveles usan la misma escala de 0 a 200% que el menú interno, apartado Audio.","Levels use the same 0–200% scale as the in-game Audio menu."},
            {"Búfer de audio","Audio buffer"},
            {"Automático (recomendado)","Automatic (recommended)"},
            {"256 muestras (menor latencia)","256 samples (lower latency)"},
            {"512 muestras","512 samples"},
            {"1024 muestras (más estable)","1024 samples (more stable)"},
            {"Tamaño del búfer de salida de audio. Un búfer pequeño reduce el retraso del sonido pero puede cortarse en teléfonos modestos; uno grande es más estable y retrasa un poco el sonido. Requiere reiniciar el juego.","Audio output buffer size. A smaller buffer reduces audio delay but may stutter on modest phones; a larger buffer is more stable but adds a little delay. Requires a game restart."},
            {"Mostrar controles táctiles","Show touch controls"},
            {"Estilo de controles","Control style"},
            {"Tamaño de botones","Button size"},
            {"Opacidad","Opacity"},
            {"Vibración háptica (botones táctiles)","Haptic feedback (touch buttons)"},
            {"0 desactiva la vibración. El nivel se comparte con el menú interno del juego y solo afecta a los botones táctiles, no a la vibración del mando físico.","0 disables vibration. This level is shared with the in-game menu and affects only touch buttons, not physical controller vibration."},
            {"DRAGONOPTIMIZATION · MÓDULO NATIVO. Requiere DragonLR 0.1.39.6-android como versión mínima. Los controles siguientes escriben bt3_settings.txt y son consumidos por el motor nativo C/C++; no se crea una segunda copia de los ajustes.","DRAGONOPTIMIZATION · NATIVE MODULE. Requires DragonLR 0.1.39.6-android or later. The controls below write to bt3_settings.txt, which is read by the native C/C++ engine; no second copy of the settings is created."},
            {"Salto de fotogramas","Frame skipping"},
            {"Renderizador","Renderer"},
            {"Vulkan (recomendado)","Vulkan (recommended)"},
            {"OpenGL ES","OpenGL ES"},
            {"Hilo de renderizado","Rendering thread"},
            {"Activado (recomendado)","On (recommended)"},
            {"Desactivado","Disabled"},
            {"En Vulkan y equipos con más de 2 núcleos lógicos, separa el envío gráfico del hilo del juego para solapar trabajo de CPU. Requiere reiniciar. OpenGL y equipos de 2 núcleos o menos lo desactivan automáticamente.","On Vulkan devices with more than 2 logical cores, graphics submission runs separately from the game thread to overlap CPU work. Requires a restart. OpenGL and devices with 2 or fewer cores disable it automatically."},
            {"Movimiento fluido","Smooth motion"},
            {"Desactivado · 30 imágenes","Off · 30 frames"},
            {"60 imágenes","60 frames"},
            {"120 imágenes","120 frames"},
            {"240 imágenes","240 frames"},
            {"Reducir el movimiento fluido si el teléfono se calienta","Reduce smooth motion if the phone heats up"},
            {"Cuando Android indica que el teléfono está tibio, las imágenes intermedias bajan a dos por tick; si está caliente, se detienen para que el sistema no limite el rendimiento de todo el juego. Tu elección de Movimiento fluido no se modifica y las imágenes vuelven al enfriarse. Se aplica al instante.","When Android reports that the phone is warm, intermediate frames are reduced to two per tick; if it gets hot, they stop so the system does not throttle the entire game. Your Smooth Motion selection is unchanged, and intermediate frames return as the phone cools. Applies immediately."},
            {"Compartir la copia de alfa por frame","Share alpha copy per frame"},
            {"Hace una sola copia de los bytes alfa por frame en vez de una por cada tanda de capas que los consultan. Cada copia corta el pase de render y en la Mali de un combate pesado cuestan unos 12 ms. Solo comparte entre tandas de capas del escenario (las de la interfaz, como las barras de vida, siguen con su copia propia). Puede cambiar el aspecto de alguna capa del escenario: si lo ves, déjalo desactivado. Requiere reiniciar.","Makes one copy of alpha bytes per frame instead of one for every layer batch that requests them. Each copy interrupts the render pass and can cost about 12 ms on Mali during heavy combat. Sharing applies only to stage layer batches (interface layers such as health bars keep their own copy). It may change the appearance of some stage layers; disable it if you notice this. Requires a restart."},
            {"Caché de estado del escenario","Stage state cache"},
            {"Reduce el trabajo de la CPU en combate: las tiras del escenario que comparten exactamente el mismo estado se unen sin recalcularlo. No cambia la imagen, pero es nuevo; si ves algo distinto en el escenario, desactívalo.","Reduces CPU work during combat: stage strips with exactly the same state are grouped without recalculating it. It should not change the image, but this is new; disable it if you notice anything different."},
            {"Sombreado toon de los luchadores","Fighter toon shading"},
            {"Activado (original)","On (original)"},
            {"Cada luchador se dibuja en dos capas: la textura y encima el sombreado toon. En un combate eso son unos mil draws por capa y en una GPU modesta (por ejemplo Adreno 610) el tiempo de GPU sigue al número de draws. Desactivado omite la segunda capa: casi la mitad de los draws de los luchadores, a cambio de perder el sombreado tipo cel. No altera la lógica del juego. Se aplica en unos segundos, incluso con el juego en segundo plano.","Each fighter is drawn in two layers: the texture and toon shading on top. In combat, that is about a thousand draws per layer, and on a modest GPU (for example, Adreno 610), GPU time scales with draw count. Disabling it skips the second layer, nearly halving fighter draws at the cost of cel shading. Game logic is unchanged. Applies within seconds, even while the game is in the background."},
            {"Caché persistente de texturas","Persistent texture cache"},
            {"La caché guarda en almacenamiento las texturas de reemplazo ya decodificadas y sus mipmaps para reutilizarlas al iniciar de nuevo. No almacena modelos, animaciones, colisiones ni el estado de destrucción de los escenarios. Los hashes de las texturas del juego se siguen comprobando en tiempo real. Requiere reiniciar el juego y ocupa almacenamiento adicional.","The cache stores decoded replacement textures and their mipmaps so they can be reused on the next launch. It does not store models, animations, collisions, or stage destruction state. Game texture hashes are still checked in real time. Requires a restart and uses additional storage."},
            {"Son opciones del apartado Video del menú interno. El renderizador y el movimiento fluido pueden requerir reiniciar el juego; el movimiento fluido puede aumentar la carga y la latencia.","These options are also available under Video in the in-game menu. The renderer and Smooth Motion may require a restart; Smooth Motion can increase workload and latency."},
            {"Estilo del HUD","HUD layout"},
            {"En los bordes","At the edges"},
            {"Barras de vida extendidas","Extended health bars"},
            {"Centrado · estilo 4:3","Centered · 4:3 style"},
            {"Barras laterales","Side bars"},
            {"Negras","Black"},
            {"Borde","Border"},
            {"Paneles de personajes","Character panels"},
            {"Las opciones avanzadas de fuentes y tipografías permanecen en el apartado UI del menú interno porque dependen del catálogo de fuentes nativo.","Advanced font options remain in the in-game UI section because they depend on the native font catalog."},
            {"Remaster","Remaster"},
            {"Controles y HUD modernizados. La carga de ki se realiza con L2 y el panel de técnicas se abre con L1, el cambio de personajes en batallas por equipos se ejecuta L1+R1.","Modernized controls and HUD. Charge ki with L2, open the technique panel with L1, and switch characters in team battles with L1+R1."},
            {"Estilo de controles · ","Control style · "},
            {"Controles clásicos","Classic controls"},
            {"Controles modernos","Modern controls"},
            {"Controles clásicos: respetan los comandos originales ahora ejecutándose con L1 y su comando correspondiente.","Classic controls: preserve the original commands, now performed with L1 and the corresponding button."},
            {"Controles modernos: los controles estándar de Sparking Zero ejecutándose con L1 presionado.","Modern controls: Sparking Zero-style standard controls performed while holding L1."},
            {"Navegación táctil","Touch navigation"},
            {"Permite navegar por los menús compatibles tocando para confirmar y deslizando para cambiar de opción. Mantén pulsado o usa dos dedos para volver. No modifica los controles táctiles del combate.","Lets you navigate supported menus by tapping to confirm and swiping to change options. Long-press or use two fingers to go back. Does not change combat touch controls."},
            {"Fila MISC en Opciones","MISC row in Options"},
            {"Añade una fila MISC bajo Controller en la pantalla de Opciones del juego para abrir los ajustes del puerto. Si la desactivas, no hay acceso a MISC desde esa pantalla.","Adds a MISC row under Controller on the in-game Options screen to open port settings. If disabled, MISC cannot be accessed from that screen."},
            {"Intercambio de cuerpos de Ginyu","Ginyu body swap"},
            {"Cuando la Ultimate de Ginyu impacta correctamente, intercambia su cuerpo con el del rival alcanzado. Esta opción es independiente y está desactivada por defecto.","When Ginyu's Ultimate successfully hits, he swaps bodies with the opponent hit. This option is independent and disabled by default."},
            {"Transformaciones vinculadas","Linked transformations"},
            {"Permite las rutas especiales: Goku SSJ3 a SSJ4, Vegeta SSJ2 a SSJ4, Gohan a Ultimate y Freezer de primera forma a forma final. Desactívala para conservar las rutas normales. Requiere Estilo Sparking Zero (Gameplay Modern).","Enables special transformation paths: Goku SSJ3 to SSJ4, Vegeta SSJ2 to SSJ4, Gohan to Ultimate, and Frieza from first form to final form. Disable it to keep the normal paths. Requires Sparking Zero Style (Modern Gameplay)."},
            {"Modo PSP","PSP mode"},
            {"Controles al estilo Tenkaichi Tag Team (PSP). SELECT: transformar, combinado con el stick izquierdo para elegir la transformación. SELECT + L2: cambiar de personaje. Cruceta arriba: subir. Cruceta abajo: bajar. Cruceta a los lados: moverse como siempre. Doble toque de L2: explosión. Mantener L2: cargar ki. R2: elegir a qué compañero cambiar en un 5vs5 (cada toque pasa al siguiente; se necesitan 3 o más vivos). Se ocultan L1, R1, L3, R3 y el stick derecho. Se activa al iniciar el juego. Desactivado, todo es como siempre. No se combina con Estilo Sparking Zero.","Tenkaichi Tag Team (PSP)-style controls. SELECT: transform; combine with the left stick to choose a transformation. SELECT + L2: switch characters. D-pad up/down: move up/down. D-pad left/right: move as usual. Double-tap L2: burst. Hold L2: charge ki. R2: choose a teammate to switch to in 5v5 (each press moves to the next; at least 3 must be alive). L1, R1, L3, R3, and the right stick are hidden. Takes effect when the game starts. When disabled, controls work as usual. Cannot be combined with Sparking Zero Style."},
            {"Un idioma son hasta tres archivos .json (etiquetas, interfaz y textos del port) con el mismo código de idioma. Impórtalos juntos; cada uno se instala en su carpeta y lo que falte se muestra en inglés. Para traducir: exporta la plantilla, cambia \"locale\" (y el nombre del archivo), \"name\" y los campos \"text\", y vuelve a importarlo.","A language can contain up to three .json files (labels, interface, and port text) with the same language code. Import them together; each is installed in its folder, and missing entries fall back to English. To translate: export the template, change \"locale\" (and the filename), \"name\", and the \"text\" fields, then import it again."},
            {"El idioma elegido se guarda en menu_lang, la misma preferencia que utiliza el apartado UI del menú interno. Se aplica al volver a iniciar el juego.","The selected language is saved in menu_lang, the same preference used by the in-game UI section. It takes effect the next time the game starts."},
            {"No se encontraron paquetes de idioma adicionales en la instalación seleccionada. Usa Importar idioma para añadir uno.","No additional language packs were found in the selected installation. Use Import Language to add one."},
            {"Selecciona primero una instalación del juego.","Select a game installation first."},
            {"Esa plantilla se crea al iniciar el juego una vez.","That template is created the first time you launch the game."},
            {"¿Qué deseas hacer con este registro?","What would you like to do with this log?"},
            {"Compartir registro","Share log"},
            {"No se pudo abrir el enlace de Discord.","Could not open the Discord link."},
            {"No se pudo acceder al portapapeles.","Could not access the clipboard."},
            {"Información copiada.","Information copied."},
            {"No se pudo leer el registro.","Could not read the log."},
            {"Log copiado.","Log copied."},
            {"Selecciona un vídeo MP4 compatible.","Select a compatible MP4 video."},
            {"No se pudo crear la carpeta del vídeo.","Could not create the video folder."},
            {"No se pudo crear la carpeta de música.","Could not create the music folder."},
            {"No se pudo validar la instalación seleccionada.","Could not validate the selected installation."},
            {"Esta ISO todavía no está extraída. Vuelve a importarla desde Biblioteca.","This ISO has not been extracted yet. Import it again from Library."},
            {"Ya hay una importación ISO en curso.","An ISO import is already in progress."},
            {"No se pudo iniciar la importación ISO.","Could not start ISO import."},
            {"No se pudo iniciar el proceso de extracción.","Could not start extraction."},
            {"COPIANDO ISO · PREPARANDO","COPYING ISO · PREPARING"},
            {"ISO extraída y añadida a la biblioteca.","ISO extracted and added to the library."},
            {"El archivo no es una configuración de DragonLR.","This file is not a DragonLR settings file."},
            {"No se pudo exportar la plantilla.","Could not export the template."},
            {"No se pudo importar el vídeo: ","Could not import video: "},
            {"No se pudo importar la canción: ","Could not import music track: "},
            {"Vídeo del Launcher importado: ","Launcher video imported: "},
            {"Música del Launcher importada: ","Launcher music imported: "},
            {"No se pudo guardar el registro.","Could not save the log."},
            {"No se pudo guardar la configuración.","Could not save settings."},
            {"No se pudo abrir.","Could not open the file."},
            {"No se pudo iniciar la descarga.","The download could not be started."},
            {"No se pudo completar la descarga.","The download could not be completed."},
            {"Validando paquetes y recursos...","Validating packages and resources..."},
            {"Preparando la descarga...","Preparing download..."},
            {"Leyendo recursos en segundo plano. Los archivos no se modifican.","Reading resources in the background. Files will not be modified."},
            {"No se pudo acceder al almacenamiento.","Could not access storage."},
            {"No se pudo abrir el paquete o la carpeta de mods.","Could not open the package or mods folder."},
            {"No se pudo leer el paquete: ","Could not read the package: "},
            {"La instalación de la ISO falló: ","ISO installation failed: "},
            {"No se pudo eliminar la ISO.","Could not delete the ISO."},
            {"No se pudo iniciar la eliminación de la ISO.","Could not start ISO deletion."},
            {"Abrir servidor de Discord de TenkaichiDuo","Open the TenkaichiDuo Discord server"},
            {"Personalización","Customization"},
            {"Importar vídeo del Launcher","Import Launcher video"},
            {"Idioma del Launcher","Launcher language"},
            {"Idioma del juego","Game language"},
            {"Elige cómo se muestran los textos del Launcher. Esto no cambia el idioma del juego.","Choose the language used by the Launcher. This does not change the in-game language."},
            {"Automático (idioma del dispositivo)","Automatic (device language)"},
            {"Español","Spanish"},
            {"English","English"},
            {"Audio del vídeo: ","Video audio: "},
            {"Volumen del vídeo","Video volume"},
            {"Importar música del Launcher","Import Launcher music"},
            {"Audio de la música: ","Music audio: "},
            {"Volumen de la música","Music volume"},
            {"Capas del Launcher","Launcher layers"},
            {"RESTAURAR CAPAS","RESTORE LAYERS"},
            {"Capas restauradas.","Layers restored."},
            {"Fondo principal","Main background"},
            {"Marco superior","Top frame"},
            {"Marco inferior","Bottom frame"},
            {"BIBLIOTECA","LIBRARY"},
            {"HISTORIAL","HISTORY"},
            {"DIAGNÓSTICO","DIAGNOSTICS"},
            {"Jugar","Play"},
            {"Biblioteca","Library"},
            {"Opciones","Options"},
            {"Avanzado","Advanced"},
            {"Empezar","Start"},
            {"Extra","Extras"},
            {"Mods Lua","Lua Mods"},
            {"Texturas","Textures"},
            {"Voces","Voices"},
            {"Escenarios","Stages"},
            {"Musicas","Music"},
            {"Personajes","Characters"},
            {"Pantalla","Display"},
            {"Sonido","Sound"},
            {"Controles","Controls"},
            {"Rendimiento","Performance"},
            {"Interfaz","Interface"},
            {"Idioma","Language"},
            {"Importar/Exportar","Import/Export"},
            {"PANTALLA","DISPLAY"},
            {"EFECTOS","EFFECTS"},
            {"SONIDO","SOUND"},
            {"CONTROLES","CONTROLS"},
            {"RENDIMIENTO","PERFORMANCE"},
            {"INTERFAZ","INTERFACE"},
            {"IDIOMA","LANGUAGE"},
            {"IMPORTAR/EXPORTAR","IMPORT/EXPORT"},
            {"IMPORTAR ISO","IMPORT ISO"},
            {"ISO IMPORTADAS","IMPORTED ISOS"},
            {"Todavía no hay ISO en la biblioteca.","There are no ISOs in the library yet."},
            {"REPARAR ARCHIVOS","REPAIR FILES"},
            {"Reparar instalación","Repair installation"},
            {"Selecciona una ISO original USA de Budokai Tenkaichi 3. Cierra el juego antes de reparar. Se compararán los archivos byte por byte. Los archivos diferentes pueden ser mods o cambios intencionales; antes de sustituirlos se guardará una copia recuperable en la carpeta .repair-backup de la instalación. Los archivos idénticos se conservarán. ¿Continuar?","Select an original USA Budokai Tenkaichi 3 ISO. Close the game before repairing. Files will be compared byte by byte. Different files may be mods or intentional changes; before replacing them, a recoverable copy will be saved in the installation's .repair-backup folder. Identical files will be kept. Continue?"},
            {"La instalación seleccionada no está disponible para reparar.","The selected installation is not available for repair."},
            {"La instalación seleccionada ya no está disponible.","The selected installation is no longer available."},
            {"Ya hay una operación ISO en curso.","An ISO operation is already in progress."},
            {"COPIANDO ISO PARA REPARAR","COPYING REPAIR ISO"},
            {"VERIFICANDO Y REPARANDO ARCHIVOS","VERIFYING AND REPAIRING FILES"},
            {"REPARANDO ARCHIVOS","REPAIRING FILES"},
            {"Reparación completada. Las copias originales están en .repair-backup.","Repair completed. Original copies are stored in .repair-backup."},
            {"No se pudo completar la reparación: ","Could not complete the repair: "},
            {"No se pudo iniciar la reparación ISO.","Could not start ISO repair."},
            {"CONTINUAR","CONTINUE"},
            {"ELIMINAR ISO","DELETE ISO"},
            {"ELIMINANDO ISO","DELETING ISO"},
            {"  · SELECCIONADA","  · SELECTED"},
            {"COPIAR INFORMACION","COPY INFORMATION"},
            {"Información del dispositivo","Device information"},
            {"ACTUALIZAR INFORMACION","REFRESH INFORMATION"},
            {"DIAGNOSTICO DEL JUEGO","GAME DIAGNOSTICS"},
            {"ACTUALIZAR DATOS","REFRESH DATA"},
            {"ABRIR HISTORIAL","OPEN HISTORY"},
            {"Todavía no hay registros guardados.","There are no saved logs yet."},
            {"Resolución interna · ","Internal resolution · "},
            {"Presentación de los menús","Menu layout"},
            {"Proporción 4:3","4:3 aspect ratio"},
            {"Panorámicos (beta)","Widescreen (beta)"},
            {"16:9 · Panorámica","16:9 · Widescreen"},
            {"21:9 · Ultrapanorámica","21:9 · Ultrawide"},
            {"32:9 · Super ultrapanorámica","32:9 · Super ultrawide"},
            {"Música","Music"},
            {"Sonidos del escenario","Stage sounds"},
            {"Sincronización vertical (V-Sync)","Vertical sync (V-Sync)"},
            {"Tinte translúcido","Translucent tint"},
            {"Intensidad del resplandor","Glow intensity"},
            {"Intensidad del brillo","Brightness intensity"},
            {"Desenfoque de escenario nítido","Sharp stage blur"},
            {"PERFILES","PROFILES"},
            {"GUARDAR CONFIGURACIÓN ACTUAL…","SAVE CURRENT SETTINGS…"},
            {"Aún no hay perfiles guardados.","There are no saved profiles yet."},
            {"Perfil guardado.","Profile saved."},
            {"Aplicar configuración","Apply settings"},
            {"Perfil actualizado.","Profile updated."},
            {"Reemplazar con la configuración actual","Replace with current settings"},
            {"Cancelar","Cancel"},
            {"CANCELAR","CANCEL"},
            {"ELIMINAR","DELETE"},
            {"Aceptar","OK"},
            {"IMPORTAR IDIOMA…","IMPORT LANGUAGE…"},
            {"EXPORTAR PLANTILLA EN INGLÉS…","EXPORT ENGLISH TEMPLATE…"},
            {"Plantilla en inglés","English template"},
            {"Importar idioma","Import language"},
            {"ACTUALIZAR CATÁLOGO","REFRESH CATALOG"},
            {"PAQUETES VALIDADOS · ","VALIDATED PACKAGES · "},
            {"AÑADIR ARCHIVO(S)","ADD FILE(S)"},
            {"AÑADIR CARPETA COMPLETA","ADD ENTIRE FOLDER"},
            {"AÑADIR PAQUETE (.PAK)","ADD PACKAGE (.PAK)"},
            {"AÑADIR PAQUETE (CARPETA RAÍZ)","ADD PACKAGE (ROOT FOLDER)"},
            {"DESCARGAR E INSTALAR","DOWNLOAD AND INSTALL"},
            {"VOLVER A DESCARGAR","DOWNLOAD AGAIN"},
            {"VERSIONES DISPONIBLES","AVAILABLE VERSIONS"},
            {"Todavía no hay Mods Lua instalados.","There are no Lua Mods installed yet."},
            {"Todavía no hay escenarios añadidos.","No stages have been added yet."},
            {"Todavía no hay canciones añadidas.","No songs have been added yet."},
            {"Todavía no hay archivos de reemplazo instalados.","No replacement files have been installed yet."},
            {"Mostrar selector de idioma al iniciar","Show language selector on startup"},
            {"Idioma importado: ","Language imported: "},
            {"Opacidad · ","Opacity · "},
            {"Descargando ","Downloading "},
            {"CALCULANDO SHA-256...","CALCULATING SHA-256..."},
            {"ACTUALIZAR HISTORIAL","REFRESH HISTORY"},
            {"Presupuesto de creación de texturas","Texture creation budget"},
            {"Omitir comparación de profundidad redundante (experimental)","Skip redundant depth comparison (experimental)"},
            {"Índices VU de 16 bits (experimental)","16-bit VU indices (experimental)"},
            {"Cadena de brillo del juego (rendimiento)","Game glare chain (performance)"},
            {"Caché de destinos GS para VU0 (experimental)","GS target cache for VU0 (experimental)"},
            {"Registrar estadísticas de rendimiento","Log performance statistics"},
            {"Medir el tiempo de GPU","Measure GPU time"},
            {"VISIBLE","VISIBLE"},
            {"OCULTA","HIDDEN"},
            {"ACTIVAR MÓDULO","ENABLE MODULE"},
            {"DESACTIVAR MÓDULO","DISABLE MODULE"},
            {"NO INSTALADO","NOT INSTALLED"},
            {"INSTALADO","INSTALLED"},
            {"INFO","INFO"},
            {"DEBUG","DEBUG"},
            {"EXPERIMENTAL","EXPERIMENTAL"},
            {"Opciones en prueba para mejorar el rendimiento. Pueden cambiar un poco la imagen o fallar en algunos equipos: compáralas y desactívalas si algo se ve mal.","Experimental options to improve performance. They may slightly change the image or fail on some devices; compare them and disable them if anything looks wrong."},
            {"Herramientas para estudiar y preparar personajes con los archivos de tu propio juego.","Tools for studying and preparing characters using files from your own game."},
            {"Opciones para hacer pruebas y enviar registros. Escriben en el registro del juego; no cambian cómo se ve ni cómo se juega.","Options for testing and sharing logs. They write to the game log and do not change visuals or gameplay."},
            {"Las ISO compatibles (USA: SLUS-21678) aparecerán aquí para que puedas elegir cuál utilizar.","Compatible ISOs (USA: SLUS-21678) will appear here so you can choose which one to use."},
            {"Estos ajustes se guardan en bt3_settings.txt y se comparten con Misc dentro del juego. Se aplican al iniciar una partida.","These settings are saved in bt3_settings.txt and shared with the in-game Misc menu. They take effect when a match starts."},
            {"ACTIVOS","ENABLED"},
            {"DESACTIVADOS","DISABLED"},
            {"ACTIVAR","ENABLE"},
            {"DESACTIVAR","DISABLE"},
            {"Se muestran los primeros 100 archivos.","Showing the first 100 files."},
            {"Se muestran los primeros 100 mods.","Showing the first 100 mods."},
            {"Mod Lua desactivado.","Lua mod disabled."},
            {"Importar ISO del juego PSP","Import PSP game ISO"},
            {"Eliminar archivos importados","Delete imported files"},
            {"No se puede iniciar Tag Team","Tag Team cannot be started"},
            {"No se pudo importar","Import failed"},
            {"ISO TTT importada","TTT ISO imported"},
            {"Archivo TTT importado","TTT file imported"},
            {"No se pudo leer la ISO: ","Could not read ISO: "},
            {"No se pudo leer el archivo: ","Could not read file: "},
            {"No se pudo abrir el archivo seleccionado.","Could not open the selected file."},
            {"No se pudo crear el almacenamiento privado de TTT.","Could not create TTT private storage."},
            {"El archivo supera el límite de 64 MiB.","The file exceeds the 64 MiB limit."},
            {"El archivo está vacío o es demasiado pequeño.","The file is empty or too small."},
            {"No se pudo guardar el archivo.","Could not save the file."},
            {"No se pudo abrir la ISO seleccionada.","Could not open the selected ISO."},
            {"La ISO supera el límite de 4 GiB.","The ISO exceeds the 4 GiB limit."},
            {"La imagen es demasiado pequeña para ser una ISO de PSP.","The image is too small to be a PSP ISO."},
            {"No se encontró el descriptor ISO-9660 esperado en el sector 16.","The expected ISO-9660 descriptor was not found at sector 16."},
            {"Motor eliminado.","Engine removed."},
            {"No se pudo eliminar el motor.","Could not remove the engine."},
            {"Archivos eliminados.","Files deleted."},
            {"No se pudieron eliminar todos los archivos.","Could not delete all files."},
            {"Archivo de arranque: ","Boot file: "},
            {"TTTRecomp instalado","TTTRecomp installed"},
            {"No se pudieron consultar las versiones. Comprueba tu conexión e inténtalo de nuevo.","Could not check versions. Check your connection and try again."},
            {"No se encontraron personajes. Instala y selecciona primero el juego en la biblioteca.","No characters were found. Install and select the game in the library first."},
            {"Extrayendo el personaje ","Extracting character "},
            {"Personaje extraído: ","Character extracted: "},
            {"No se pudo extraer: ","Could not extract: "},
            {"Error extrayendo personaje ","Error extracting character "},
            {"No se pudo consultar el catálogo.","Could not query the catalog."},
            {"El componente nativo del catálogo no está disponible.","The native catalog component is unavailable."},
            {"Uno o más recursos cambiaron, faltan o no pudieron leerse.","One or more resources changed, are missing, or could not be read."},
            {"No se encontraron archivos compatibles para esta sección.","No compatible files were found for this section."},
            {"No se pudo importar la carpeta.","Could not import the folder."},
            {"No se pudo determinar la carpeta de destino.","Could not determine the destination folder."},
            {"No se pudo crear la carpeta de destino.","Could not create the destination folder."},
            {"No se pudo publicar el Mod Lua importado.","Could not publish the imported Lua Mod."},
            {"No se pudo leer la carpeta de Mods Lua.","Could not read the Lua Mods folder."},
            {"No se pudo cambiar el estado: ","Could not change status: "},
            {"No se pudo eliminar el contenido.","Could not delete the content."},
            {"Contenido desactivado.","Content disabled."},
            {"Contenido activado.","Content enabled."},
            {"Eliminar contenido","Delete content"},
            {"No se puede acceder a la carpeta de mods.","Cannot access the mods folder."},
            {"La ruta no pertenece a la biblioteca de mods.","The path does not belong to the mods library."},
            {"Controles táctiles: SÍ","Touch controls: YES"},
            {"Controles táctiles: NO","Touch controls: NO"},
            {"Tamaño de los controles:","Touch control size:"},
            {"Opacidad de los controles:","Touch control opacity:"},
            {"Pantalla:","Display:"},
            {"No se pudo abrir el vídeo.","Could not open the video."},
            {"No se pudo reemplazar el vídeo anterior.","Could not replace the previous video."},
            {"No se pudo guardar el vídeo importado.","Could not save the imported video."},
            {"No se pudo abrir el audio.","Could not open the audio."},
            {"No se pudo reproducir la música personalizada.","Could not play custom music."},
            {"Primero importa y selecciona una ISO en Biblioteca.","Import and select an ISO in Library first."},
            {"ISO seleccionada.","ISO selected."},
            {"ISO eliminada de la biblioteca.","ISO removed from the library."},
            {"No se pudo actualizar la biblioteca.","Could not update the library."},
            {"Extracción ISO completada.","ISO extraction completed."},
            {"Extracción ISO detenida: ","ISO extraction stopped: "},
            {"No se pudo extraer la ISO: ","Could not extract ISO: "},
            {"Plantilla exportada. Traduce los campos \"text\" y cambia locale y name.","Template exported. Translate the \"text\" fields and change locale and name."},
            {"Registro guardado como .txt.","Log saved as .txt."},
            {"ACTIVADO","ON"},
            {"DESACTIVADO","OFF"},
            {"INSTALADO · ","INSTALLED · "},
            {"SÍ","YES"},
            {"‹ VOLVER A EXTRAS","‹ BACK TO EXTRAS"},
            {"Pantalla: ","Screen: "},
            {"Estirar (llena toda la pantalla)","Stretch (fill the screen)"},
            {"Proporcional (con barras)","Fit (with bars)"},
            {"Controles táctiles: ","Touch controls: "},
            {"ISO de juego: ","Game ISO: "},
            {"EBOOT original: ","Original EBOOT: "},
            {"ELF MIPS descifrado: ","Decrypted MIPS ELF: "},
            {" bytes importados"," bytes imported"},
            {"no seleccionada","not selected"},
            {"no seleccionado","not selected"},
            {"No se pudo importar el archivo: ","Could not import file: "},
            {"No se pudo importar la ISO: ","Could not import ISO: "},
            {"No se pudo limpiar la copia anterior.","Could not clean up the previous backup."},
            {"No se pudo proteger el archivo anterior.","Could not protect the previous file."},
            {"No se pudo limpiar la copia anterior de la ISO.","Could not clean up the previous ISO backup."},
            {"No se pudo proteger la ISO anterior.","Could not protect the previous ISO."},
            {"No se pudo activar la nueva ISO.","Could not activate the new ISO."},
            {"ELF descifrado","Decrypted ELF"},
            {"EBOOT original","Original EBOOT"},
            {"guardado en almacenamiento privado","saved to private storage"},
            {"ISO de juego guardada","Game ISO saved"},
            {"Nombre de origen: ","Source name: "},
            {"Origen: ","Source: "},
            {"desconocido","unknown"},
            {"No se pudo crear el almacenamiento privado.","Could not create private storage."},
            {"No se pudo preparar la instalación.","Could not prepare the installation."},
            {"Todavía no existe el Release Android ARM64 de TTTRecomp.","The TTTRecomp Android ARM64 release does not exist yet."},
            {"GitHub respondió HTTP ","GitHub returned HTTP "},
            {"El Release no contiene ","The release does not contain "},
            {"El Release no publica un SHA-256 verificable para el paquete.","The release does not publish a verifiable SHA-256 for the package."},
            {"No se pudo descargar el paquete del Release.","Could not download the release package."},
            {"El paquete supera el límite de tamaño permitido.","The package exceeds the allowed size limit."},
            {"La verificación SHA-256 del paquete falló.","The package SHA-256 verification failed."},
            {"El paquete no contiene el runtime Android y su manifiesto.","The package does not contain the Android runtime and its manifest."},
            {"El paquete no corresponde al formato Android ARM64 esperado.","The package does not match the expected Android ARM64 format."},
            {"La biblioteca del motor no es un ELF compartido Android ARM64 válido.","The engine library is not a valid Android ARM64 shared ELF."},
            {"No se pudo preparar la actualización del motor.","Could not prepare the engine update."},
            {"No se pudo activar la instalación nueva.","Could not activate the new installation."},
            {"Error instalando TTTRecomp.","Error installing TTTRecomp."},
            {"La descarga supera el límite de tamaño permitido.","The download exceeds the allowed size limit."},
            {"El paquete contiene demasiadas entradas.","The package contains too many entries."},
            {"El paquete contiene una ruta no válida.","The package contains an invalid path."},
            {"El contenido expandido supera el límite permitido.","The expanded content exceeds the allowed limit."},
            {"El paquete es demasiado grande.","The package is too large."},
            {"Falta manifest.json (usa un ZIP extraído por la app).","manifest.json is missing (use a ZIP extracted by the app)."},
            {"El manifest no es de un paquete de personaje (kind/format).","The manifest is not a character package (kind/format)."},
            {"Casillero fuera de rango.","Character slot is out of range."},
            {"El manifest no lista archivos.","The manifest does not list any files."},
            {"Falta el archivo ","Missing file "},
            {" no pertenece al casillero "," does not belong to character slot "},
            {"Id repetido en el manifest: ","Duplicate ID in manifest: "},
            {" supera el búfer del juego ("," exceeds the game's buffer ("},
            {"ya existe un reemplazo de otro mod en ","a replacement from another mod already exists in "},
            {"Quítalo primero para no pisarlo.","Remove it first to avoid overwriting it."},
            {"Instalados ","Installed "},
            {" archivos del casillero "," files for slot "},
            {"El manifest no es un JSON válido.","The manifest is not valid JSON."},
            {"No se pudo instalar: ","Could not install: "},
            {"Quitados ","Removed "},
            {" archivos; el casillero "," files; slot "},
            {" vuelve al original."," is restored to its original files."},
            {"No se pudo quitar: ","Could not remove: "},
            {"demasiado corto","too short"},
            {"tabla de bloques inválida","invalid block table"},
            {"offsets fuera de orden o fuera del archivo","offsets are out of order or outside the file"},
            {"el último offset no coincide con el tamaño","the last offset does not match the file size"},
            {"vacío","empty"},
            {"el modelo no tiene tercer bloque","the model has no third block"},
            {"el tercer bloque no es un modelo (pmdl)","the third block is not a model (pmdl)"},
            {"Un archivo del paquete es demasiado grande.","A package file is too large."},
            {"No se pudo crear ","Could not create "},
            {"No se pudo preparar la referencia local.","Could not prepare the local baseline."},
            {"No se pudo guardar la biblioteca.","Could not save the library."},
            {"Archivo demasiado grande.","File is too large."},
            {"Descarga incompleta: ","Incomplete download: "},
            {"Descarga incompleta.","Incomplete download."},
            {"El manifiesto contiene una ruta no permitida.","The manifest contains a disallowed path."},
            {"Los archivos descargados no contienen mapas .unk.","The downloaded files do not contain any .unk maps."},
            {"Error al instalar el paquete de mapas.","Error installing the map pack."},
            {"No se pudo descargar ","Could not download "},
            {"El contenido del archivo es demasiado grande.","The file contents are too large."},
            {"No hay espacio libre para descomprimir los mapas.","There is not enough free space to extract the maps."},
            {"Un mapa del ZIP es demasiado grande: ","A map in the ZIP is too large: "},
            {"El M4A no contiene una pista de audio compatible.","The M4A does not contain a supported audio track."},
            {"No se pudo decodificar la pista de audio del M4A.","Could not decode the M4A audio track."},
            {"No se pudo publicar el archivo WAV importado.","Could not publish the imported WAV file."},
            {"No se pudo activar el archivo nuevo.","Could not activate the new file."},
            {"Ciclo de día y noche, clima dinámico, niebla de profundidad, iluminación solar direccional, partículas 3D y tormentas.","Day/night cycle, dynamic weather, depth fog, directional sunlight, 3D particles, and storms."},
            {"HUD de combate estilo Dragon Ball Z: Infinite World: marco de tres capas, retrato, vida con reserva, 10 barras de ki, indicadores de reserva y acople de equipo; con efecto de explosión del marco.","Dragon Ball Z: Infinite World-style battle HUD: three-layer frame, portrait, health with reserve, 10 ki bars, reserve indicators, and team link; with a frame burst effect."},
            {"HUD de combate estilo Dragon Ball Z: Infinite World dibujado sobre la imagen: marco, retrato, vida, ki y equipo.","Dragon Ball Z: Infinite World-style combat HUD drawn over the image: frame, portrait, health, ki, and team."},
            {"Anuncios de técnicas estilo Infinite World con panel, cinta y cápsulas gráficas.","Infinite World-style technique announcements with a panel, ribbon, and graphic capsules."},
            {"Cámara lateral 2D con encuadre compartido y división automática de pantalla.","2D side-view camera with shared framing and automatic split-screen."},
            {"Mapas adicionales (.unk) para el selector de escenarios del juego. Se descargan en dos archivos ZIP alojados en Hugging Face.","Additional maps (.unk) for the game's stage selector. They are downloaded in two ZIP files hosted on Hugging Face."},
            {"No se pudo reemplazar un archivo anterior.","Could not replace a previous file."},
            {"No se pudo publicar un archivo.","Could not publish a file."},
            {"Etiquetas de menús","Menu labels"},
            {"Interfaz del juego","Game interface"},
            {"Textos del port","Port text"},
            {"El archivo es demasiado grande.","The file is too large."},
            {"schema_version debe ser 1.","schema_version must be 1."},
            {"El código de idioma (locale) debe ser como es, fr o pt-BR.","The language code (locale) must look like es, fr, or pt-BR."},
            {"El inglés original no se puede reemplazar.","The original English catalog cannot be replaced."},
            {"Falta el nombre del idioma (name).","The language name (name) is missing."},
            {"No contiene textos (labels).","It contains no text entries (labels)."},
            {"No se pudo crear la carpeta de idiomas.","Could not create the language folder."},
            {"No es un JSON válido.","This is not valid JSON."},
            {"No se pudo leer: ","Could not read: "},
            {"No se pudo crear la carpeta de registro.","Could not create the log folder."},
            {"No se pudo reemplazar la ISO anterior.","Could not replace the previous ISO."},
            {"El manifest no contiene el archivo: ","The manifest does not contain the file: "},
            {"El archivo no pertenece al casillero ","The file does not belong to slot "},
            {"Ya existe un reemplazo de otro mod para este archivo. Quítalo primero para no pisarlo: ","Another mod already replaces this file. Remove it first to avoid overwriting it: "},
            {"El archivo ","The file "},
            {" tiene el id 0x"," has ID 0x"},
            {" que no pertenece al casillero "," which does not belong to slot "},
            {"Id repetido en el manifest: 0x","Duplicate ID in manifest: 0x"},
            {"El archivo supera el búfer del juego (","The file exceeds the game's buffer ("},
            {"Error de formato en el archivo: ","File format error: "},
            {"Ya existe un reemplazo de otro mod en ","Another mod already has a replacement in "},
            {" para el archivo "," for file "},
            {". Quítalo primero para no pisarlo.",". Remove it first to avoid overwriting it."},
            {"Historial","History"},
            {"Manifiesto detectado: ","Manifest detected: "},
            {"Contenido descargable del repositorio TenkaichiDuo-Content.","Downloadable content from the TenkaichiDuo-Content repository."},
            {"Manifiesto detectado: maps.txt","Manifest detected: maps.txt"},
            {"Consultando versiones disponibles...","Checking available versions..."},
            {"Personaje base: ","Base character: "},
            {"ID: ","ID: "},
            {"Versión: ","Version: "},
            {"ID runtime: ","Runtime ID: "},
            {"Recursos declarados: ","Declared assets: "},
            {"Recursos revalidados: ","Revalidated assets: "},
            {"no disponible","not available"},
            {" (y ocuparán otro tanto descomprimidos). Usa una red Wi-Fi si no quieres gastar datos móviles. ¿Continuar?"," (and will take roughly the same amount when extracted). Use Wi-Fi if you want to avoid mobile data charges. Continue?"},
            {". Los mapas (.unk) se guardan en el almacenamiento privado de la app y aparecen en el selector de escenarios del juego. Si la conexión se corta, la descarga se reanuda sola.",". Maps (.unk) are stored in the app's private storage and appear in the game's stage selector. If the connection drops, the download resumes automatically."},
            {" eliminado."," removed."},
            {"Contenido eliminado.","Content removed."},
            {"Error de lectura.","Read error."},
            {"error de lectura","read error"},
            {"No se pudo leer ","Could not read "},
            {"El archivo no parece un ELF MIPS de 32 bits little-endian. El archivo se rechazó.","The file does not appear to be a 32-bit little-endian MIPS ELF. It was rejected."},
            {"No se pudo crear una carpeta del paquete.","Could not create a package folder."},
            {"el búfer del juego","the game buffer"},
            {" bytes)."," bytes)."},
            {" ya existe un reemplazo de otro mod en "," already has another mod's replacement at "},
            {", alpha sin verificar en dispositivo).",", alpha not verified on device)."},
            {" instalado en el almacenamiento privado. Alpha: audio y arranque completo sin verificar."," installed in private storage. Alpha: audio and full boot are unverified."},
            {" instalado correctamente."," installed successfully."},
            {"=== INFORMACION DEL DISPOSITIVO ===","=== DEVICE INFORMATION ==="},
            {"Fabricante: ","Manufacturer: "},
            {"Modelo: ","Model: "},
            {"Dispositivo: ","Device: "},
            {"CPU / ABI: ","CPU / ABI: "},
            {"GPU: No disponible desde el contexto actual","GPU: Not available from the current context"},
            {"RAM total: ","Total RAM: "},
            {"RAM disponible: ","Available RAM: "},
            {"Android: ","Android: "},
            {"=== INFORMACION DE DRAGONLR ===","=== DRAGONLR INFORMATION ==="},
            {"Paquete: ","Package: "},
            {"=== ESTADO DEL DISPOSITIVO ===","=== DEVICE STATUS ==="},
            {"Memoria PSS de la app: ","App PSS memory: "},
            {"Heap usado por Java: ","Java heap used: "},
            {"No disponible","Not available"},
            {"Estado del motor: alpha, sin verificar en dispositivo.","Engine status: alpha, not verified on a device."},
            {"DESCARGAR","DOWNLOAD"},
            {"Crear referencia local","Create local baseline"},
            {"Tenkaichi Tag Team [Beta] · DESACTIVADO","Tenkaichi Tag Team [Beta] · DISABLED"},
            {"No se pudo acceder al almacenamiento de la aplicación.","Could not access app storage."},
            {"El nombre del archivo ISO no es válido.","The ISO filename is invalid."},
            {"Ya hay una extracción ISO en ejecución.","An ISO extraction is already running."},
            {"No se pudo iniciar el proceso nativo de extracción.","Could not start the native extraction process."},
            {"No se pudo confirmar la finalización del proceso nativo.","Could not confirm completion of the native extraction process."},
            {"No se pudo preparar la importación de la carpeta.","Could not prepare folder import."},
            {"La carpeta no contiene archivos compatibles para esta sección.","The folder contains no files compatible with this section."},
            {"La carpeta contiene un nombre de recurso no válido.","The folder contains an invalid resource name."},
            {"La carpeta supera el límite de seguridad de importación.","The folder exceeds the import safety limit."},
            {"No se pudo preparar la actualización de maps.txt.","Could not prepare the maps.txt update."},
            {"El .pak supera el límite de 4096 elementos.","The .pak exceeds the 4096-entry limit."},
            {"El .pak contiene una ruta vacía o no válida.","The .pak contains an empty or invalid path."},
            {"El .pak supera los límites de extracción (128 MB por archivo / 512 MB total).","The .pak exceeds extraction limits (128 MB per file / 512 MB total)."},
            {"Este .pak no es un contenedor ZIP compatible. Su formato requiere un extractor específico.","This .pak is not a supported ZIP container. Its format requires a dedicated extractor."},
            {"El .pak contiene más de un paquete de personaje.","The .pak contains more than one character package."},
            {"El .pak no contiene character.json en la raíz ni en una única carpeta raíz.","The .pak does not contain character.json at the root or in a single root folder."},
            {"No se pudo instalar el paquete extraído.","Could not install the extracted package."},
            {"No se pudo acceder al búfer del decodificador.","Could not access the decoder buffer."},
            {"El M4A usa una salida PCM no compatible (se requiere PCM16 mono o estéreo).","The M4A uses an unsupported PCM output (PCM16 mono or stereo is required)."},
            {"El decodificador M4A no entregó un formato PCM válido.","The M4A decoder did not provide a valid PCM format."},
            {"El M4A convertido supera el límite del formato WAV.","The converted M4A exceeds the WAV format limit."},
            {"No se pudo reemplazar la extracción anterior.","Could not replace the previous extraction."},
            {"No se pudo verificar el almacenamiento de la importación.","Could not verify import storage."},
            {"Un archivo supera el límite de importación de 1 GiB.","A file exceeds the 1 GiB import limit."},
            {"La importación supera el límite total de 2 GiB.","The import exceeds the 2 GiB total limit."},
            {"No hay espacio libre suficiente para continuar la importación (se reservan 128 MiB).","There is not enough free space to continue the import (128 MiB is reserved)."},
            {"Nombre de archivo no válido.","Invalid filename."},
            {"Nombre de carpeta temporal no válido.","Invalid temporary folder name."},
            {"No se pudo reservar un nombre temporal único.","Could not reserve a unique temporary name."},
            {"Flujo de entrada no válido.","Invalid input stream."},
            {"Destino no válido.","Invalid destination."},
            {"Búfer de copia no válido.","Invalid copy buffer."},
            {"No se pudo acceder al almacenamiento de la app.","Could not access app storage."},
            {"Error al leer la carpeta.","Error reading the folder."},
            {"La instalación de la ISO falló.","ISO installation failed."},
            {"Listo: ","Done: "},
            {"Nombre de instalación no válido.","Invalid installation name."},
            {"No quedan nombres de instalación disponibles.","No installation names are available."},
            {"La ruta de instalación no pertenece a gamedata.","The installation path is not inside gamedata."},
            {"El nombre de la instalación no es válido.","The installation name is invalid."},
            {"No se pudo leer el contenido de la instalación.","Could not read the installation contents."},
            {"NO","NO"},
            {"Modelos","Models"},
            {"Músicas","Music"},
            {"Estado de los archivos","File status"},
            {"Borrar registros de TTT","Clear TTT logs"},
            {"Listo para iniciar (motor ","Ready to start (engine "},
            {"Falta: ","Missing: "},
            {"motor","engine"},
            {"Registro ","Log "},
            {"Continuar","Continue"},
            {"La ISO queda guardada para el motor (Tag Team > Iniciar).","The ISO is saved for the engine (Tag Team > Start)."},
            {"Archivo guardado. El motor es alpha: el arranque aún no está verificado en dispositivo.","File saved. The engine is alpha; boot has not yet been verified on a device."},
            {"Motor TTTRecomp ","TTTRecomp engine "},
            {"El runtime TTTRecomp no está instalado. Puedes comprobar GitHub Releases para descargarlo cuando se publique el paquete Android ARM64.","The TTTRecomp runtime is not installed. Check GitHub Releases for the Android ARM64 package when it is published."},
            {" desde la carpeta."," from folder."},
            {" La importación se detuvo: "," Import stopped: "},
            {"Error al importar: ","Import error: "},
            {"QUITAR · ","REMOVE · "},
            {"PERSONAJE ","CHARACTER "},
            {"Los archivos instalados de este casillero se borran y el juego vuelve a leer los originales.","The installed files for this slot will be removed and the game will use the original files again."},
            {"No se pudo abrir el destino.","Could not open the destination."},
            {"error desconocido","unknown error"},
            {"el perfil \"","profile \""},
            {"el archivo importado","the imported file"},
            {"INSTALADA · ","INSTALLED · "},
            {"INSTALAR · ","INSTALL · "},
            {"Comprobando ","Checking "},
            {"Instalando ","Installing "},
            {"instalación local","local installation"},
            {" (actual)"," (current)"},
            {"La lista de versiones es demasiado grande.","The version list is too large."},
            {"Los mapas (.unk) se guardan en el almacenamiento privado de la app y aparecen en el selector de escenarios del juego. Si la conexión se corta, la descarga se reanuda sola.","Maps (.unk) are stored in the app's private storage and appear in the game's stage selector. If the connection drops, the download resumes automatically."},
            {"mapas","maps"},
            {"Cámara 2D","2D Camera"},
            {"Anuncios Infinite World","Infinite World Announcements"},
            {" · INSTALADO"," · INSTALLED"},
            {"MODS LUA","LUA MODS"},
            {"TEXTURAS","TEXTURES"},
            {"MODELOS","MODELS"},
            {"VOCES","VOICES"},
            {"ESCENARIOS","STAGES"},
            {"MÚSICAS","MUSIC"},
            {"EXTRAS","EXTRAS"},
            {"MAPAS · ","MAPS · "},
            {"  ·  INSTALADO","  ·  INSTALLED"},
            {"Descarga: ","Download: "},
            {"tamaño desconocido","unknown size"},
            {"unos ","about "},
            {" archivo"," file"},
            {" archivos"," files"},
            {"mapas instalados.","maps installed."},
            {"No hay espacio libre suficiente: hacen falta unos ","Not enough free space: about "},
            {" MB entre la caché y los escenarios."," MB are needed between the cache and stages."},
            {"No se pudo acceder a la carpeta de escenarios.","Could not access the stages folder."},
            {"No se pudo preparar la caché de descarga.","Could not prepare the download cache."},
            {"No se pudo crear la carpeta temporal en escenarios.","Could not create the temporary folder in stages."},
            {"La huella SHA-256 de ","The SHA-256 hash of "},
            {" no coincide. Se borró la descarga; inténtalo de nuevo."," does not match. The download was deleted; try again."},
            {"El archivo supera el tamaño permitido.","The file exceeds the allowed size."},
            {"Un mapa del ZIP supera el tamaño permitido.","A map in the ZIP exceeds the allowed size."},
            {"El catálogo es demasiado grande.","The catalog is too large."},
            {"El servidor respondió HTTP ","The server returned HTTP "},
            {" mapas"," maps"},
            {"instalado","installed"},
            {"Se borran el EBOOT, la ISO y los datos que el motor haya creado en tu almacenamiento privado de TTT (incluidas partidas guardadas). Esto no se puede deshacer.","The EBOOT, ISO, and data created by the engine in your private TTT storage (including saved games) will be deleted. This cannot be undone."},
            {"Ruta:","Path:"},
            {"Ruta compartida:","Shared path:"},
            {"Salida:","Output:"},
            {" archivo(s) importado(s)"," file(s) imported"},
            {"No se pudo eliminar: ","Could not delete: "},
            {"No se pudo eliminar la ISO: ","Could not delete ISO: "},
            {"\"?","\"?"},
            {". Algunos cambios se aplican al iniciar el juego de nuevo.",". Some changes take effect after restarting the game."},
            {"Estado: motor alpha, sin verificar en dispositivo.","Status: alpha engine, not verified on a device."},
            {" instalado y verificado."," installed and verified."},
            {"Error al descargar ","Error downloading "},
            {" desactivado."," disabled."},
            {" activado para el próximo inicio."," enabled for the next launch."},
            {"OCULTAR RECURSOS  ▴","HIDE RESOURCES  ▴"},
            {"VER RECURSOS (","VIEW RESOURCES ("},
            {"bytes","bytes"},
            {"SHA-256 no disponible","SHA-256 unavailable"},
            {"Huellas calculadas. Compáralas con una referencia confiable para detectar cambios.","Hashes calculated. Compare them with a trusted baseline to detect changes."},
            {"Sin diferencias respecto a la referencia local guardada.","No differences from the saved local baseline."},
            {" recurso(s) difieren de la referencia local. Revisa el paquete antes de aceptarlo."," resource(s) differ from the local baseline. Review the package before accepting it."},
            {"SELECCIONADA","SELECTED"},
            {"Completa (original)","Full (original)"},
            {"Mínima (recomendada)","Minimum (recommended)"},
            {"A la mitad","Half"},
            {"Clásico","Classic"},
            {"PS2","PS2"},
            {"Aura Ki","Ki Aura"},
            {"Híbrido","Hybrid"},
            {"Gold Shock","Gold Shock"},
            {"ISO de juego: no seleccionada","Game ISO: not selected"},
            {"EBOOT original: no seleccionado","Original EBOOT: not selected"},
            {"ELF MIPS descifrado: no seleccionado","Decrypted MIPS ELF: not selected"},
            {"bytes importados","bytes imported"},
            {"No se pudo confirmar la finalización del proceso nativo de extracción.","Could not confirm completion of the native extraction process."},
            {"No se pudo crear la biblioteca.","Could not create the library."},
            {"No hay espacio libre suficiente para copiar la ISO (","There is not enough free space to copy the ISO ("},
            {"No se pudo reservar un nombre temporal para la ISO.","Could not reserve a temporary name for the ISO."},
            {"No se pudo abrir el archivo.","Could not open the file."},
            {"No se pudo finalizar la copia de la ISO.","Could not finish copying the ISO."},
            {"Copia ISO abandonada eliminada: ","Abandoned ISO copy deleted: "},
            {"Android no pudo acceder al almacenamiento de la aplicación.","Android could not access app storage."},
            {"No se pudo preparar la carpeta de mods.","Could not prepare the mods folder."},
            {"No se pudo recuperar la instalación anterior.","Could not restore the previous installation."},
            {"No se pudo crear la carpeta temporal.","Could not create the temporary folder."},
            {"El manifiesto contiene una cantidad de archivos no válida.","The manifest contains an invalid number of files."},
            {"Tamaño de archivo no permitido.","File size is not allowed."},
            {"El paquete supera el límite de descarga.","The package exceeds the download limit."},
            {"El manifiesto contiene una huella inválida.","The manifest contains an invalid hash."},
            {"No se pudo crear la carpeta de ","Could not create the folder for "},
            {"El archivo descargado supera el tamaño anunciado: ","The downloaded file exceeds its announced size: "},
            {"La verificación SHA-1 falló: ","SHA-1 verification failed: "},
            {"No se pudo conservar el estado desactivado del módulo.","Could not preserve the module's disabled state."},
            {"No se pudo respaldar la versión anterior.","Could not back up the previous version."},
            {"No se pudo activar la nueva versión descargada.","Could not activate the newly downloaded version."},
            {"Error al descargar el paquete.","Error downloading the package."},
            {"Nombre de paquete no válido.","Invalid package name."},
            {"El manifiesto es demasiado grande.","The manifest is too large."},
            {"El manifiesto contiene una ruta no válida.","The manifest contains an invalid path."},
            {"La ruta descargada sale de su carpeta temporal.","The downloaded path is outside its temporary folder."},
            {"No se pudo crear la carpeta de salida.","Could not create the output folder."},
            {"No se pudo guardar el ZIP.","Could not save the ZIP file."},
            {"No se pudo reservar la carpeta temporal.","Could not reserve the temporary folder."},
            {"La carpeta de destino no existe.","The destination folder does not exist."},
            {"El archivo de destino ya existe.","The destination file already exists."},
            {"No se pudo publicar el archivo importado.","Could not publish the imported file."},
            {"No se pudo abrir ","Could not open "},
            {"El .pak contiene una ruta absoluta.","The .pak contains an absolute path."},
            {"El .pak intenta salir de su carpeta.","The .pak attempts to escape its folder."},
            {"El .pak contiene rutas duplicadas.","The .pak contains duplicate paths."},
            {"Ruta insegura dentro del .pak.","Unsafe path inside the .pak."},
            {"No se pudo crear una carpeta del .pak.","Could not create a folder inside the .pak."},
            {"No se pudo crear la carpeta de un recurso.","Could not create a resource folder."},
            {"El .pak intenta sobrescribir un recurso existente.","The .pak attempts to overwrite an existing resource."},
            {"La carpeta no contiene archivos .unk.","The folder contains no .unk files."},
            {"No se pudieron preparar los escenarios.","Could not prepare the stages."},
            {"No se pudo instalar ","Could not install "},
            {"No se pudo instalar la carpeta del mod.","Could not install the mod folder."},
            {"No se pudo leer el contenido de la carpeta.","Could not read the folder contents."},
            {"No se pudo leer maps.txt.","Could not read maps.txt."},
            {"No se pudo actualizar maps.txt.","Could not update maps.txt."},
            {"No se pudo reemplazar ","Could not replace "},
            {"No se pudo reservar ","Could not reserve "},
            {"No se pudo finalizar ","Could not finish "},
            {"La carpeta contiene ","The folder contains "},
            {"La carpeta supera ","The folder exceeds "},
            {"El .pak contiene ","The .pak contains "},
            {"El .pak supera ","The .pak exceeds "},
            {"El .pak no contiene ","The .pak does not contain "},
            {"El archivo no es ","The file is not "},
            {"El nombre ","The name "},
            {"Nombre ","Name "},
            {"No se pudo decodificar el PNG del overlay del vídeo.","Could not decode the video overlay PNG."},
            {"No se pudo cargar el overlay del vídeo del Launcher: ","Could not load the Launcher video overlay: "},
            {"Error al reproducir el vídeo del Launcher: ","Error playing the Launcher video: "},
            {"No se pudo iniciar el vídeo del Launcher: ","Could not start the Launcher video: "},
            {"No se pudo decodificar el fondo de submenús.","Could not decode the submenu background."},
            {"No se pudo cargar el asset compartido de submenús: ","Could not load the shared submenu asset: "},
            {" Usa una red Wi-Fi si no quieres gastar datos móviles. ¿Continuar?"," Use Wi-Fi if you want to avoid mobile data charges. Continue?"},
            {"\nVersión: ","\nVersion: "},
            {" · ruta y tamaño revalidados"," · path and size revalidated"},
            {"Un recurso falta, cambió de tamaño o no pudo leerse.","A resource is missing, has changed size, or could not be read."},
            {"Se omitió una ruta de mod no válida: ","Skipped invalid mod path: "},
            {"Error preparando exportación: ","Error preparing export: "},
            {"Error aplicando configuración: ","Error applying settings: "},
            {"\nHeap máximo de Java: ","\nMaximum Java heap: "},
            {"\n\nFPS: sin telemetría conectada al renderizador nativo.","\n\nFPS: no telemetry connected to the native renderer."},
            {"\nVelocidad del juego: sin telemetría conectada al motor.","\nGame speed: no telemetry connected to the engine."},
            {"\n\nLos registros de sesión, errores y salida nativa están en Historial.","\n\nSession logs, errors, and native output are in History."},
            {"Opción seleccionada: ","Selected option: "},
            {"Audio del vídeo:","Video audio:"},
            {"Audio de la música:","Music audio:"},
            {"ISO original eliminada tras verificar la instalación: ","Original ISO deleted after verifying the installation: "},
            {"No se pudieron eliminar todos los archivos de la instalación.","Could not delete all installation files."},
            {"Error al eliminar una instalación de la biblioteca: ","Error removing a library installation: "},
            {"Iniciando juego desde la instalación: ","Starting game from installation: "},
            {"Inicio de diagnóstico de instalación ISO: ","ISO installation diagnostic started: "},
            {"Error exportando configuración: ","Error exporting settings: "},
            {"Error leyendo configuración: ","Error reading settings: "},
            {"\n\nArchivo guardado. El motor es alpha: el arranque aún no está verificado en dispositivo.","\n\nFile saved. The engine is alpha; boot has not yet been verified on a device."},
            {"El nombre de este Mod Lua no es compatible con la configuración del motor.","This Lua Mod name is not compatible with the engine configuration."},
            {"Ruta de mod no válida.","Invalid mod path."},
            {"La ruta del mod sale de su carpeta permitida.","The mod path is outside its permitted folder."},
            {"El archivo ya no existe.","The file no longer exists."},
            {"Ya existe un archivo con ese nombre en el destino.","A file with that name already exists at the destination."},
            {"No se pudo preparar la carpeta de destino.","Could not prepare the destination folder."},
            {"Android no pudo mover el archivo.","Android could not move the file."},
            {"No se pudo limpiar la configuración del Mod Lua: ","Could not clean the Lua Mod configuration: "},
            {"No se pudo leer el estado del Mod Lua: ","Could not read the Lua Mod state: "},
            {"Importando carpeta de ","Importing folder from "},
            {"No se pudo iniciar la importación. Inténtalo de nuevo.","Could not start the import. Try again."},
            {"Error al importar mods (sección ","Error importing mods (section "},
            {" archivo(s) importado(s)): "," imported file(s)): "},
            {"La importación se detuvo: ","Import stopped: "},
            {"Formato aceptado: archivos .lua. El motor carga los scripts Lua y aplica su estado al iniciar el juego. F1 > Mods conserva sus ajustes internos.","Accepted format: .lua files. The engine loads Lua scripts and applies their state when the game starts. F1 > Mods keeps its own settings."},
            {"Formatos aceptados: archivos de escenario .unk y manifiesto opcional maps.txt. El motor utiliza estos archivos para registrar los escenarios adicionales.","Accepted formats: .unk stage files and an optional maps.txt manifest. The engine uses these files to register additional stages."},
            {"No se pudo eliminar el paquete.","Could not remove the package."},
            {"No se pudo iniciar la música personalizada.","Could not start custom music."},
            {"No se pudo eliminar la ISO original redundante: ","Could not remove the redundant original ISO: "},
            {"No se pudo verificar la ruta de una ISO antigua: ","Could not verify the path of an older ISO: "},
            {"No se pudo iniciar el borrado de la ISO: ","Could not start ISO deletion: "},
            {"No se pudo eliminar la ISO temporal tras extraer: ","Could not delete the temporary ISO after extraction: "},
            {"No se pudo leer el archivo.","Could not read the file."},
            {"No se pudo eliminar todos los archivos de la instalación.","Could not delete all installation files."},
            {"Error al iniciar música del Launcher: ","Error starting Launcher music: "},
            {"Velocidad del juego: sin telemetría conectada al motor.","Game speed: no telemetry connected to the engine."},
            {"FPS: sin telemetría conectada al renderizador nativo.","FPS: no telemetry connected to the native renderer."},
            {"Heap máximo de Java: ","Maximum Java heap: "},
            {"Los registros de sesión, errores y salida nativa están en Historial.","Session logs, errors, and native output are in History."},
        };
        for (String[] entry : entries) map.put(entry[0], entry[1]);
        return map;
    }


    private TextView highlightedOption;
    private FrameLayout currentMenuRoot;
    private FrameLayout launcherContentHost;
    private FrameLayout displayedMenuRoot;
    private ImageView launcherDiscordButton;
    private Bitmap launcherDiscordBitmap;
    private boolean launcherVideoPrepared;
    private LinearLayout currentMenuColumn;
    private ImageView submenuArtworkView;
    private Typeface launcherTypeface;
    private MediaPlayer launcherMusicPlayer;
    private TextureView launcherVideoTexture;
    private MediaPlayer launcherVideoPlayer;
    private Surface launcherVideoSurface;
    // Bitmaps reutilizados durante toda la vida del Launcher para evitar decodificar assets al navegar.
    private Bitmap[] launcherArtworkBitmaps;
    private Bitmap launcherVideoOverlayBitmap;
    private Bitmap submenuArtworkBitmap;
    private final ImageView[] launcherLayerViews = new ImageView[4];
    private boolean transitioning;
    private int menuScreen = 0;
    private int activePanel = 0;
    private FrameLayout activeSidePanel;
    private boolean isoExtracting;
    private boolean tttEngineDownloadRunning;
    private static final java.util.concurrent.atomic.AtomicBoolean DRAGON_ENVIRONMENT_DOWNLOAD_ACTIVE =
            new java.util.concurrent.atomic.AtomicBoolean(false);
    private boolean dragonEnvironmentDownloadRunning;
    /** The Extras package whose page (panel 9) is open: a folder of DragonLR-Content mods/, its title and description. */
    private String contentFolder = DragonEnvironmentDownloader.DRAGON_ENVIRONMENT;
    private StagePackDownloader.Pack stagePack;
    private static final java.util.concurrent.atomic.AtomicBoolean STAGE_PACK_DOWNLOAD_ACTIVE = new java.util.concurrent.atomic.AtomicBoolean(false);
    private String contentTitle = "Dragon Environment";
    private String contentDescription = "";
    private LinearLayout extractionProgressView;
    private ProgressBar extractionProgressBar;
    private TextView extractionProgressLabel;
    private static final int REQUEST_IMPORT_ISO = 1401;
    private static final int REQUEST_SAVE_LOG = 1402;
    private static final int REQUEST_MOD_FILES = 1403;
    private static final int REQUEST_MOD_FOLDER = 1404;
    private static final int REQUEST_IMPORT_LAUNCHER_MUSIC = 1405;
    private static final int REQUEST_IMPORT_LAUNCHER_VIDEO = 1406;
    private static final int REQUEST_EXPORT_CONFIG = 1407;
    private static final int REQUEST_IMPORT_CONFIG = 1408;
    private String pendingConfigExport;
    private static final int REQUEST_IMPORT_LANGUAGE = 1409;
    private static final int REQUEST_EXPORT_LANGUAGE_TEMPLATE = 1410;
    private static final int REQUEST_TTT_EBOOT_ORIGINAL = 1412;
    private static final int REQUEST_TTT_EBOOT_DECRYPTED = 1413;
    private static final int REQUEST_TTT_GAME_ISO = 1414;
    private static final int REQUEST_INSTALL_CHARACTER = 1411;
    private File pendingTemplateSource;
    private static final String PREFS_LAUNCHER_VIDEO = "dragonlr_launcher_video";
    private static final String PREF_LAUNCHER_VIDEO_PATH = "video_path";
    private static final String PREFS_LAUNCHER_MUSIC = "dragonlr_launcher_music";
    private static final String PREF_LAUNCHER_MUSIC_PATH = "track_path";
    private static final String PREF_LAUNCHER_MUSIC_ENABLED = "audio_enabled";
    private static final String PREF_LAUNCHER_MUSIC_VOLUME = "volume";
    private static final String PREF_LAUNCHER_VIDEO_ENABLED = "audio_enabled";
    private static final String PREF_LAUNCHER_VIDEO_VOLUME = "volume";
    private static final String PREFS_LAUNCHER_LAYERS = "dragonlr_launcher_layers";
    private static final String[] LAUNCHER_LAYER_IDS = {"artwork_0", "artwork_1", "artwork_2", "overlay"};
    private static final String[] LAUNCHER_LAYER_NAMES = {"Fondo principal", "Marco superior", "Marco inferior", "Overlay"};
    private int pendingModSection = 0;
    private int characterCatalogRequestId;
    private String pendingLogText = "";
    private GameLibraryStore libraryStore;
    private InstallationManager installationManager;
    private GameLibraryCatalog libraryCatalog;
    private AndroidStoragePaths androidStoragePaths;
    private static final String EXTRA_INSTALL_FOLDER = "dragonlr.iso.install";

    private AndroidStoragePaths storagePaths() {
        if (androidStoragePaths == null) androidStoragePaths = new AndroidStoragePaths(this);
        return androidStoragePaths;
    }

    private void applyImmersiveMode() {
        Window window = getWindow();
        window.setFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN,
                WindowManager.LayoutParams.FLAG_FULLSCREEN);
        window.getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                | View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams params = window.getAttributes();
            params.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            window.setAttributes(params);
        }
    }

    private TextView createMenuOption(String label) {
        TextView option = new TextView(this);
        option.setTag(label);
        option.setText(launcherText(label));
        option.setTextColor(NORMAL_COLOR);
        option.setTextSize(17.5f);
        option.setTypeface(launcherTypeface);
        option.setLetterSpacing(0f);
        option.setIncludeFontPadding(false);
        option.setGravity(Gravity.CENTER);
        option.setPadding(dp(2), 0, dp(4), 0);
        option.setBackgroundColor(Color.TRANSPARENT);
        option.setMinHeight(0);
        option.setFocusable(true);
        option.setClickable(false);
        return option;
    }

    private Bitmap[] getLauncherArtworkBitmaps() {
        if (launcherArtworkBitmaps != null) return launcherArtworkBitmaps;
        String[] layers = {
                "launcher/264 sin título_20261208184647.png",
                "launcher/264 sin título_20261208184655.png",
                "launcher/264 sin título_20261208184659.png"
        };
        Bitmap[] decoded = new Bitmap[layers.length];
        for (int i = 0; i < layers.length; i++) {
            try (InputStream input = getAssets().open(layers[i])) {
                decoded[i] = BitmapFactory.decodeStream(input);
                if (decoded[i] == null) throw new java.io.IOException("No se pudo decodificar " + layers[i]);
            } catch (Exception error) {
                DiagnosticsManager.record("No se pudo cargar la capa del Launcher " + layers[i] + ": " + error.getMessage());
            }
        }
        launcherArtworkBitmaps = decoded;
        return decoded;
    }

    private SharedPreferences launcherLayerPrefs() {
        return getSharedPreferences(PREFS_LAUNCHER_LAYERS, MODE_PRIVATE);
    }

    private int launcherLayerOpacity(int index) {
        String videoPath = launcherVideoPrefs().getString(PREF_LAUNCHER_VIDEO_PATH, "");
        int defaultOpacity = index == 0 && !videoPath.isEmpty() && new File(videoPath).isFile() ? 50 : 100;
        return Math.max(0, Math.min(100,
                launcherLayerPrefs().getInt("opacity_" + LAUNCHER_LAYER_IDS[index], defaultOpacity)));
    }

    private boolean launcherLayerVisible(int index) {
        return launcherLayerPrefs().getBoolean("visible_" + LAUNCHER_LAYER_IDS[index], true);
    }

    private int launcherLayerOrder(int index) {
        // Orden predeterminado: overlay por encima del vídeo; marcos por encima del overlay.
        int defaultOrder = index == 3 ? 0 : index == 1 ? 1 : index == 2 ? 2 : index;
        return launcherLayerPrefs().getInt("order_" + LAUNCHER_LAYER_IDS[index], defaultOrder);
    }

    private void addLauncherArtwork(FrameLayout frame, boolean hasVideo) {
        Bitmap[] layers = getLauncherArtworkBitmaps();

        // El vídeo se mantiene al fondo; el artwork principal se dibuja encima
        // con 50% de opacidad por defecto cuando hay un vídeo configurado.
        // Retirar la instancia anterior evita acumular fondos al navegar entre menús.
        if (launcherLayerViews[0] != null && launcherLayerViews[0].getParent() instanceof ViewGroup) {
            ((ViewGroup) launcherLayerViews[0].getParent()).removeView(launcherLayerViews[0]);
            launcherLayerViews[0] = null;
        }
        if (layers.length > 0 && layers[0] != null && launcherContentHost != null) {
            ImageView background = new ImageView(this);
            background.setImageBitmap(layers[0]);
            background.setScaleType(ImageView.ScaleType.FIT_XY);
            background.setAlpha(launcherLayerOpacity(0) / 100f);
            background.setVisibility(launcherLayerVisible(0) ? View.VISIBLE : View.GONE);
            launcherLayerViews[0] = background;
            // Sin índice 0: se inserta después de la TextureView y queda encima del vídeo.
            launcherContentHost.addView(background, new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }

        // Overlay y marcos quedan por encima del fondo translúcido y del vídeo.
        View[] views = new View[4];
        for (int i = 1; i < layers.length && i < 3; i++) {
            if (layers[i] == null) continue;
            ImageView image = new ImageView(this);
            image.setImageBitmap(layers[i]);
            image.setScaleType(ImageView.ScaleType.FIT_XY);
            image.setAlpha(launcherLayerOpacity(i) / 100f);
            image.setVisibility(launcherLayerVisible(i) ? View.VISIBLE : View.GONE);
            views[i] = image;
            launcherLayerViews[i] = image;
        }
        Bitmap overlayBitmap = getLauncherVideoOverlayBitmap();
        if (overlayBitmap != null) {
            ImageView overlay = new ImageView(this);
            overlay.setImageBitmap(overlayBitmap);
            overlay.setScaleType(ImageView.ScaleType.FIT_XY);
            overlay.setAlpha(launcherLayerOpacity(3) / 100f);
            overlay.setVisibility(launcherLayerVisible(3) && hasVideo ? View.VISIBLE : View.GONE);
            views[3] = overlay;
            launcherLayerViews[3] = overlay;
        }
        Integer[] order = {1, 2, 3};
        java.util.Arrays.sort(order, (x, y) -> Integer.compare(launcherLayerOrder(x), launcherLayerOrder(y)));
        for (int index : order) {
            if (views[index] != null) frame.addView(views[index], new FrameLayout.LayoutParams(
                    FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        }
    }

    private void addLauncherVideoBackground(FrameLayout frame) {
        String path = launcherVideoPrefs().getString(PREF_LAUNCHER_VIDEO_PATH, "");
        if (path.isEmpty() || !new File(path).isFile() || launcherContentHost == null
                || launcherVideoTexture != null) return;

        // Una sola TextureView vive en el contenedor permanente de la Activity.
        // Los cambios de menú solo reemplazan la capa de interfaz situada encima.
        TextureView video = new TextureView(this);
        video.setOpaque(false);
        video.setAlpha(1.0f);
        launcherVideoTexture = video;
        video.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
            @Override public void onSurfaceTextureAvailable(SurfaceTexture surface, int width, int height) {
                if (launcherVideoTexture != video) return;
                if (launcherVideoPlayer == null) startLauncherVideoPlayback(surface);
            }
            @Override public void onSurfaceTextureSizeChanged(SurfaceTexture surface, int width, int height) { }
            @Override public boolean onSurfaceTextureDestroyed(SurfaceTexture surface) {
                if (launcherVideoTexture == video) launcherVideoTexture = null;
                return true;
            }
            @Override public void onSurfaceTextureUpdated(SurfaceTexture surface) { }
        });
        launcherContentHost.addView(video, 0, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        if (video.isAvailable()) startLauncherVideoPlayback(video.getSurfaceTexture());
    }

    private Bitmap getLauncherVideoOverlayBitmap() {
        if (launcherVideoOverlayBitmap != null) return launcherVideoOverlayBitmap;
        try (InputStream input = getAssets().open("launcher/264 sin título_20261221083005.png")) {
            Bitmap bitmap = BitmapFactory.decodeStream(input);
            if (bitmap == null) throw new java.io.IOException("No se pudo decodificar el PNG del overlay del vídeo.");
            launcherVideoOverlayBitmap = bitmap;
            return launcherVideoOverlayBitmap;
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo cargar el overlay del vídeo del Launcher: " + error.getMessage());
            return null;
        }
    }

    private void addLauncherVideoOverlay(FrameLayout frame) {
        Bitmap bitmap = getLauncherVideoOverlayBitmap();
        if (bitmap == null) return;
        ImageView overlay = new ImageView(this);
        overlay.setImageBitmap(bitmap);
        overlay.setScaleType(ImageView.ScaleType.FIT_XY);
        overlay.setAlpha(1.0f);
        frame.addView(overlay, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
    }

    private void startLauncherVideoPlayback(SurfaceTexture texture) {
        if (texture == null || launcherVideoPlayer != null) return;
        String path = launcherVideoPrefs().getString(PREF_LAUNCHER_VIDEO_PATH, ""); if (path.isEmpty() || !new File(path).isFile()) return;
        try {
            MediaPlayer player = new MediaPlayer(); launcherVideoPlayer = player; launcherVideoSurface = new Surface(texture);
            player.setSurface(launcherVideoSurface); player.setDataSource(path); player.setLooping(true);
            boolean audioEnabled = launcherVideoPrefs().getBoolean(PREF_LAUNCHER_VIDEO_ENABLED, false);
            float audioVolume = launcherVideoPrefs().getInt(PREF_LAUNCHER_VIDEO_VOLUME, 50) / 100f;
            player.setVolume(audioEnabled ? audioVolume : 0f, audioEnabled ? audioVolume : 0f);
            player.setOnPreparedListener(prepared -> { if (launcherVideoPlayer == prepared) { launcherVideoPrepared = true; prepared.start(); } });
            player.setOnErrorListener((mp, what, extra) -> { DiagnosticsManager.record("Error al reproducir el vídeo del Launcher: " + what + "/" + extra); releaseLauncherVideoPlayback(); return true; });
            player.prepareAsync();
        } catch (Exception error) { releaseLauncherVideoPlayback(); DiagnosticsManager.record("No se pudo iniciar el vídeo del Launcher: " + error.getMessage()); }
    }

    private void releaseLauncherVideoPlayback() {
        if (launcherVideoPlayer != null) { try { launcherVideoPlayer.stop(); } catch (Exception ignored) { } try { launcherVideoPlayer.reset(); } catch (Exception ignored) { } try { launcherVideoPlayer.release(); } catch (Exception ignored) { } launcherVideoPlayer = null; }
        launcherVideoPrepared = false;
        if (launcherVideoSurface != null) { try { launcherVideoSurface.release(); } catch (Exception ignored) { } launcherVideoSurface = null; }
    }

    private Bitmap getSubmenuArtworkBitmap() {
        if (submenuArtworkBitmap != null) return submenuArtworkBitmap;
        try (InputStream input = getAssets().open("launcher/252 sin título_20261220175845.png")) {
            submenuArtworkBitmap = BitmapFactory.decodeStream(input);
            if (submenuArtworkBitmap == null) throw new java.io.IOException("No se pudo decodificar el fondo de submenús.");
            return submenuArtworkBitmap;
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo cargar el asset compartido de submenús: " + error.getMessage());
            return null;
        }
    }

    private void addSubmenuArtwork(FrameLayout frame) {
        Bitmap bitmap = getSubmenuArtworkBitmap();
        if (bitmap == null) return;
        ImageView image = new ImageView(this);
        image.setImageBitmap(bitmap);
        image.setScaleType(ImageView.ScaleType.FIT_XY);
        submenuArtworkView = image;
        frame.addView(image, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
    }

    private FrameLayout createMenuRoot(boolean showBack) {
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(Color.TRANSPARENT);

        String videoPath = launcherVideoPrefs().getString(PREF_LAUNCHER_VIDEO_PATH, "");
        boolean hasVideo = !videoPath.isEmpty() && new File(videoPath).isFile();

        // Mantener el vídeo y el arte en un grupo de fondo independiente.
        // Los controles se agregan directamente a "frame", fuera de cualquier
        // vista translúcida, para que nunca hereden la opacidad del artwork.
        FrameLayout backgroundLayer = new FrameLayout(this);
        // El fondo negro queda en el host, detrás del artwork principal.
        backgroundLayer.setBackgroundColor(Color.TRANSPARENT);
        addLauncherVideoBackground(backgroundLayer);
        addLauncherArtwork(backgroundLayer, hasVideo);
        if (showBack) {
            addSubmenuArtwork(backgroundLayer);
            if (submenuArtworkView != null) submenuArtworkView.setVisibility(View.GONE);
        }
        // El grupo de fondo contiene únicamente el vídeo y el artwork.
        frame.addView(backgroundLayer, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        // El overlay es una capa hermana e independiente del fondo y del menú.
        // Queda por encima del vídeo/artwork y debajo de todos los controles.

        int screenWidth = getResources().getDisplayMetrics().widthPixels;
        int screenHeight = getResources().getDisplayMetrics().heightPixels;
        // The blue frame always hosts the normal navigation choices.
        // The green frame is reserved for the selected category's detail/settings panel.
        int left = Math.round(screenWidth * 0.025f);
        int top = Math.round(screenHeight * 0.540f);
        int width = Math.round(screenWidth * 0.325f);
        int height = Math.round(screenHeight * 0.405f);

        ScrollView menuScroll = new ScrollView(this);
        menuScroll.setFillViewport(true);
        menuScroll.setClipToPadding(false);
        menuScroll.setVerticalScrollBarEnabled(false);
        menuScroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        menuScroll.setDescendantFocusability(ViewGroup.FOCUS_AFTER_DESCENDANTS);
        FrameLayout.LayoutParams scrollParams = new FrameLayout.LayoutParams(width, height,
                Gravity.TOP | Gravity.START);
        scrollParams.leftMargin = left;
        scrollParams.topMargin = top;
        frame.addView(menuScroll, scrollParams);

        LinearLayout column = new LinearLayout(this);
        column.setOrientation(LinearLayout.VERTICAL);
        column.setGravity(Gravity.CENTER_VERTICAL);
        column.setPadding(dp(10), dp(4), dp(10), dp(4));
        menuScroll.addView(column, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.MATCH_PARENT));
        currentMenuColumn = column;

        if (showBack) {
            TextView back = new TextView(this);
            back.setText(launcherText("‹  VOLVER"));
            back.setTextColor(Color.WHITE);
            back.setTextSize(9);
            back.setTypeface(launcherTypeface);
            back.setLetterSpacing(0.025f);
            back.setGravity(Gravity.CENTER_VERTICAL);
            back.setPadding(dp(4), 0, dp(4), 0);
            back.setBackgroundColor(Color.TRANSPARENT);
            back.setClickable(true);
            back.setFocusable(true);
            back.setOnClickListener(v -> navigateBack());
            FrameLayout.LayoutParams backParams = new FrameLayout.LayoutParams(
                    Math.round(screenWidth * 0.08f), dp(18), Gravity.TOP | Gravity.START);
            backParams.leftMargin = left + dp(8);
            backParams.topMargin = top + dp(2);
            frame.addView(back, backParams);
        }
        return frame;
    }

    private void addMenuOption(LinearLayout column, String label, boolean enabled) {
        TextView option = createMenuOption(label);
        option.setEnabled(enabled);
        option.setFocusable(enabled);
        if (!enabled) option.setTextColor(DISABLED_COLOR);

        // Mantener la distribución vertical, pero limitar la zona táctil al texto.
        LinearLayout item = new LinearLayout(this);
        item.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams itemParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f);
        if (column.getChildCount() > 0) itemParams.topMargin = dp(1);
        column.addView(item, itemParams);
        item.addView(option, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT));
        option.setOnClickListener(v -> {
            if (!transitioning) {
                clearHighlight();
                onOptionSelected(option);
            }
        });
        option.setOnTouchListener((view, event) -> {
            if (transitioning) return false;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    highlightOption(option, false);
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    if (highlightedOption == option) clearHighlight();
                    break;
            }
            // Preserve normal click handling and menu navigation.
            return false;
        });
        option.setOnHoverListener((view, event) -> {
            if (transitioning) return false;
            if (event.getActionMasked() == MotionEvent.ACTION_HOVER_ENTER
                    || event.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE) {
                highlightOption(option, false);
            } else if (event.getActionMasked() == MotionEvent.ACTION_HOVER_EXIT
                    && highlightedOption == option) {
                clearHighlight();
            }
            return false;
        });
    }

    private void ensureLauncherDiscordButton() {
        if (launcherContentHost == null) return;
        if (launcherDiscordButton == null) {
            try (InputStream input = getAssets().open("launcher/social/Discord.png")) {
                launcherDiscordBitmap = BitmapFactory.decodeStream(input);
                if (launcherDiscordBitmap == null) {
                    throw new java.io.IOException("No se pudo decodificar launcher/social/Discord.png");
                }
            } catch (Exception error) {
                // La imagen puede añadirse después; no mostrar un botón vacío.
                return;
            }

            launcherDiscordButton = new ImageView(this);
            launcherDiscordButton.setImageBitmap(launcherDiscordBitmap);
            // El contenedor y la zona táctil son cuadrados aunque el PNG original no lo sea.
            int buttonSize = dp(38);
            launcherDiscordButton.setScaleType(ImageView.ScaleType.FIT_CENTER);
            launcherDiscordButton.setContentDescription("Abrir servidor de Discord de TenkaichiDuo");
            launcherDiscordButton.setFocusable(true);
            launcherDiscordButton.setClickable(true);
            launcherDiscordButton.setOnClickListener(v -> {
                try {
                    Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse("https://discord.gg/nAzKMSVv9G"));
                    startActivity(intent);
                } catch (Exception error) {
                    Toast.makeText(this, launcherText("No se pudo abrir el enlace de Discord."), Toast.LENGTH_SHORT).show();
                }
            });
            launcherDiscordButton.setElevation(dp(24));
            FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                    buttonSize, buttonSize, Gravity.BOTTOM | Gravity.END);
            params.rightMargin = dp(10);
            params.bottomMargin = dp(10);
            launcherContentHost.addView(launcherDiscordButton, params);
        }
        launcherDiscordButton.bringToFront();
    }

    private void displayMenuRoot(FrameLayout root) {
        if (launcherContentHost == null) {
            launcherContentHost = new FrameLayout(this);
            launcherContentHost.setBackgroundColor(Color.BLACK);
            setContentView(launcherContentHost);
        }
        if (displayedMenuRoot != null && displayedMenuRoot.getParent() == launcherContentHost) {
            launcherContentHost.removeView(displayedMenuRoot);
        }
        displayedMenuRoot = root;
        currentMenuRoot = root;
        launcherContentHost.addView(root, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
        // Reponerlo encima del nuevo menú tras cada navegación.
        ensureLauncherDiscordButton();
    }

    private void showMainMenu() {
        FrameLayout root = createMenuRoot(false);
        addMenuOption(currentMenuColumn, "Budokai Tenkaichi 3", true);
        addMenuOption(currentMenuColumn, "Tenkaichi Tag Team [Beta] · DESACTIVADO", false);
        addMenuOption(currentMenuColumn, "Personalización", true);
        currentMenuRoot = root;
        menuScreen = 0;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** Dedicated entry point for the optional TTTRecomp runtime. It is kept separate from BT3. */
    private void showTenkaichiTagTeamBetaMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Iniciar Tag Team (experimental)", true);
        addMenuOption(currentMenuColumn, "Motor TTTRecomp", true);
        addMenuOption(currentMenuColumn, "Archivos del juego", true);
        addMenuOption(currentMenuColumn, "Ajustes de TTT", true);
        addMenuOption(currentMenuColumn, "Registros de TTT", true);
        addSettingNote(currentMenuColumn, tttReadinessSummary());
        currentMenuRoot = root;
        menuScreen = 8;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** Engine package: download/update, status and removal. */
    private void showTttEngineMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Descargar/actualizar motor", true);
        addMenuOption(currentMenuColumn, "Estado del motor", true);
        addMenuOption(currentMenuColumn, "Eliminar motor", true);
        currentMenuRoot = root;
        menuScreen = 9;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** The user's own game files (never downloaded): decrypted EBOOT ELF and the game ISO. */
    private void showTttFilesMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Importar EBOOT ELF descifrado", true);
        addMenuOption(currentMenuColumn, "Importar ISO del juego PSP", true);
        addMenuOption(currentMenuColumn, "Estado de los archivos", true);
        addMenuOption(currentMenuColumn, "Eliminar archivos importados", true);
        addSettingNote(currentMenuColumn, "El EBOOT debe estar descifrado (ELF MIPS). El descifrado automático aún no existe. La ISO es obligatoria: el motor lee los datos del juego de ella.");
        currentMenuRoot = root;
        menuScreen = 10;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** Screen mode and on-screen controls of Tag Team. Each option changes when tapped. */
    private void showTttSettingsMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, TttSettings.screenLabel(this), true);
        addMenuOption(currentMenuColumn, TttSettings.touchLabel(this), true);
        addMenuOption(currentMenuColumn, TttSettings.alphaLabel(this), true);
        addMenuOption(currentMenuColumn, TttSettings.sizeLabel(this), true);
        addSettingNote(currentMenuColumn, "Se aplican al iniciar Tag Team. Con un mando conectado los controles táctiles se ocultan.");
        currentMenuRoot = root;
        menuScreen = 12;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private final java.util.Map<String, File> tttLogByLabel = new java.util.LinkedHashMap<>();

    /** Logs of Tag Team only (the BT3 ones stay in Avanzado > Historial). */
    private void showTttLogsMenu() {
        FrameLayout root = createMenuRoot(true);
        tttLogByLabel.clear();
        File[] logs = TttDiagnostics.listLogs(this);
        if (logs.length == 0) {
            addSettingNote(currentMenuColumn, "Aún no hay registros de Tag Team. Se crea uno cada vez que pulsas Iniciar.");
        }
        for (File log : logs) {
            String label = launcherText("Registro ") + log.getName().replace("ttt_", "").replace(".txt", "")
                    + " (" + Math.max(1, log.length() / 1024) + " KB)";
            tttLogByLabel.put(label, log);
            addMenuOption(currentMenuColumn, label, true);
        }
        if (logs.length > 0) addMenuOption(currentMenuColumn, "Borrar registros de TTT", true);
        currentMenuRoot = root;
        menuScreen = 11;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** One line saying what is still missing before the game can be started. */
    private String tttReadinessSummary() {
        String version = TttEngineInstaller.installedVersion(this);
        StringBuilder missing = new StringBuilder();
        if (version == null) missing.append("motor");
        if (!TttBootFileStore.hasElf(this)) missing.append(missing.length() > 0 ? ", " : "").append("EBOOT ELF");
        if (!TttBootFileStore.hasIso(this)) missing.append(missing.length() > 0 ? ", " : "").append("ISO");
        return missing.length() == 0
                ? launcherText("Listo para iniciar (motor ") + version
                        + launcherText(", alpha sin verificar en dispositivo).")
                : launcherText("Falta: ") + launcherText(missing.toString()) + ".";
    }

    private void confirmTttRemoveEngine() {
        if (tttEngineDownloadRunning) return;
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Eliminar motor"))
                .setMessage(launcherText("Se borra el motor descargado. Tus archivos importados (EBOOT, ISO) se conservan. Podrás volver a descargarlo."))
                .setPositiveButton(launcherText("Eliminar"), (d, w) -> {
                    boolean ok = TttEngineInstaller.remove(this);
                    TttDiagnostics.record(this, "Motor eliminado: " + ok);
                    Toast.makeText(this, launcherText(ok ? "Motor eliminado." : "No se pudo eliminar el motor."), Toast.LENGTH_LONG).show();
                    showTttEngineMenu();
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    private void confirmTttClearFiles() {
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Eliminar archivos importados"))
                .setMessage(launcherText("Se borran el EBOOT, la ISO y los datos que el motor haya creado en tu almacenamiento privado de TTT (incluidas partidas guardadas). Esto no se puede deshacer."))
                .setPositiveButton(launcherText("Eliminar"), (d, w) -> {
                    boolean ok = TttBootFileStore.clear(this);
                    TttDiagnostics.record(this, "Archivos importados eliminados: " + ok);
                    Toast.makeText(this, launcherText(ok ? "Archivos eliminados." : "No se pudieron eliminar todos los archivos."), Toast.LENGTH_LONG).show();
                    showTttFilesMenu();
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    /** Starts the downloaded TTTRecomp engine in its own process; says what is missing instead of failing silently. */
    private void startTttGame() {
        String[] error = new String[1];
        if (!TttGameActivity.start(this, error)) {
            TttDiagnostics.record(this, "Inicio rechazado: " + error[0]);
            new AlertDialog.Builder(this)
                    .setTitle(launcherText("No se puede iniciar Tag Team"))
                    .setMessage(launcherText(error[0]) + "\n\n" + launcherTextLines(TttBootFileStore.status(this))
                            + "\n\n" + launcherText("Estado: motor alpha, sin verificar en dispositivo."))
                    .setPositiveButton(launcherText("Aceptar"), null)
                    .show();
        }
    }

    private void openTttIsoPicker() {
        Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        open.addCategory(Intent.CATEGORY_OPENABLE);
        open.setType("*/*");
        open.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(open, REQUEST_TTT_GAME_ISO);
    }

    private void importTttIsoFile(Uri uri) {
        new Thread(() -> {
            TttBootFileStore.Result result;
            try {
                InputStream input = getContentResolver().openInputStream(uri);
                result = TttBootFileStore.importGameIso(this, input, displayName(uri));
            } catch (Exception error) {
                result = new TttBootFileStore.Result(false, "No se pudo leer la ISO: " + error.getMessage());
            }
            TttBootFileStore.Result shown = result;
            TttDiagnostics.record(this, "ISO: " + shown.message);
            runOnUiThread(() -> new AlertDialog.Builder(this)
                    .setTitle(launcherText(shown.ok ? "ISO TTT importada" : "No se pudo importar"))
                    .setMessage(launcherTttImportMessage(shown.message) + "\n\n" + launcherTextLines(TttBootFileStore.status(this))
                            + "\n\n" + launcherText("La ISO queda guardada para el motor (Tag Team > Iniciar)."))
                    .setPositiveButton(launcherText("Aceptar"), null)
                    .show());
        }, "TTT-ISO-Import").start();
    }

    private void openTttBootPicker(boolean decryptedElf) {
        Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        open.addCategory(Intent.CATEGORY_OPENABLE);
        open.setType("*/*");
        open.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(open, decryptedElf ? REQUEST_TTT_EBOOT_DECRYPTED : REQUEST_TTT_EBOOT_ORIGINAL);
    }

    private void importTttBootFile(Uri uri, boolean decryptedElf) {
        new Thread(() -> {
            TttBootFileStore.Result result;
            try {
                InputStream input = getContentResolver().openInputStream(uri);
                result = TttBootFileStore.importFile(this, input, decryptedElf, displayName(uri));
            } catch (Exception error) {
                result = new TttBootFileStore.Result(false, "No se pudo leer el archivo: " + error.getMessage());
            }
            TttBootFileStore.Result shown = result;
            TttDiagnostics.record(this, "Archivo de arranque: " + shown.message);
            runOnUiThread(() -> new AlertDialog.Builder(this)
                    .setTitle(launcherText(shown.ok ? "Archivo TTT importado" : "No se pudo importar"))
                    .setMessage(launcherTttImportMessage(shown.message) + "\n\n" + launcherTextLines(TttBootFileStore.status(this))
                            + "\n\n" + launcherText("Archivo guardado. El motor es alpha: el arranque aún no está verificado en dispositivo."))
                    .setPositiveButton(launcherText("Aceptar"), null)
                    .show());
        }, "TTT-Boot-File-Import").start();
    }

    private void showTttFilesStatus() {
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Archivos del juego"))
                .setMessage(launcherTextLines(TttBootFileStore.status(this)))
                .setPositiveButton(launcherText("Aceptar"), null)
                .show();
    }

    private void showTttEngineStatus() {
        boolean installed = TttEngineInstaller.isInstalled(this);
        String status = installed
                ? launcherText("Motor TTTRecomp ") + TttEngineInstaller.installedVersion(this)
                        + launcherText(" instalado en el almacenamiento privado. Alpha: audio y arranque completo sin verificar.")
                : launcherText("El runtime TTTRecomp no está instalado. Puedes comprobar GitHub Releases para descargarlo cuando se publique el paquete Android ARM64.");
        status += "\n\n" + launcherTextLines(TttBootFileStore.status(this))
                + "\n\n" + launcherText("Estado del motor: alpha, sin verificar en dispositivo.");
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Estado de TTTRecomp"))
                .setMessage(status)
                .setPositiveButton(launcherText("Aceptar"), null)
                .show();
    }

    private void requestTttEngineDownload() {
        if (tttEngineDownloadRunning) return;
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Motor TTTRecomp para Android"))
                .setMessage(launcherText("Se buscará el paquete ARM64 en GitHub Releases. Se descargará fuera de la APK, se verificará su SHA-256 y se instalará en el almacenamiento privado. El EBOOT y los datos del juego no se descargan."))
                .setPositiveButton(launcherText("Continuar"), (dialog, which) -> {
                    tttEngineDownloadRunning = true;
                    AlertDialog progress = new AlertDialog.Builder(this)
                            .setTitle(launcherText("TTTRecomp"))
                            .setMessage(launcherText("Comprobando publicación y preparando la descarga…"))
                            .setCancelable(false)
                            .create();
                    progress.show();
                    new Thread(() -> {
                        TttEngineInstaller.Result result = TttEngineInstaller.install(this);
                        runOnUiThread(() -> {
                            tttEngineDownloadRunning = false;
                            progress.dismiss();
                            String resultMessage = result.message;
                            String successPrefix = "TTTRecomp ";
                            String successSuffix = " instalado correctamente.";
                            if (result.ok && resultMessage != null && resultMessage.startsWith(successPrefix)
                                    && resultMessage.endsWith(successSuffix)) {
                                String version = resultMessage.substring(successPrefix.length(),
                                        resultMessage.length() - successSuffix.length());
                                resultMessage = "TTTRecomp " + version + launcherText(successSuffix);
                            } else {
                                resultMessage = launcherText(resultMessage);
                            }
                            new AlertDialog.Builder(this)
                                    .setTitle(launcherText(result.ok ? "TTTRecomp instalado" : "TTTRecomp no disponible"))
                                    .setMessage(resultMessage)
                                    .setPositiveButton(launcherText("Aceptar"), null)
                                    .show();
                            TttDiagnostics.record(this, "Instalador del motor: " + result.message);
                        });
                    }, "TTTRecomp-Engine-Installer").start();
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    private void showLauncherPersonalizationMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Importar vídeo del Launcher", true);
        addMenuOption(currentMenuColumn, "Audio del vídeo: " + (launcherVideoPrefs().getBoolean(PREF_LAUNCHER_VIDEO_ENABLED, false) ? "ACTIVADO" : "DESACTIVADO"), true);
        addLauncherVolumeControl(currentMenuColumn, "Volumen del vídeo", launcherVideoPrefs(), PREF_LAUNCHER_VIDEO_VOLUME, 0);
        addMenuOption(currentMenuColumn, "Importar música del Launcher", true);
        addMenuOption(currentMenuColumn, "Audio de la música: " + (launcherMusicPrefs().getBoolean(PREF_LAUNCHER_MUSIC_ENABLED, true) ? "ACTIVADO" : "DESACTIVADO"), true);
        addLauncherVolumeControl(currentMenuColumn, "Volumen de la música", launcherMusicPrefs(), PREF_LAUNCHER_MUSIC_VOLUME, 70);
        addMenuOption(currentMenuColumn, "Capas del Launcher", true);
        currentMenuRoot = root;
        menuScreen = 6;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private void showLauncherLayersMenu() {
        FrameLayout root = createMenuRoot(true);
        for (int i = 0; i < LAUNCHER_LAYER_IDS.length; i++) addLauncherLayerEditorRow(currentMenuColumn, i);
        TextView reset = createMenuOption("RESTAURAR CAPAS");
        reset.setTextSize(12.5f);
        reset.setBackground(panelBackground(Color.argb(190, 8, 10, 17), 6));
        LinearLayout.LayoutParams resetParams = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(34));
        resetParams.topMargin = dp(4);
        currentMenuColumn.addView(reset, resetParams);
        reset.setOnClickListener(v -> {
            launcherLayerPrefs().edit().clear().apply();
            Toast.makeText(this, launcherText("Capas restauradas."), Toast.LENGTH_SHORT).show();
            showLauncherLayersMenu();
        });
        currentMenuRoot = root;
        menuScreen = 7;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private void addLauncherLayerEditorRow(LinearLayout column, int index) {
        String id = LAUNCHER_LAYER_IDS[index];
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.VERTICAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(2), dp(4), dp(2));
        LinearLayout heading = new LinearLayout(this);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        TextView name = createMenuOption(LAUNCHER_LAYER_NAMES[index]);
        name.setGravity(Gravity.CENTER_VERTICAL);
        name.setTextSize(11.5f);
        heading.addView(name, new LinearLayout.LayoutParams(0, dp(22), 1f));
        TextView up = createLayerAction("↑"), down = createLayerAction("↓");
        TextView visibility = createLayerAction(launcherLayerVisible(index) ? "VISIBLE" : "OCULTA");
        heading.addView(up, new LinearLayout.LayoutParams(dp(34), dp(25)));
        heading.addView(down, new LinearLayout.LayoutParams(dp(34), dp(25)));
        heading.addView(visibility, new LinearLayout.LayoutParams(dp(66), dp(25)));
        row.addView(heading, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(25)));
        TextView opacityLabel = createMenuOption("Opacidad · " + launcherLayerOpacity(index) + "%");
        opacityLabel.setGravity(Gravity.CENTER_VERTICAL);
        opacityLabel.setTextSize(9.5f);
        row.addView(opacityLabel, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(16)));
        SeekBar opacity = new SeekBar(this);
        opacity.setMax(100);
        opacity.setProgress(launcherLayerOpacity(index));
        opacity.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        opacity.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        row.addView(opacity, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(24)));
        LinearLayout.LayoutParams rowParams = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(70));
        rowParams.topMargin = dp(2);
        column.addView(row, rowParams);
        up.setOnClickListener(v -> moveLauncherLayer(index, -1));
        down.setOnClickListener(v -> moveLauncherLayer(index, 1));
        visibility.setOnClickListener(v -> {
            boolean visible = !launcherLayerVisible(index);
            launcherLayerPrefs().edit().putBoolean("visible_" + id, visible).apply();
            if (launcherLayerViews[index] != null) launcherLayerViews[index].setVisibility(visible ? View.VISIBLE : View.GONE);
            visibility.setText(launcherText(visible ? "VISIBLE" : "OCULTA"));
        });
        opacity.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                opacityLabel.setText(launcherText("Opacidad · " + progress + "%"));
                if (!fromUser) return;
                launcherLayerPrefs().edit().putInt("opacity_" + id, progress).apply();
                if (launcherLayerViews[index] != null) launcherLayerViews[index].setAlpha(progress / 100f);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) { }
        });
    }

    private TextView createLayerAction(String label) {
        TextView action = createMenuOption(label);
        action.setTextSize(9f);
        action.setBackground(panelBackground(Color.argb(185, 15, 22, 35), 4));
        action.setClickable(true);
        action.setFocusable(true);
        return action;
    }

    private void moveLauncherLayer(int index, int direction) {
        int currentOrder = launcherLayerOrder(index), other = -1, bestDistance = Integer.MAX_VALUE;
        for (int i = 0; i < LAUNCHER_LAYER_IDS.length; i++) {
            if (i == index) continue;
            int distance = launcherLayerOrder(i) - currentOrder;
            if ((direction < 0 && distance < 0 || direction > 0 && distance > 0) && Math.abs(distance) < bestDistance) {
                bestDistance = Math.abs(distance); other = i;
            }
        }
        if (other < 0) return;
        int otherOrder = launcherLayerOrder(other);
        launcherLayerPrefs().edit().putInt("order_" + LAUNCHER_LAYER_IDS[index], otherOrder)
                .putInt("order_" + LAUNCHER_LAYER_IDS[other], currentOrder).apply();
        showLauncherLayersMenu();
    }

    private void addLauncherVolumeControl(LinearLayout column, String label, SharedPreferences prefs, String key, int fallback) {
        int initial = Math.max(0, Math.min(100, prefs.getInt(key, fallback)));
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.VERTICAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(3), dp(4), dp(3));
        TextView value = createMenuOption(launcherText(label) + " · " + initial + "%");
        value.setGravity(Gravity.CENTER_VERTICAL);
        value.setTextSize(12.5f);
        row.addView(value, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(22)));
        SeekBar slider = new SeekBar(this);
        slider.setMax(100);
        slider.setProgress(initial);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        row.addView(slider, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(28)));
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(54));
        params.topMargin = dp(2);
        column.addView(row, params);
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                value.setText(launcherText(label) + " · " + progress + "%");
                if (!fromUser) return;
                prefs.edit().putInt(key, progress).apply();
                if (prefs == launcherVideoPrefs()) applyLauncherVideoVolume();
                else applyLauncherMusicVolume();
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) { }
        });
    }

    private void applyLauncherMusicVolume() {
        if (launcherMusicPlayer == null) return;
        boolean enabled = launcherMusicPrefs().getBoolean(PREF_LAUNCHER_MUSIC_ENABLED, true);
        float volume = launcherMusicPrefs().getInt(PREF_LAUNCHER_MUSIC_VOLUME, 70) / 100f;
        float effective = enabled ? volume : 0f;
        try { launcherMusicPlayer.setVolume(effective, effective); } catch (Exception ignored) { }
    }

    private void applyLauncherVideoVolume() {
        if (launcherVideoPlayer == null) return;
        boolean enabled = launcherVideoPrefs().getBoolean(PREF_LAUNCHER_VIDEO_ENABLED, false);
        float volume = launcherVideoPrefs().getInt(PREF_LAUNCHER_VIDEO_VOLUME, 50) / 100f;
        float effective = enabled ? volume : 0f;
        try { launcherVideoPlayer.setVolume(effective, effective); } catch (Exception ignored) { }
    }

    private void showBudokaiTenkaichi3Menu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Empezar", true);
        addMenuOption(currentMenuColumn, "Mods", true);
        addMenuOption(currentMenuColumn, "Opciones", true);
        addMenuOption(currentMenuColumn, "Avanzado", true);
        addMenuOption(currentMenuColumn, "Registro de actualización", true);
        currentMenuRoot = root;
        menuScreen = 1;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    /** Device-specific graphics diagnostics and safe entry points for Android driver settings. */

    /**
     * Driver controls are intentionally rendered inside the green secondary settings panel.
     * Keep the compact category rail limited to the single "Drivers" entry; package names,
     * release versions and actions belong in this panel.
     */
    private void addDriverSettingsPanel(LinearLayout content) {
        String selected = DriverPackageManager.getSelectedDriverId(this);
        DriverPackageManager.LaunchConfig active = DriverPackageManager.getSelectedLaunchConfig(this);
        addSettingNote(content, "CONTROLADOR SELECCIONADO");
        addSettingNote(content, "system".equals(selected)
                ? "Predeterminado del sistema · Vulkan y OpenGL ES"
                : "MaliSX2 · " + selected + (active == null ? " · no disponible" : " · Vulkan activo"));
        addDriverPanelAction(content,
                ("system".equals(selected) ? "✓  " : "") + "Predeterminado del sistema",
                () -> {
                    DriverPackageManager.selectSystemDriver(this);
                    Toast.makeText(this, launcherText("Controlador seleccionado: Predeterminado del sistema."),
                            Toast.LENGTH_LONG).show();
                    showSettingsPanel(10);
                });
        addSettingNote(content, "DRIVERS VULKAN DISPONIBLES");
        addDriverPanelAction(content, "MaliSX2 · v0.8.1 · ARM Mali · Vulkan",
                () -> downloadGraphicsDriver("malisx2"));
        addSettingNote(content, "Descarga la última publicación compatible; el ZIP se verifica mediante SHA-256 antes de guardarse. Instálalo para activarlo en el siguiente inicio del juego. OpenGL ES continúa usando el controlador del sistema.");
        List<File> downloaded = DriverPackageManager.listDownloaded(this);
        if (!downloaded.isEmpty()) {
            addSettingNote(content, "PAQUETES DESCARGADOS");
            for (File file : downloaded) {
                addDriverPanelAction(content, "Instalar y activar · " + file.getName(),
                        () -> installDownloadedDriver(file.getName()));
            }
            addDriverPanelAction(content, "Administrar paquetes descargados",
                    () -> showDownloadedDriversMenu());
        }
        addSettingNote(content, "Adreno / Turnip se añadirá cuando podamos validar su carga en un dispositivo Adreno. El perfil del sistema nunca se elimina y permite recuperar el controlador original.");
    }

    private void addDriverPanelAction(LinearLayout content, String label, Runnable action) {
        TextView item = createPanelText(launcherText(label), 13, Color.WHITE);
        item.setGravity(Gravity.CENTER_VERTICAL);
        item.setPadding(dp(12), dp(8), dp(12), dp(8));
        item.setBackground(panelBackground(Color.argb(205, 20, 92, 61), 7));
        item.setClickable(true);
        item.setFocusable(true);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(42));
        params.topMargin = dp(5);
        params.bottomMargin = dp(3);
        content.addView(item, params);
        item.setOnClickListener(view -> action.run());
    }

    private void showDriversMenu() {
        FrameLayout root = createMenuRoot(true);
        String selectedDriver = DriverPackageManager.getSelectedDriverId(this);
        addMenuOption(currentMenuColumn, ("system".equals(selectedDriver) ? "✓  " : "") + "Predeterminado del sistema", true);
        DriverPackageManager.LaunchConfig activeDriver = DriverPackageManager.getSelectedLaunchConfig(this);
        addSettingNote(currentMenuColumn, launcherText("El perfil del sistema es la opción segura y de recuperación. MaliSX2 sustituye únicamente el HAL Vulkan para este proceso; OpenGL ES sigue usando el controlador del sistema."));
        if (activeDriver != null) {
            addSettingNote(currentMenuColumn, launcherText("Driver Vulkan activo: ") + activeDriver.id +
                    "\n" + activeDriver.libraryName);
        }
        addMenuOption(currentMenuColumn, "Descargar MaliSX2 (Mali)", true);
        addSettingNote(currentMenuColumn, launcherText("Adreno/Turnip queda pospuesto hasta disponer de un dispositivo Adreno para validar su carga."));
        addMenuOption(currentMenuColumn, "Paquetes descargados", true);
        addMenuOption(currentMenuColumn, "Actualizar detección", true);
        addMenuOption(currentMenuColumn, "Opciones de desarrollador de Android", true);
        TextView report = createPanelText(launcherText("Detectando GPU y controladores..."), 10, Color.LTGRAY);
        report.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        report.setGravity(Gravity.TOP);
        LinearLayout.LayoutParams reportParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        reportParams.topMargin = dp(5);
        reportParams.bottomMargin = dp(6);
        currentMenuColumn.addView(report, reportParams);
        currentMenuRoot = root;
        menuScreen = 13;
        displayMenuRoot(root);
        applyImmersiveMode();

        // EGL probing creates a temporary off-screen context, so keep it off the UI thread.
        Thread probe = new Thread(() -> {
            String result = launcherTextLines(GraphicsDriverManager.getReport(this));
            runOnUiThread(() -> {
                if (menuScreen == 13 && report.getParent() != null) report.setText(result);
            });
        }, "dragonlr-gpu-driver-probe");
        probe.start();
    }

    private void downloadGraphicsDriver(String packageId) {
        Toast.makeText(this, launcherText("Descarga iniciada. Puedes seguir usando el launcher."),
                Toast.LENGTH_LONG).show();
        DriverPackageManager.downloadLatest(this, packageId, (file, message) -> runOnUiThread(() -> {
            if (file != null) {
                Toast.makeText(this, launcherText("Descarga completada: ") + file.getName(),
                        Toast.LENGTH_LONG).show();
            } else {
                Toast.makeText(this, launcherText("Descarga fallida: ") + launcherText(message),
                        Toast.LENGTH_LONG).show();
            }
            if (menuScreen == 13) showDriversMenu();
            else if (menuScreen == 14) showDownloadedDriversMenu();
            else if (menuScreen == 4 && activePanel == 10) showSettingsPanel(10);
        }));
    }

    private void showDownloadedDriversMenu() {
        FrameLayout root = createMenuRoot(true);
        List<File> packages = DriverPackageManager.listDownloaded(this);
        if (packages.isEmpty()) {
            addSettingNote(currentMenuColumn, launcherText("No hay paquetes de drivers descargados."));
        } else {
            for (File file : packages) {
                addMenuOption(currentMenuColumn, "Instalar y activar · " + file.getName(), true);
                addMenuOption(currentMenuColumn, "Eliminar paquete · " + file.getName(), true);
                addSettingNote(currentMenuColumn, launcherTextLines(DriverPackageManager.getPackageDetails(file)));
            }
        }
        DriverPackageManager.LaunchConfig active = DriverPackageManager.getSelectedLaunchConfig(this);
        addSettingNote(currentMenuColumn, launcherText(active == null
                ? "No hay un driver personalizado instalado y seleccionado."
                : "Driver seleccionado: " + active.id + " · " + active.libraryName));
        addSettingNote(currentMenuColumn,
                launcherText("Instalar verifica otra vez el SHA-256 y extrae el paquete en files/ privado. La selección se aplica al siguiente inicio del juego; Predeterminado del sistema permite volver atrás."));
        currentMenuRoot = root;
        menuScreen = 14;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private void installDownloadedDriver(String fileName) {
        File selected = null;
        for (File file : DriverPackageManager.listDownloaded(this)) {
            if (file.getName().equals(fileName)) { selected = file; break; }
        }
        if (selected == null) {
            Toast.makeText(this, launcherText("El paquete ya no está disponible."), Toast.LENGTH_LONG).show();
            showDownloadedDriversMenu();
            return;
        }
        final File archive = selected;
        Toast.makeText(this, launcherText("Verificando e instalando MaliSX2..."), Toast.LENGTH_LONG).show();
        new Thread(() -> {
            String message;
            boolean success = false;
            try {
                DriverPackageManager.LaunchConfig installed =
                        DriverPackageManager.installDownloaded(getApplicationContext(), archive);
                message = "MaliSX2 instalado y seleccionado: " + installed.id;
                success = true;
            } catch (Exception error) {
                message = "No se pudo instalar MaliSX2: " +
                        (error.getMessage() == null ? error.getClass().getSimpleName() : error.getMessage());
            }
            final String result = message;
            final boolean installed = success;
            runOnUiThread(() -> {
                Toast.makeText(this, launcherText(result), Toast.LENGTH_LONG).show();
                if (menuScreen == 14) showDownloadedDriversMenu();
                else if (menuScreen == 13) showDriversMenu();
                else if (menuScreen == 4 && activePanel == 10) showSettingsPanel(10);
            });
        }, "dragonlr-driver-install").start();
    }

    private void confirmDeleteDriverPackage(String fileName) {
        for (File file : DriverPackageManager.listDownloaded(this)) {
            if (!file.getName().equals(fileName)) continue;
            new AlertDialog.Builder(this)
                    .setTitle(launcherText("Eliminar paquete"))
                    .setMessage(launcherText("¿Eliminar este paquete descargado?") + "\n" + fileName)
                    .setPositiveButton(launcherText("Eliminar"), (dialog, which) -> {
                        boolean deleted = DriverPackageManager.deleteDownloaded(file);
                        Toast.makeText(this, launcherText(deleted
                                ? "Paquete eliminado." : "No se pudo eliminar el paquete."),
                                Toast.LENGTH_LONG).show();
                        showDownloadedDriversMenu();
                    })
                    .setNegativeButton(launcherText("Cancelar"), null)
                    .show();
            return;
        }
    }

    private void openAndroidDriverSettings() {
        if (!GraphicsDriverManager.openDeveloperOptions(this)) {
            Toast.makeText(this, launcherText("No se pudieron abrir los ajustes de Android."),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void showModsMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Mods Lua", true);
        addMenuOption(currentMenuColumn, "Texturas", true);
        addMenuOption(currentMenuColumn, "Voces", true);
        addMenuOption(currentMenuColumn, "Escenarios", true);
        addMenuOption(currentMenuColumn, "Musicas", true);
        addMenuOption(currentMenuColumn, "Extra", true);
        currentMenuRoot = root;
        menuScreen = 5;
        activePanel = 0;
        activeSidePanel = null;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private void transitionToModsMenu() {
        if (currentMenuRoot == null) return;
        clearHighlight();
        transitioning = false;
        showModsMenu();
    }

    private File sharedModsDirectory() {
        return storagePaths().externalModsDirectory();
    }

    /** Read-only validated custom-character catalog. Call from a worker thread. */
    public String getCustomCharacterCatalogJson() {
        File mods = sharedModsDirectory();
        if (mods == null) return "{\"schema\":1,\"packages\":[]}";
        byte[] data = nativeGetCharacterCatalog(new File(mods, "characters").getAbsolutePath());
        return data == null ? "{\"schema\":1,\"packages\":[]}"
                : new String(data, StandardCharsets.UTF_8);
    }
    private void startDragonEnvironmentDownload(TextView status, ProgressBar progress, String ref) {
        if (!DRAGON_ENVIRONMENT_DOWNLOAD_ACTIVE.compareAndSet(false, true)) return;
        final String folder = contentFolder;
        final String title = contentTitle;
        dragonEnvironmentDownloadRunning = true;
        progress.setProgress(0);
        progress.setVisibility(View.VISIBLE);
        status.setText(launcherText("Descargando ") + ref + "...");

        // The worker owns only the application context and weak UI references.
        // A destroyed launcher must not be retained or receive stale view updates.
        android.content.Context appContext = getApplicationContext();
        WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);
        WeakReference<TextView> statusRef = new WeakReference<>(status);
        WeakReference<ProgressBar> progressRef = new WeakReference<>(progress);

        Thread worker = new Thread(() -> {
            try {
                DragonEnvironmentDownloader.downloadAndInstall(appContext, folder, ref,
                new DragonEnvironmentDownloader.Listener() {
            private void postToLauncher(Runnable action) {
                LauncherActivity activity = activityRef.get();
                if (activity == null || activity.isFinishing() || activity.isDestroyed()) return;
                activity.runOnUiThread(() -> {
                    LauncherActivity current = activityRef.get();
                    if (current == null || current.isFinishing() || current.isDestroyed()) return;
                    action.run();
                });
            }

            @Override
            public void onProgress(String fileName, long downloaded, long total) {
                postToLauncher(() -> {
                    TextView currentStatus = statusRef.get();
                    ProgressBar currentProgress = progressRef.get();
                    if (currentStatus == null || currentProgress == null) return;
                    int percent = total <= 0 ? 0 : (int) Math.min(100L, downloaded * 100L / total);
                    currentProgress.setProgress(percent);
                    currentStatus.setText(launcherText(fileName) + " — " + percent + "%");
                });
            }

            @Override
            public void onComplete(String version) {
                postToLauncher(() -> {
                    LauncherActivity current = activityRef.get();
                    current.dragonEnvironmentDownloadRunning = false;
                    Toast.makeText(current,
                            launcherText(title) + " " + version + launcherText(" instalado y verificado."),
                            Toast.LENGTH_LONG).show();
                    if (current.menuScreen == 5 && current.activePanel == 9) current.showModsPanel(9);
                });
            }

            @Override
            public void onError(String message) {
                postToLauncher(() -> {
                    LauncherActivity current = activityRef.get();
                    current.dragonEnvironmentDownloadRunning = false;
                    TextView currentStatus = statusRef.get();
                    ProgressBar currentProgress = progressRef.get();
                    if (currentStatus != null) currentStatus.setText(launcherText("No se pudo completar la descarga."));
                    if (currentProgress != null) currentProgress.setVisibility(View.GONE);
                    Toast.makeText(current,
                            launcherText("Error al descargar ") + launcherText(title) + ": " + launcherText(message),
                            Toast.LENGTH_LONG).show();
                });
            }
                });
            } finally {
                DRAGON_ENVIRONMENT_DOWNLOAD_ACTIVE.set(false);
            }
        }, "DragonLR-Environment-Download");
        try {
            worker.start();
        } catch (RuntimeException error) {
            DRAGON_ENVIRONMENT_DOWNLOAD_ACTIVE.set(false);
            dragonEnvironmentDownloadRunning = false;
            progress.setVisibility(View.GONE);
            status.setText(launcherText("No se pudo iniciar la descarga."));
            Toast.makeText(this, launcherText("No se pudo iniciar la descarga."), Toast.LENGTH_LONG).show();
        }
    }

    private File songsDirectory() {
        return storagePaths().externalSongsDirectory();
    }

    /**
     * Positions every right-side launcher panel in the same coordinate space as
     * the artwork. DisplayMetrics can include areas excluded by immersive mode,
     * so the measured menu root is the source of truth.
     */
    private FrameLayout.LayoutParams sidePanelLayoutParams() {
        int width = currentMenuRoot != null ? currentMenuRoot.getWidth() : 0;
        int height = currentMenuRoot != null ? currentMenuRoot.getHeight() : 0;
        if (width <= 0 || height <= 0) {
            android.util.DisplayMetrics metrics = getResources().getDisplayMetrics();
            width = metrics.widthPixels;
            height = metrics.heightPixels;
        }
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                Math.round(width * 0.465f), Math.round(height * 0.765f),
                Gravity.TOP | Gravity.START);
        params.leftMargin = Math.round(width * 0.487f);
        params.topMargin = Math.round(height * 0.105f);
        return params;
    }

    /** One button per package of Extras: it opens that package's page (panel 9). */
    private void addContentPackageButtons(LinearLayout list, List<DragonEnvironmentDownloader.Pkg> packages) {
        for (DragonEnvironmentDownloader.Pkg pkg : packages) {
            boolean installed = DragonEnvironmentDownloader.isInstalled(this, pkg.folder);
            String label = launcherText(pkg.title).toUpperCase(java.util.Locale.ROOT) + (installed ? launcherText(" · INSTALADO") : "") + "   ›";
            addImportAction(list, label, () -> {
                contentFolder = pkg.folder;
                contentTitle = pkg.title;
                contentDescription = pkg.description;
                showModsPanel(9);
            });
        }
    }

    /** One button per stage pack of the catalog (big downloads of .unk maps): it opens that pack's page (panel 10). */
    private void addStagePackButtons(LinearLayout list, List<StagePackDownloader.Pack> packs) {
        for (StagePackDownloader.Pack pack : packs) {
            boolean installed = StagePackDownloader.isInstalled(storagePaths().privateStagesDirectory(), pack.id);
            String label = "MAPAS · " + pack.title.toUpperCase(java.util.Locale.ROOT) + (installed ? "  ·  INSTALADO" : "") + "   ›";
            addImportAction(list, label, () -> {
                stagePack = pack;
                showModsPanel(10);
            });
        }
    }

    private static String megabytes(long bytes) {
        return bytes <= 0 ? "tamaño desconocido" : "unos " + Math.max(1, Math.round(bytes / 1048576.0)) + " MB";
    }

    private void startStagePackDownload(StagePackDownloader.Pack pack, TextView status, ProgressBar progress) {
        if (!STAGE_PACK_DOWNLOAD_ACTIVE.compareAndSet(false, true)) return;
        progress.setProgress(0);
        progress.setVisibility(View.VISIBLE);
        status.setText(launcherText("Preparando la descarga..."));
        final android.content.Context appContext = getApplicationContext();
        final File stagesDir = storagePaths().privateStagesDirectory();
        final WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);
        final WeakReference<TextView> statusRef = new WeakReference<>(status);
        final WeakReference<ProgressBar> progressRef = new WeakReference<>(progress);
        new Thread(() -> {
            try {
                StagePackDownloader.install(appContext, stagesDir, pack, new StagePackDownloader.Listener() {
                    private void post(Runnable action) {
                        LauncherActivity activity = activityRef.get();
                        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return;
                        activity.runOnUiThread(action);
                    }
                    @Override public void onProgress(String phase, long done, long total) {
                        post(() -> {
                            TextView t = statusRef.get();
                            ProgressBar b = progressRef.get();
                            if (t != null) t.setText(launcherText(phase) + (total > 0 ? " · " + (done / 1048576) + " / " + (total / 1048576) + " MB" : ""));
                            if (b != null && total > 0) b.setProgress((int) Math.min(100, done * 100 / total));
                        });
                    }
                    @Override public void onComplete(String version, int stages) {
                        post(() -> {
                            LauncherActivity activity = activityRef.get();
                            if (activity == null) return;
                            Toast.makeText(activity, launcherText(pack.title) + ": " + stages + " " + launcherText("mapas instalados."), Toast.LENGTH_LONG).show();
                            if (activity.menuScreen == 5 && activity.activePanel == 10) activity.showModsPanel(10);
                        });
                    }
                    @Override public void onError(String message) {
                        post(() -> {
                            TextView t = statusRef.get();
                            ProgressBar b = progressRef.get();
                            if (t != null) t.setText(launcherText(message));
                            if (b != null) b.setVisibility(View.GONE);
                            LauncherActivity activity = activityRef.get();
                            if (activity != null) Toast.makeText(activity, launcherText(message), Toast.LENGTH_LONG).show();
                        });
                    }
                });
            } finally {
                STAGE_PACK_DOWNLOAD_ACTIVE.set(false);
            }
        }, "DragonLR-StagePack-Install").start();
    }

    private void showModsPanel(int section) {
        if (menuScreen != 5 || currentMenuRoot == null || section < 1 || section > 11) return;
        if (currentMenuRoot.getWidth() <= 0 || currentMenuRoot.getHeight() <= 0) {
            FrameLayout root = currentMenuRoot;
            root.post(() -> {
                if (menuScreen == 5 && currentMenuRoot == root) showModsPanel(section);
            });
            return;
        }
        if (activeSidePanel != null) currentMenuRoot.removeView(activeSidePanel);
        activePanel = section;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackgroundColor(Color.TRANSPARENT);
        panelRoot.setElevation(dp(8));
        panelRoot.setLayoutParams(sidePanelLayoutParams());

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        scroll.setVerticalScrollBarEnabled(true);
        scroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(8), dp(10), dp(8), dp(8));
        scroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(scroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        ModType type = ModType.of(section);
        String heading = launcherText(type != null ? type.heading : "EXTRAS"); // 9 is a page inside Extras
        content.addView(createPanelText(heading, 23, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));

        if (section == 8) {
            addSettingNote(content, "Módulos adicionales para ampliar la experiencia de DragonLR.");
            addSettingNote(content, "Contenido descargable del repositorio TenkaichiDuo-Content.");
            LinearLayout packageList = new LinearLayout(this);
            packageList.setOrientation(LinearLayout.VERTICAL);
            content.addView(packageList, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
            addContentPackageButtons(packageList, DragonEnvironmentDownloader.builtInPackages());
            // The repository's catalog may offer more than this build knows: those are added when it answers.
            new Thread(() -> {
                try {
                    List<DragonEnvironmentDownloader.Pkg> catalog = DragonEnvironmentDownloader.fetchCatalog();
                    List<DragonEnvironmentDownloader.Pkg> known = DragonEnvironmentDownloader.builtInPackages();
                    List<DragonEnvironmentDownloader.Pkg> extra = new ArrayList<>();
                    for (DragonEnvironmentDownloader.Pkg item : catalog) {
                        boolean builtIn = false;
                        for (DragonEnvironmentDownloader.Pkg k : known) builtIn |= k.folder.equals(item.folder);
                        if (!builtIn) extra.add(item);
                    }
                    if (extra.isEmpty()) return;
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 8
                                || packageList.getParent() != content) return;
                        addContentPackageButtons(packageList, extra);
                    });
                } catch (Exception ignored) {
                    // Offline or no catalog: the built-in list stays.
                }
            }, "DragonLR-Content-Catalog").start();
            new Thread(() -> {
                try {
                    List<StagePackDownloader.Pack> packs = StagePackDownloader.fetchPacks();
                    if (packs.isEmpty()) return;
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 8
                                || packageList.getParent() != content) return;
                        addStagePackButtons(packageList, packs);
                    });
                } catch (Exception ignored) {
                    // Offline or no catalog: no map packs are listed.
                }
            }, "DragonLR-StagePacks-Catalog").start();
        } else if (section == 9) {
            addImportAction(content, "‹ VOLVER A EXTRAS", () -> showModsPanel(8));
            addSettingNote(content, contentTitle);
            if (!contentDescription.isEmpty()) addSettingNote(content, contentDescription);
            addSettingNote(content, "Las versiones se obtienen del repositorio TenkaichiDuo-Content. Si todavía no hay etiquetas publicadas, se ofrece la versión actual de desarrollo.");

            final String folder = contentFolder;
            final String title = contentTitle;
            File extraDir = new File(storagePaths().privateExtraModsDirectory(), folder);
            File activeLua = extraDir == null ? null : new File(extraDir, "mod.lua");
            File disabledLua = extraDir == null ? null : new File(extraDir, "mod.lua.disabled");
            boolean installed = activeLua != null && (activeLua.isFile() || disabledLua.isFile());
            boolean extraEnabled = activeLua != null && activeLua.isFile();
            String installedVersion = installed ? DragonEnvironmentDownloader.installedVersion(this, folder) : "";
            addSettingNote(content, installed
                    ? "INSTALADO · " + installedVersion + (extraEnabled ? " · ACTIVADO" : " · DESACTIVADO")
                    : "NO INSTALADO");

            if (installed) {
                addImportAction(content, extraEnabled ? "DESACTIVAR MÓDULO" : "ACTIVAR MÓDULO", () -> {
                    File source = extraEnabled ? activeLua : disabledLua;
                    File destination = extraEnabled ? disabledLua : activeLua;
                    if (source.isFile() && source.renameTo(destination)) {
                        Toast.makeText(this, launcherText(title) + launcherText(extraEnabled
                                ? " desactivado."
                                : " activado para el próximo inicio."),
                                Toast.LENGTH_SHORT).show();
                        showModsPanel(9);
                    } else {
                        Toast.makeText(this, launcherText("No se pudo cambiar el estado del módulo."), Toast.LENGTH_LONG).show();
                    }
                });
            }

            TextView versionStatus = createPanelText("Consultando versiones disponibles...", 10, NORMAL_COLOR);
            versionStatus.setPadding(dp(2), dp(8), dp(2), dp(8));
            content.addView(versionStatus, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
            ProgressBar downloadProgress = new ProgressBar(this, null,
                    android.R.attr.progressBarStyleHorizontal);
            downloadProgress.setMax(100);
            downloadProgress.setProgress(0);
            downloadProgress.setVisibility(View.GONE);
            LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(8));
            progressParams.bottomMargin = dp(10);
            content.addView(downloadProgress, progressParams);

            if (installed) {
                addImportAction(content, "ELIMINAR " + title.toUpperCase(java.util.Locale.ROOT), () -> new AlertDialog.Builder(this)
                        .setTitle(launcherText("Eliminar " + title))
                        .setMessage(launcherText("Se eliminarán los archivos instalados de este módulo. Los demás mods no se modificarán."))
                        .setNegativeButton(launcherText("CANCELAR"), null)
                        .setPositiveButton(launcherText("ELIMINAR"), (dialog, which) -> {
                            if (DragonEnvironmentDownloader.uninstall(this, folder)) {
                                Toast.makeText(this, launcherText(title) + launcherText(" eliminado."), Toast.LENGTH_SHORT).show();
                                showModsPanel(9);
                            } else {
                                Toast.makeText(this, launcherText("No se pudo eliminar el módulo."), Toast.LENGTH_LONG).show();
                            }
                        }).show());
            }

            new Thread(() -> {
                try {
                    List<String> versions = new ArrayList<>();
                    List<String> labels = new ArrayList<>();
                    for (String ref : DragonEnvironmentDownloader.availableVersions()) {
                        try {
                            labels.add(DragonEnvironmentDownloader.versionLabel(ref, folder));
                            versions.add(ref);
                        } catch (Exception ignored) {
                            // A tag older than this package has no manifest for it: not offered (Dragon Environment keeps the plain name).
                            if (DragonEnvironmentDownloader.DRAGON_ENVIRONMENT.equals(folder)) {
                                labels.add(ref);
                                versions.add(ref);
                            }
                        }
                    }
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 9
                                || content.getParent() == null || versionStatus.getParent() != content) return;
                        versionStatus.setText(launcherText("VERSIONES DISPONIBLES"));
                        for (int i = 0; i < versions.size(); i++) {
                            final String ref = versions.get(i);
                            String label = labels.get(i).replace(" (actual)", launcherText(" (actual)"));
                            boolean current = installed && !installedVersion.isEmpty()
                                    && label.contains(installedVersion.replaceFirst("^v", ""));
                            addImportAction(content, (current ? "INSTALADA · " : "INSTALAR · ") + label,
                                    () -> startDragonEnvironmentDownload(versionStatus, downloadProgress, ref));
                        }
                    });
                } catch (Exception error) {
                    runOnUiThread(() -> {
                        if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 9
                                || content.getParent() == null || versionStatus.getParent() != content) return;
                        versionStatus.setText(launcherText(
                                "No se pudieron consultar las versiones. Comprueba tu conexión e inténtalo de nuevo."));
                    });
                }
            }, "DragonLR-Environment-Versions").start();
        } else if (section == 10 && stagePack != null) {
            final StagePackDownloader.Pack pack = stagePack;
            addImportAction(content, "‹ VOLVER A EXTRAS", () -> showModsPanel(8));
            addSettingNote(content, pack.title);
            if (!pack.description.isEmpty()) addSettingNote(content, pack.description);
            File stages = storagePaths().privateStagesDirectory();
            String installedLabel = StagePackDownloader.installedLabel(stages, pack.id);
            if (!installedLabel.isEmpty()) installedLabel = installedLabel.replace("mapas", launcherText("mapas"));
            addSettingNote(content, installedLabel.isEmpty() ? "NO INSTALADO" : "INSTALADO · " + installedLabel);
            addSettingNote(content, launcherText("Descarga: ") + launcherText(megabytes(pack.approxBytes())) + launcherText(" en ") + pack.archives.size()
                    + (pack.archives.size() == 1 ? launcherText(" archivo") : launcherText(" archivos"))
                    + launcherText(". Los mapas (.unk) se guardan en el almacenamiento privado de la app y aparecen en el selector de escenarios del juego. Si la conexión se corta, la descarga se reanuda sola."));
            TextView packStatus = createPanelText("", 10, NORMAL_COLOR);
            packStatus.setPadding(dp(2), dp(8), dp(2), dp(8));
            ProgressBar packProgress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
            packProgress.setMax(100);
            packProgress.setVisibility(View.GONE);
            addImportAction(content, installedLabel.isEmpty() ? "DESCARGAR E INSTALAR" : "VOLVER A DESCARGAR", () ->
                    new AlertDialog.Builder(this)
                            .setTitle(launcherText("Descargar " + pack.title))
                            .setMessage(launcherText("Se descargarán ") + launcherText(megabytes(pack.approxBytes()))
                                    + launcherText(" (y ocuparán otro tanto descomprimidos). Usa una red Wi-Fi si no quieres gastar datos móviles. ¿Continuar?"))
                            .setNegativeButton(launcherText("CANCELAR"), null)
                            .setPositiveButton(launcherText("DESCARGAR"), (dialog, which) -> startStagePackDownload(pack, packStatus, packProgress))
                            .show());
            content.addView(packStatus, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
            LinearLayout.LayoutParams packProgressParams = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(8));
            packProgressParams.bottomMargin = dp(10);
            content.addView(packProgress, packProgressParams);
            if (!installedLabel.isEmpty()) {
                addImportAction(content, "ELIMINAR " + pack.title.toUpperCase(java.util.Locale.ROOT), () -> new AlertDialog.Builder(this)
                        .setTitle(launcherText("Eliminar " + pack.title))
                        .setMessage(launcherText("Se borrarán solo los mapas que instaló este paquete. Tus demás escenarios no se tocan."))
                        .setNegativeButton(launcherText("CANCELAR"), null)
                        .setPositiveButton(launcherText("ELIMINAR"), (dialog, which) -> {
                            if (StagePackDownloader.uninstall(stages, pack.id)) {
                                Toast.makeText(this, launcherText(pack.title) + launcherText(" eliminado."), Toast.LENGTH_SHORT).show();
                                showModsPanel(10);
                            } else {
                                Toast.makeText(this, launcherText("No se pudo eliminar el paquete."), Toast.LENGTH_LONG).show();
                            }
                        }).show());
            }
        } else {
            addModImportActions(content, section);
        }

        if (section == 8 || section == 9 || section == 10) {
            if (section == 9) addSettingNote(content, "El módulo se carga mediante el sistema de Mods Lua al iniciar el juego. Se instala en el almacenamiento privado de la app (no se ve desde el explorador de archivos) y también aparece en F1 > Mods.");
        } else if (section == 1) {
            addSettingNote(content, "Formato aceptado: archivos .lua. El motor carga los scripts Lua y aplica su estado al iniciar el juego. F1 > Mods conserva sus ajustes internos.");
            addSettingNote(content, "Ruta: gamedata/mods");
            addLuaMods(content, sharedModsDirectory());
        } else if (section == 2) {
            addSettingNote(content, "Formato aceptado: recursos de textura en el formato binario nativo que espera cada ruta/ID de BT3 (por ejemplo, recursos internos identificados como #AMT). No se convierten imágenes PNG/JPG automáticamente; deben estar preparadas para el cargador original.");
            addSettingNote(content, "Ruta: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 3) {
            addSettingNote(content, "Formato: recursos de modelos y skins en los formatos ya implementados por DragonLR; la asignación al personaje debe ser automática.");
            addSettingNote(content, "Ruta compartida: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 4) {
            addSettingNote(content, "Formato aceptado: archivos de voz en el formato nativo que espera cada ruta/ID del juego. Esta sección no convierte MP3/WAV ni valida la extensión: el recurso debe ser compatible con el cargador original.");
            addSettingNote(content, "Ruta compartida: gamedata/mods");
            addExistingFiles(content, sharedModsDirectory(), section);
        } else if (section == 5) {
            addSettingNote(content, "Formatos aceptados: archivos de escenario .unk y manifiesto opcional maps.txt. El motor utiliza estos archivos para registrar los escenarios adicionales.");
            addSettingNote(content, "Ruta: stages");
            addStageFiles(content, stagesDirectory());
        } else if (section == 6) {
            addSettingNote(content, "Formatos: .mp3, .wav, .flac y .adx; también .m4a, que se convierte a WAV durante la importación. Las canciones nuevas se detectan al iniciar el juego.");
            addSettingNote(content, "Ruta: songs");
            addExistingFiles(content, songsDirectory(), section);
        } else if (section == 7) {
            addSettingNote(content, "Catálogo de paquetes validados mediante el mismo verificador nativo del motor. Esta vista es informativa: no selecciona personajes ni modifica partidas.");
            addSettingNote(content, "Ruta: gamedata/mods/characters");
            showCharacterCatalog(content, panelRoot);
        } else if (section == 11) {
            addCharacterExtractor(content);
        }
        if (content.getChildCount() > 0 && submenuArtworkView != null) {
            submenuArtworkView.setVisibility(View.VISIBLE);
        }
        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;

    }


    private void addCharacterExtractor(LinearLayout content) {
        addCharacterReplacements(content);
        content.addView(createPanelText("EXTRAER PERSONAJE", 15, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        File gameData = selectedGameDataDirectory();
        addSettingNote(content, "Copia los archivos originales de un personaje (modelos de sus trajes, animaciones, parámetros y bancos de voz) desde tu juego ya instalado a un ZIP con un manifiesto. No convierte ni cambia nada y se queda en este teléfono. Sirve para estudiar el formato y para tener la base de tus propios personajes.");
        addSettingNote(content, "Salida: extracted (en la carpeta de la app)");
        List<Integer> slots = CharacterExtractor.findSlots(gameData);
        if (gameData == null || slots.isEmpty()) {
            addSettingNote(content, "No se encontraron personajes. Instala y selecciona primero el juego en la biblioteca.");
            return;
        }
        for (int slot : slots) {
            String roster = CharacterExtractor.nameOf(slot);
            addPanelAction(content, roster != null ? String.format(java.util.Locale.ROOT, "%02d · %s", slot, roster.toUpperCase(java.util.Locale.ROOT)) : String.format(java.util.Locale.ROOT, "PERSONAJE %d", slot), true, () -> {
                Toast.makeText(this, launcherText("Extrayendo el personaje ") + slot + "…", Toast.LENGTH_SHORT).show();
                new Thread(() -> {
                    String message;
                    try {
                        File zip = CharacterExtractor.extract(gameData, slot,
                                new File(storagePaths().externalFilesDirectory(), "extracted"));
                        message = launcherText("Listo: ") + zip.getAbsolutePath() + " (" + (zip.length() / 1024) + " KB)";
                        DiagnosticsManager.record("Personaje extraído: " + zip.getName());
                    } catch (Exception error) {
                        message = launcherText("No se pudo extraer: ") + launcherText(error.getMessage());
                        DiagnosticsManager.record("Error extrayendo personaje " + slot + ": " + error.getMessage());
                    }
                    String shown = message;
                    runOnUiThread(() -> new AlertDialog.Builder(this).setTitle(launcherText("Extraer personaje"))
                            .setMessage(shown).setPositiveButton(launcherText("Aceptar"), null).show());
                }, "dragonlr-character-extract").start();
            });
        }
        addSettingNote(content, "El número es el casillero del personaje en la pantalla de selección; los nombres vienen de la lista del roster. Las formas (transformaciones y fusiones) no tienen casillero propio.");
    }

    /** Experimental: put an edited extracted ZIP back into the game as replacement files of its slot. */
    private void addCharacterReplacements(LinearLayout content) {
        content.addView(createPanelText("REEMPLAZAR PERSONAJE (EXPERIMENTAL)", 15, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        addPanelAction(content, "INSTALAR PAQUETE (ZIP)…", true, () -> {
            Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            open.addCategory(Intent.CATEGORY_OPENABLE);
            open.setType("*/*");
            startActivityForResult(open, REQUEST_INSTALL_CHARACTER);
        });
        addSettingNote(content, "Instala un ZIP como el que extrae esta pantalla, con sus archivos editados. Sustituye los del mismo casillero (no añade personajes a la selección). Se comprueba que cada archivo pertenezca al casillero, que quepa en el búfer del juego y que tenga la estructura correcta; eso no garantiza que se vea o juegue bien.");
        File mods = sharedModsDirectory();
        if (mods == null) return;
        for (int slot : CharacterReplacementInstaller.installedSlots(mods)) {
            String roster = CharacterExtractor.nameOf(slot);
            String label = launcherText("QUITAR · ") + (roster != null ? String.format(java.util.Locale.ROOT, "%02d %s", slot, roster.toUpperCase(java.util.Locale.ROOT)) : launcherText("PERSONAJE ") + slot);
            addPanelAction(content, label, true, () -> new AlertDialog.Builder(this)
                    .setTitle(launcherText("Quitar reemplazo"))
                    .setMessage(launcherText("Los archivos instalados de este casillero se borran y el juego vuelve a leer los originales."))
                    .setPositiveButton(launcherText("Quitar"), (dialog, which) -> {
                        CharacterReplacementInstaller.Result result = CharacterReplacementInstaller.remove(mods, slot);
                        Toast.makeText(this, launcherText(result.message), Toast.LENGTH_LONG).show();
                        refreshSidePanel(9);
                    })
                    .setNegativeButton(launcherText("Cancelar"), null)
                    .show());
        }
    }

    private void showCharacterCatalog(LinearLayout content, FrameLayout panelRoot) {
        TextView status = createPanelText("Preparando catálogo...", 11, Color.LTGRAY);
        status.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        status.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams statusParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        statusParams.topMargin = dp(8);
        statusParams.bottomMargin = dp(6);
        content.addView(status, statusParams);

        ProgressBar progress = new ProgressBar(this);
        progress.setIndeterminate(true);
        LinearLayout.LayoutParams progressParams = new LinearLayout.LayoutParams(dp(24), dp(24));
        progressParams.bottomMargin = dp(8);
        content.addView(progress, progressParams);

        LinearLayout results = new LinearLayout(this);
        results.setOrientation(LinearLayout.VERTICAL);
        content.addView(results, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

        addImportAction(content, "ACTUALIZAR CATÁLOGO", () ->
                loadCharacterCatalog(results, content, panelRoot, status, progress));
        loadCharacterCatalog(results, content, panelRoot, status, progress);
    }

    private void loadCharacterCatalog(LinearLayout results, LinearLayout content,
                                      FrameLayout panelRoot, TextView status, ProgressBar progress) {
        final int requestId = ++characterCatalogRequestId;
        results.removeAllViews();
        status.setText(launcherText("Validando paquetes y recursos..."));
        progress.setVisibility(View.VISIBLE);
        new Thread(() -> {
            String catalog = null;
            String failure = null;
            try {
                catalog = getCustomCharacterCatalogJson();
            } catch (Exception error) {
                failure = "No se pudo consultar el catálogo.";
            } catch (LinkageError error) {
                failure = "El componente nativo del catálogo no está disponible.";
            }
            final String result = catalog;
            final String errorMessage = failure;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                        || activeSidePanel != panelRoot || content.getParent() == null
                        || results.getParent() != content || requestId != characterCatalogRequestId) return;
                progress.setVisibility(View.GONE);
                if (errorMessage != null || result == null) {
                    status.setText(launcherText(errorMessage != null ? errorMessage : "No se recibió el catálogo."));
                    return;
                }
                try {
                    java.util.List<CharacterCatalogValidator.PackageEntry> packages =
                            CharacterCatalogValidator.parse(result);
                    status.setText(launcherText("PAQUETES VALIDADOS · " + packages.size()));
                    final Typeface catalogRegularTypeface =
                            Typeface.create("sans-serif", Typeface.NORMAL);
                    if (packages.isEmpty()) {
                        addSettingNote(results, "No se encontraron paquetes válidos. Comprueba que cada carpeta incluya un character.json compatible.");
                        return;
                    }
                    for (CharacterCatalogValidator.PackageEntry item : packages) {
                        CharacterPackageMetadata metadata = item.metadata;
                        String name = metadata.name;
                        String packageId = metadata.packageId;
                        String version = metadata.version;
                        long runtimeId = metadata.runtimeId;
                        int baseId = metadata.baseCharacterId;
                        int declaredAssetCount = metadata.assetCount;
                        java.util.List<CharacterAssetMetadata> assets = item.assets;
                        int validAssetCount = assets.size();
                        String packageDirectory = metadata.directory;

                        // Stable aliases for the callbacks created below.
                        final java.util.List<CharacterAssetMetadata> packageAssets = assets;
                        final int validAssetTotal = validAssetCount;

                        LinearLayout card = new LinearLayout(this);
                        card.setOrientation(LinearLayout.VERTICAL);
                        card.setPadding(dp(14), dp(10), dp(14), dp(10));
                        card.setBackground(panelBackground(Color.argb(170, 28, 31, 40), 7));
                        LinearLayout.LayoutParams cardParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        cardParams.topMargin = dp(8);
                        results.addView(card, cardParams);

                        TextView title = createPanelText(name, 15, HIGHLIGHT_COLOR);
                        title.setGravity(Gravity.CENTER_VERTICAL);
                        card.addView(title, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));

                        String runtimeLabel = String.format(java.util.Locale.US, "0x%08X", runtimeId);
                        String baseLabel = baseId >= 0
                                ? String.format(java.util.Locale.US, "0x%02X", baseId) : "no disponible";
                        TextView details = createPanelText(
                                "ID: " + packageId
                                + "\nVersión: " + version
                                + "\nID runtime: " + runtimeLabel
                                + "\nPersonaje base: " + baseLabel
                                + "\nRecursos declarados: " + declaredAssetCount
                                + "\nRecursos revalidados: " + packageAssets.size(),
                                11, Color.LTGRAY);
                        details.setTypeface(catalogRegularTypeface);
                        details.setLetterSpacing(0.01f);
                        details.setGravity(Gravity.TOP);
                        LinearLayout.LayoutParams detailParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        detailParams.topMargin = dp(5);
                        card.addView(details, detailParams);

                        LinearLayout assetList = new LinearLayout(this);
                        assetList.setOrientation(LinearLayout.VERTICAL);
                        final boolean[] assetsRendered = {false};
                        final String[][] calculatedHashes = {null};
                        final boolean[] integrityOperationRunning = {false};
                        final TextView[] baselineButtonRef = {null};
                        final java.util.concurrent.atomic.AtomicBoolean integrityCancelled =
                                new java.util.concurrent.atomic.AtomicBoolean(false);
                        card.addOnAttachStateChangeListener(new View.OnAttachStateChangeListener() {
                            @Override public void onViewAttachedToWindow(View view) { }
                            @Override public void onViewDetachedFromWindow(View view) {
                                integrityCancelled.set(true);
                            }
                        });
                        assetList.setVisibility(View.GONE);
                        LinearLayout.LayoutParams assetListParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
                        assetListParams.topMargin = dp(5);
                        card.addView(assetList, assetListParams);

                        TextView assetToggle = createPanelText(
                                "VER RECURSOS (" + validAssetTotal + ")  ▾",
                                11, HIGHLIGHT_COLOR);
                        assetToggle.setGravity(Gravity.CENTER);
                        assetToggle.setPadding(dp(8), dp(8), dp(8), dp(8));
                        assetToggle.setFocusable(true);
                        assetToggle.setClickable(true);
                        LinearLayout.LayoutParams toggleParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
                        toggleParams.topMargin = dp(5);
                        card.addView(assetToggle, toggleParams);
                        assetToggle.setOnClickListener(v -> {
                            boolean expanded = assetList.getVisibility() != View.VISIBLE;
                            if (expanded && !assetsRendered[0]) {
                                for (int assetIndex = 0; assetIndex < packageAssets.size(); assetIndex++) {
                                    CharacterAssetMetadata asset = packageAssets.get(assetIndex);
                                    String relativePath = asset.path;
                                    long sizeBytes = asset.sizeBytes;
                                    if (relativePath.isEmpty() || sizeBytes < 0L) continue;
                                    String digest = calculatedHashes[0] != null
                                            && assetIndex < calculatedHashes[0].length
                                            ? calculatedHashes[0][assetIndex] : null;
                                    TextView assetText = createPanelText(
                                            relativePath + "\n" + sizeBytes + " bytes"
                                            + (digest == null ? " · ruta y tamaño revalidados"
                                                    : "\nSHA-256: " + digest),
                                            10, Color.LTGRAY);
                                    assetText.setTypeface(catalogRegularTypeface);
                                    assetText.setGravity(Gravity.TOP);
                                    assetText.setPadding(dp(8), dp(5), dp(8), dp(5));
                                    assetList.addView(assetText, new LinearLayout.LayoutParams(
                                            LinearLayout.LayoutParams.MATCH_PARENT,
                                            LinearLayout.LayoutParams.WRAP_CONTENT));
                                }
                                assetsRendered[0] = true;
                            }
                            assetList.setVisibility(expanded ? View.VISIBLE : View.GONE);
                            assetToggle.setText(launcherText(expanded
                                    ? "OCULTAR RECURSOS  ▴"
                                    : "VER RECURSOS (") + (expanded ? "" : validAssetTotal + ")  ▾"));
                        });

                        TextView hashStatus = createPanelText(
                                "Las huellas SHA-256 son fingerprints locales; no existe un hash de origen firmado para compararlas.",
                                9, Color.LTGRAY);
                        hashStatus.setTypeface(catalogRegularTypeface);
                        hashStatus.setPadding(dp(2), dp(5), dp(2), dp(2));
                        card.addView(hashStatus, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
                        TextView hashButton = createPanelText("CALCULAR HUELLAS SHA-256", 11, HIGHLIGHT_COLOR);
                        hashButton.setGravity(Gravity.CENTER);
                        hashButton.setPadding(dp(8), dp(8), dp(8), dp(8));
                        hashButton.setFocusable(true);
                        hashButton.setClickable(true);
                        card.addView(hashButton, new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38)));
                        hashButton.setOnClickListener(v -> {
                            if (packageDirectory.isEmpty()) {
                                hashStatus.setText(launcherText("No se recibió la ruta del paquete."));
                                return;
                            }
                            if (integrityOperationRunning[0]) return;
                            integrityOperationRunning[0] = true;
                            hashButton.setEnabled(false);
                            if (baselineButtonRef[0] != null) baselineButtonRef[0].setEnabled(false);
                            hashButton.setText(launcherText("CALCULANDO SHA-256..."));
                            hashStatus.setText(launcherText("Leyendo recursos en segundo plano. Los archivos no se modifican."));
                            new Thread(() -> {
                                byte[] readBuffer = new byte[64 * 1024];
                                String[] hashes = new String[packageAssets.size()];
                                String hashFailureMessage = null;
                                for (int assetIndex = 0; assetIndex < packageAssets.size(); assetIndex++) {
                                    CharacterAssetMetadata asset = packageAssets.get(assetIndex);
                                    if (integrityCancelled.get()) return;
                                    hashes[assetIndex] = CharacterIntegrityService.sha256PackageAsset(packageDirectory,
                                            asset.path, asset.sizeBytes,
                                            integrityCancelled, readBuffer);
                                    if (integrityCancelled.get()) return;
                                    if (hashes[assetIndex] == null) {
                                        hashFailureMessage = "Uno o más recursos cambiaron, faltan o no pudieron leerse.";
                                    }
                                }
                                final String hashFailure = hashFailureMessage;
                                runOnUiThread(() -> {
                                    if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                                            || activeSidePanel != panelRoot || card.getParent() != results) return;
                                    integrityOperationRunning[0] = false;
                                    hashButton.setEnabled(true);
                                    if (baselineButtonRef[0] != null) {
                                        baselineButtonRef[0].setEnabled(true);
                                        baselineButtonRef[0].setText(launcherText("CREAR / COMPARAR REFERENCIA LOCAL"));
                                    }
                                    calculatedHashes[0] = hashes;
                                    if (assetsRendered[0]) {
                                        int childIndex = 0;
                                        for (int assetIndex = 0; assetIndex < packageAssets.size(); assetIndex++) {
                                            CharacterAssetMetadata asset = packageAssets.get(assetIndex);
                                            String path = asset.path;
                                            long bytes = asset.sizeBytes;
                                            TextView assetText = (TextView) assetList.getChildAt(childIndex++);
                                            String digest = assetIndex < hashes.length ? hashes[assetIndex] : null;
                                            assetText.setText(path + "\n" + bytes + " " + launcherText("bytes")
                                                    + (digest == null ? " · " + launcherText("SHA-256 no disponible")
                                                            : "\nSHA-256: " + digest));
                                        }
                                    }
                                    hashStatus.setText(launcherText(hashFailure == null
                                            ? "Huellas calculadas. Compáralas con una referencia confiable para detectar cambios."
                                            : hashFailure));
                                    hashButton.setText(launcherText("RECALCULAR HUELLAS SHA-256"));
                                });
                            }, "DragonLR-Character-SHA256").start();
                        });

                        TextView baselineButton = createPanelText(
                                "CREAR / COMPARAR REFERENCIA LOCAL", 11, HIGHLIGHT_COLOR);
                        baselineButton.setGravity(Gravity.CENTER);
                        baselineButton.setPadding(dp(8), dp(8), dp(8), dp(8));
                        baselineButton.setFocusable(true);
                        baselineButton.setClickable(true);
                        LinearLayout.LayoutParams baselineParams = new LinearLayout.LayoutParams(
                                LinearLayout.LayoutParams.MATCH_PARENT, dp(38));
                        baselineParams.topMargin = dp(4);
                        card.addView(baselineButton, baselineParams);
                        baselineButtonRef[0] = baselineButton;
                        baselineButton.setOnClickListener(v -> {
                            if (packageDirectory.isEmpty() || packageAssets.size() != declaredAssetCount) {
                                hashStatus.setText(launcherText("No se puede crear una referencia con recursos incompletos."));
                                return;
                            }
                            if (integrityOperationRunning[0]) return;
                            integrityOperationRunning[0] = true;
                            baselineButton.setEnabled(false);
                            hashButton.setEnabled(false);
                            baselineButton.setText(launcherText("COMPROBANDO ARCHIVOS..."));
                            new Thread(() -> {
                                byte[] readBuffer = new byte[64 * 1024];
                                String[] assetHashes = new String[packageAssets.size()];
                                String baselineFailureMessage = null;
                                for (int assetIndex = 0; assetIndex < packageAssets.size(); assetIndex++) {
                                    CharacterAssetMetadata asset = packageAssets.get(assetIndex);
                                    if (integrityCancelled.get()) return;
                                    String relativePath = asset.path;
                                    long sizeBytes = asset.sizeBytes;
                                    String digest = CharacterIntegrityService.sha256PackageAsset(packageDirectory,
                                            relativePath, sizeBytes, integrityCancelled, readBuffer);
                                    if (integrityCancelled.get()) return;
                                    if (digest == null) {
                                        baselineFailureMessage = "Un recurso falta, cambió de tamaño o no pudo leerse.";
                                        break;
                                    }
                                    assetHashes[assetIndex] = digest;
                                }
                                if (integrityCancelled.get()) return;
                                CharacterIntegritySnapshot.Result builtSnapshot =
                                        CharacterIntegritySnapshot.create(packageId, version, packageAssets, assetHashes);
                                if (baselineFailureMessage == null) baselineFailureMessage = builtSnapshot.error;
                                final String problem = baselineFailureMessage;
                                final String snapshot = builtSnapshot.json;
                                final String prefKey = CharacterIntegrityService.characterBaselineKey(packageDirectory, packageId, version);
                                JSONObject previous = CharacterIntegrityStore.loadBaseline(
                                        getSharedPreferences("dragonlr_character_integrity", MODE_PRIVATE), prefKey);
                                final JSONObject oldBaseline = previous;
                                runOnUiThread(() -> {
                                    if (isFinishing() || isDestroyed() || menuScreen != 5 || activePanel != 7
                                            || activeSidePanel != panelRoot || card.getParent() != results) return;
                                    integrityOperationRunning[0] = false;
                                    baselineButton.setEnabled(true);
                                    hashButton.setEnabled(true);
                                    baselineButton.setText(launcherText("CREAR / COMPARAR REFERENCIA LOCAL"));
                                    if (problem != null) {
                                        hashStatus.setText(launcherText(problem));
                                        return;
                                    }
                                    if (oldBaseline == null) {
                                        new AlertDialog.Builder(LauncherActivity.this)
                                                .setTitle(launcherText("Crear referencia local"))
                                                .setMessage(launcherText("Se guardarán las huellas actuales de este paquete en los datos privados de la aplicación. Esta referencia representa tu aceptación local; no es una firma oficial ni demuestra el origen del paquete."))
                                                .setNegativeButton(launcherText("Cancelar"), (dialog, which) ->
                                                        hashStatus.setText(launcherText("No se guardó ninguna referencia.")))
                                                .setPositiveButton(launcherText("Guardar"), (dialog, which) -> {
                                                    // The dialog can outlive the catalog card that created it.
                                                    // Never persist a baseline after that card's work was cancelled.
                                                    if (integrityCancelled.get() || isFinishing() || isDestroyed()
                                                            || menuScreen != 5 || activePanel != 7
                                                            || activeSidePanel != panelRoot || card.getParent() != results) {
                                                        return;
                                                    }
                                                    CharacterIntegrityStore.saveBaseline(
                                                            getSharedPreferences("dragonlr_character_integrity", MODE_PRIVATE),
                                                            prefKey, snapshot);
                                                    hashStatus.setText(launcherText("Referencia local guardada para la versión ") + version + ".");
                                                }).show();
                                        return;
                                    }
                                    int changed = CharacterIntegrityStore.compareBaseline(
                                            oldBaseline, snapshot, packageId, version);
                                    if (changed < 0) {
                                        hashStatus.setText(launcherText("La referencia guardada no coincide con esta versión o estructura. No se comparó."));
                                        return;
                                    }
                                    hashStatus.setText(changed == 0
                                            ? launcherText("Sin diferencias respecto a la referencia local guardada.")
                                            : launcherText(String.valueOf(changed))
                                                    + launcherText(" recurso(s) difieren de la referencia local. Revisa el paquete antes de aceptarlo."));
                                });
                            }, "DragonLR-Character-Integrity").start();
                        });

                        if (packageAssets.size() != declaredAssetCount) {
                            addSettingNote(card, "Aviso: no todos los recursos declarados pudieron revalidarse. Actualiza el catálogo y revisa el paquete.");
                        }
                    }
                } catch (org.json.JSONException error) {
                    status.setText(launcherText("El catálogo recibido no tiene un formato válido."));
                }
            });
        }, "DragonLR-Character-Catalog").start();
    }

    private void addModImportActions(LinearLayout content, int section) {
        // Ambas modalidades están disponibles en todas las categorías:
        // archivos sueltos o una carpeta raíz con toda su estructura.
        if (section == 7) {
            addImportAction(content, "AÑADIR PAQUETE (.PAK)", () -> openModFilePicker(section));
            addImportAction(content, "AÑADIR PAQUETE (CARPETA RAÍZ)", () -> openModFolderPicker(section));
            addSettingNote(content, "Se aceptan .pak basados en ZIP que contengan character.json y sus recursos, o la carpeta raíz del personaje.");
            addSettingNote(content, "Los .pak propietarios de otros motores/juegos requieren un extractor específico.");
        } else {
            addImportAction(content, "AÑADIR ARCHIVO(S)", () -> openModFilePicker(section));
            addImportAction(content, "AÑADIR CARPETA COMPLETA", () -> openModFolderPicker(section));
            if (section == 1) addSettingNote(content, "Para un Mod Lua completo, selecciona la carpeta raíz que contiene mod.lua. También puedes añadir archivos .lua individuales.");
            else addSettingNote(content, "Puedes importar archivos individuales o seleccionar la carpeta raíz del mod para conservar su estructura interna.");
        }
    }

    private void addImportAction(LinearLayout content, String label, Runnable action) {
        TextView button = createPanelText(label, 13, HIGHLIGHT_COLOR);
        button.setGravity(Gravity.CENTER);
        button.setPadding(dp(12), dp(10), dp(12), dp(10));
        button.setBackground(panelBackground(Color.argb(190, 28, 31, 40), 7));
        button.setFocusable(true);
        button.setClickable(true);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.bottomMargin = dp(8);
        content.addView(button, params);
        button.setOnClickListener(v -> action.run());
    }

    private void openModFilePicker(int section) {
        pendingModSection = section;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("*/*");
        picker.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_MOD_FILES);
    }

    private void openModFolderPicker(int section) {
        pendingModSection = section;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_MOD_FOLDER);
    }

    private File modImportDirectory(int section) {
        ModType type = ModType.of(section);
        if (type == null) return null;
        switch (type.root) {
            case STAGES: return stagesDirectory();
            case SONGS: return songsDirectory();
            case MODS: return sharedModsDirectory();
            default:
                File mods = sharedModsDirectory();
                if (mods == null) return null;
                return new File(mods, type.root == ModType.Root.CHARACTERS ? "characters" : "Extra");
        }
    }

    private String modSectionName(int section) {
        ModType type = ModType.of(section);
        return type != null ? type.label : "Mods";
    }

    private static boolean isAllowedModFile(String name, int section) {
        ModType type = ModType.of(section);
        return type != null && type.accepts(name);
    }

    private File uniqueDestination(File directory, String name) throws java.io.IOException {
        return ModFileStore.uniqueDestination(directory, name);
    }

    private static void postModImportResult(WeakReference<LauncherActivity> activityRef, int section,
                                     int importedCount, String errorText, boolean folderImport) {
        boolean failed = errorText != null && !errorText.isEmpty();
        if (failed) {
            DiagnosticsManager.record("Error al importar mods (sección " + section + ", "
                    + importedCount + " archivo(s) importado(s)): " + errorText);
        }
        LauncherActivity activity = activityRef.get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return;
        activity.runOnUiThread(() -> {
            LauncherActivity current = activityRef.get();
            if (current == null || current.isFinishing() || current.isDestroyed()) return;
            if (importedCount > 0) {
                String source = folderImport ? current.launcherText(" desde la carpeta.") : ".";
                if (failed) source += current.launcherText(" La importación se detuvo: ") + current.launcherText(errorText);
                Toast.makeText(current, importedCount + current.launcherText(" archivo(s) importado(s)") + source,
                        Toast.LENGTH_LONG).show();
            } else {
                String message = errorText;
                if (message == null || message.isEmpty()) {
                    message = folderImport ? "No se pudo importar la carpeta."
                            : "No se encontraron archivos compatibles para esta sección.";
                } else if (!folderImport) {
                    message = current.launcherText("Error al importar: ") + current.launcherText(message);
                }
                Toast.makeText(current, current.launcherText(message), Toast.LENGTH_LONG).show();
            }
            if (current.menuScreen == 5) current.showModsPanel(section);
        });
    }


    private static void startModImportWorker(Runnable task, String threadName,
                                             WeakReference<LauncherActivity> activityRef,
                                             int section, boolean folderImport) {
        try {
            Thread worker = new Thread(task, threadName);
            worker.start();
        } catch (RuntimeException error) {
            postModImportResult(activityRef, section, 0,
                    "No se pudo iniciar la importación. Inténtalo de nuevo.", folderImport);
        }
    }

    private void importSelectedModFiles(List<Uri> uris, int section) {
        File destination = modImportDirectory(section);
        if (destination == null) {
            Toast.makeText(this, launcherText("No se pudo determinar la carpeta de destino."), Toast.LENGTH_LONG).show();
            return;
        }
        final List<Uri> selectedUris = new ArrayList<>(uris);
        final android.content.Context appContext = getApplicationContext();
        final android.content.ContentResolver resolver = appContext.getContentResolver();
        final File cacheDirectory = appContext.getCacheDir();
        final WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);
        Toast.makeText(this, launcherText("Importando ") + launcherText(modSectionName(section)) + "...", Toast.LENGTH_SHORT).show();
        startModImportWorker(() -> {
            int imported = 0;
            String failure = null;
            try {
                synchronized (ModFileStore.class) {
                if (!destination.exists() && !destination.mkdirs()) {
                    throw new java.io.IOException("No se pudo crear la carpeta de destino.");
                }
                ModFileStore.removeAbandonedStaging(destination);
                ModFileStore.ImportBudget importBudget = new ModFileStore.ImportBudget();
                for (Uri uri : selectedUris) {
                    String sourceName = queryDisplayName(resolver, uri);
                    String name = AndroidSongImportService.normalizeName(resolver, uri, sourceName, section);
                    if (section == 7 && name.toLowerCase(java.util.Locale.ROOT).endsWith(".pak")) {
                        ModPakImportService.importCharacter(resolver, uri, name, destination, importBudget);
                        imported++;
                        continue;
                    }
                    if (!isAllowedModFile(name, section)) continue;
                    if (section == 6) {
                        AndroidSongImportService.importSong(resolver, cacheDirectory, uri, name, destination, importBudget);
                        imported++;
                        continue;
                    }
                    if (section == 1) {
                        String modName = name.substring(0, name.length() - 4);
                        File modFolder = ModFileStore.uniqueDestination(destination, modName);
                        File staging = ModFileStore.createUniqueDirectory(destination, ".lua-import-");
                        try {
                            try (InputStream input = resolver.openInputStream(uri)) {
                                if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                                ModFileStore.copyStream(input, new File(staging, "mod.lua"), new byte[65536], importBudget);
                            }
                            if (modFolder.exists() || !staging.renameTo(modFolder)) {
                                throw new java.io.IOException("No se pudo publicar el Mod Lua importado.");
                            }
                        } finally {
                            ModFileStore.deleteRecursively(staging);
                        }
                    } else {
                        File outputFile = ModFileStore.uniqueDestination(destination, name);
                        try (InputStream input = resolver.openInputStream(uri)) {
                            if (input == null) throw new java.io.IOException("No se pudo leer " + name);
                            ModFileStore.copyStream(input, outputFile, new byte[65536], importBudget);
                        }
                    }
                    imported++;
                }
                }
            } catch (Exception error) {
                failure = error.getMessage() == null ? "Error de lectura." : error.getMessage();
            }
            postModImportResult(activityRef, section, imported, failure, false);
        }, "DragonLR-Mod-File-Import", activityRef, section, false);
    }

    private static String queryDisplayName(android.content.ContentResolver resolver, Uri uri) {
        String name = null;
        try (Cursor cursor = resolver.query(uri,
                new String[] { android.provider.OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (index >= 0) name = cursor.getString(index);
            }
        } catch (Exception ignored) { }
        return name == null || name.trim().isEmpty() ? "mod-importado" : name;
    }

    private void importModFolder(Uri treeUri, int section) {
        File destination = modImportDirectory(section);
        if (destination == null) {
            Toast.makeText(this, launcherText("No se pudo determinar la carpeta de destino."), Toast.LENGTH_LONG).show();
            return;
        }
        final android.content.Context appContext = getApplicationContext();
        final android.content.ContentResolver resolver = appContext.getContentResolver();
        final File cacheDirectory = appContext.getCacheDir();
        final WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);
        Toast.makeText(this, launcherText("Importando carpeta de ") + launcherText(modSectionName(section)) + "...", Toast.LENGTH_SHORT).show();
        startModImportWorker(() -> {
            int count = 0;
            String failure = null;
            try {
                count = ModSafImportService.importFolder(resolver, treeUri, destination, section,
                        (uri, name, selectedSection) ->
                                AndroidSongImportService.normalizeName(resolver, uri, name, selectedSection),
                        (uri, name, target, budget) ->
                                AndroidSongImportService.importSong(resolver, cacheDirectory, uri, name, target, budget));
            } catch (ModSafImportService.ImportException error) {
                count = error.importedCount;
                failure = error.getMessage();
            } catch (Exception error) {
                failure = error.getMessage() == null ? "Error al leer la carpeta." : error.getMessage();
            }
            postModImportResult(activityRef, section, count, failure, true);
        }, "DragonLR-Mod-Folder-Import", activityRef, section, true);
    }

    private File stagesDirectory() {
        File nearby = storagePaths().externalStagesDirectory();
        if (nearby != null && nearby.isDirectory()) return nearby;
        return storagePaths().legacyExternalStagesDirectory();
    }

    private File disabledModsDirectory(int section) {
        File root = storagePaths().externalFilesDirectory();
        if (root == null) return null;
        ModType type = ModType.of(section);
        if (type == null || type.disabledFolder == null) return null;
        return new File(new File(root, ".dragonlr-disabled"), type.disabledFolder);
    }

    private boolean isLuaModEnabled(String folder) {
        File root = storagePaths().externalFilesDirectory();
        if (root == null) return false;
        File settings = new File(root, "bt3_mods.txt");
        if (!settings.isFile()) return false;
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                if (equals > 0 && line.substring(0, equals).trim().equals(folder)) {
                    return Double.parseDouble(line.substring(equals + 1).trim()) != 0.0;
                }
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo leer el estado del Mod Lua: " + error.getMessage());
        }
        return false;
    }

    private void writeLuaModEnabled(String folder, boolean enabled) throws Exception {
        if (folder == null || folder.isEmpty() || folder.indexOf('=') >= 0
                || folder.indexOf('\n') >= 0 || folder.indexOf('\r') >= 0) {
            throw new java.io.IOException("El nombre de este Mod Lua no es compatible con la configuración del motor.");
        }
        File root = storagePaths().externalFilesDirectory();
        if (root == null) throw new java.io.IOException("No se puede acceder al almacenamiento de la app.");
        File settings = new File(root, "bt3_mods.txt");
        List<String> lines = new ArrayList<>();
        boolean replaced = false;
        if (settings.isFile()) {
            try (BufferedReader reader = new BufferedReader(
                    new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
                String line;
                while ((line = reader.readLine()) != null) {
                    int equals = line.indexOf('=');
                    String key = equals > 0 ? line.substring(0, equals).trim() : "";
                    if (key.equals(folder)) {
                        if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
                        replaced = true;
                    } else {
                        lines.add(line);
                    }
                }
            }
        }
        if (!replaced) lines.add(folder + "=" + (enabled ? "1" : "0"));
        AtomicFile atomic = new AtomicFile(settings);
        FileOutputStream output = null;
        try {
            output = atomic.startWrite();
            OutputStreamWriter writer = new OutputStreamWriter(output, "UTF-8");
            for (String line : lines) {
                writer.write(line);
                writer.write("\n");
            }
            writer.flush();
            atomic.finishWrite(output);
        } catch (Exception error) {
            if (output != null) atomic.failWrite(output);
            throw error;
        }
    }

    private void removeLuaModSettings(String folder) {
        File root = storagePaths().externalFilesDirectory();
        if (root == null) return;
        File settings = new File(root, "bt3_mods.txt");
        if (!settings.isFile()) return;
        List<String> lines = new ArrayList<>();
        try (BufferedReader reader = new BufferedReader(
                new InputStreamReader(new FileInputStream(settings), "UTF-8"))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                String key = equals > 0 ? line.substring(0, equals).trim() : "";
                if (!key.equals(folder) && !key.startsWith(folder + ".")) lines.add(line);
            }
            AtomicFile atomic = new AtomicFile(settings);
            FileOutputStream output = atomic.startWrite();
            try {
                OutputStreamWriter writer = new OutputStreamWriter(output, "UTF-8");
                for (String settingLine : lines) {
                    writer.write(settingLine);
                    writer.write("\n");
                }
                writer.flush();
                atomic.finishWrite(output);
            } catch (Exception error) {
                atomic.failWrite(output);
                throw error;
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudo limpiar la configuración del Mod Lua: " + error.getMessage());
        }
    }

    private File resolveManagedPath(File base, String relative) throws Exception {
        if (base == null || relative == null || relative.isEmpty()) {
            throw new java.io.IOException("Ruta de mod no válida.");
        }
        File canonicalBase = base.getCanonicalFile();
        File target = new File(canonicalBase, relative).getCanonicalFile();
        String prefix = canonicalBase.getPath() + File.separator;
        if (!target.getPath().startsWith(prefix)) {
            throw new java.io.IOException("La ruta del mod sale de su carpeta permitida.");
        }
        return target;
    }

    private void toggleManagedFile(int section, String relative, boolean currentlyActive) {
        File activeRoot = modImportDirectory(section);
        File disabledRoot = disabledModsDirectory(section);
        try {
            File from = resolveManagedPath(currentlyActive ? activeRoot : disabledRoot, relative);
            File to = resolveManagedPath(currentlyActive ? disabledRoot : activeRoot, relative);
            if (!from.exists()) throw new java.io.IOException("El archivo ya no existe.");
            if (to.exists()) throw new java.io.IOException("Ya existe un archivo con ese nombre en el destino.");
            File parent = to.getParentFile();
            if (parent != null && !parent.isDirectory() && !parent.mkdirs()) {
                throw new java.io.IOException("No se pudo preparar la carpeta de destino.");
            }
            if (!from.renameTo(to)) throw new java.io.IOException("Android no pudo mover el archivo.");
            Toast.makeText(this, launcherText(currentlyActive ? "Contenido desactivado." : "Contenido activado."),
                    Toast.LENGTH_SHORT).show();
            showModsPanel(section);
        } catch (Exception error) {
            Toast.makeText(this, launcherText("No se pudo cambiar el estado: ") + launcherText(error.getMessage()),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void confirmDeleteManaged(int section, File target, String label, String luaFolder) {
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Eliminar contenido"))
                .setNegativeButton(launcherText("CANCELAR"), null)
                .setPositiveButton(launcherText("ELIMINAR"), (dialog, which) -> {
                    try {
                        File allowedRoot = modImportDirectory(section);
                        File disabledRoot = disabledModsDirectory(section);
                        String allowed = target.getCanonicalPath();
                        if (allowedRoot == null || disabledRoot == null) {
                            throw new java.io.IOException("No se puede acceder a la carpeta de mods.");
                        }
                        String activePrefix = allowedRoot.getCanonicalPath() + File.separator;
                        String disabledPrefix = disabledRoot.getCanonicalPath() + File.separator;
                        if (!allowed.startsWith(activePrefix) && !allowed.startsWith(disabledPrefix)) {
                            throw new java.io.IOException("La ruta no pertenece a la biblioteca de mods.");
                        }
                        deleteRecursively(target);
                        if (target.exists()) throw new java.io.IOException("No se pudo eliminar el contenido.");
                        if (luaFolder != null) removeLuaModSettings(luaFolder);
                        Toast.makeText(this, launcherText("Contenido eliminado."), Toast.LENGTH_SHORT).show();
                        showModsPanel(section);
                    } catch (Exception error) {
                        Toast.makeText(this, launcherText("No se pudo eliminar: ") + launcherText(error.getMessage()),
                                Toast.LENGTH_LONG).show();
                    }
                }).show();
    }

    private void addManagedRow(LinearLayout content, String label, String action,
                               Runnable onAction, Runnable onDelete) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(4), dp(5), dp(4), dp(5));
        TextView name = createPanelText(label, 10, NORMAL_COLOR);
        name.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        name.setMaxLines(3);
        row.addView(name, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        TextView toggle = createPanelText(action, 10, HIGHLIGHT_COLOR);
        toggle.setGravity(Gravity.CENTER);
        toggle.setPadding(dp(7), dp(7), dp(7), dp(7));
        toggle.setFocusable(true);
        toggle.setClickable(true);
        toggle.setOnClickListener(v -> onAction.run());
        row.addView(toggle, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        TextView remove = createPanelText("ELIMINAR", 10, Color.rgb(255, 120, 120));
        remove.setGravity(Gravity.CENTER);
        remove.setPadding(dp(7), dp(7), dp(3), dp(7));
        remove.setFocusable(true);
        remove.setClickable(true);
        remove.setOnClickListener(v -> onDelete.run());
        row.addView(remove, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        content.addView(row, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
    }

    private void addLuaMods(LinearLayout content, File directory) {
        if (directory == null || !directory.isDirectory()) {
            addSettingNote(content, "Todavía no hay carpetas de Mods Lua instaladas.");
            return;
        }
        File[] entries = directory.listFiles();
        if (entries == null) {
            addSettingNote(content, "No se pudo leer la carpeta de Mods Lua.");
            return;
        }
        java.util.Arrays.sort(entries, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        int count = 0;
        for (File entry : entries) {
            if (entry.isDirectory() && new File(entry, "mod.lua").isFile()) {
                String folder = entry.getName();
                boolean enabled = isLuaModEnabled(folder);
                addManagedRow(content, folder, enabled ? "DESACTIVAR" : "ACTIVAR",
                        () -> {
                            try {
                                writeLuaModEnabled(folder, !enabled);
                                Toast.makeText(this, launcherText(enabled ? "Mod Lua desactivado." : "Mod Lua activado para el próximo inicio."),
                                        Toast.LENGTH_LONG).show();
                                showModsPanel(1);
                            } catch (Exception error) {
                                Toast.makeText(this, launcherText("No se pudo cambiar el estado: ") + launcherText(error.getMessage()),
                                        Toast.LENGTH_LONG).show();
                            }
                        },
                        () -> confirmDeleteManaged(1, entry, folder, folder));
                count++;
                if (count >= 100) break;
            }
        }
        if (count == 0) addSettingNote(content, "Todavía no hay Mods Lua instalados.");
        else if (count >= 100) addSettingNote(content, "Se muestran los primeros 100 mods.");
    }


    private void addStageFiles(LinearLayout content, File directory) {
        addSettingNote(content, "ACTIVOS");
        int count = addManagedFilesFromDirectory(content, directory, 5, false);
        addSettingNote(content, "DESACTIVADOS");
        count += addManagedFilesFromDirectory(content, disabledModsDirectory(5), 5, true);
        if (count == 0) addSettingNote(content, "Todavía no hay escenarios añadidos.");
        File manifest = directory == null ? null : new File(directory, "maps.txt");
        if (manifest != null && manifest.isFile()) addSettingNote(content, "Manifiesto detectado: maps.txt");
    }

    private int addManagedFilesFromDirectory(LinearLayout content, File base, int section, boolean disabled) {
        if (base == null || !base.isDirectory()) return 0;
        List<String> files = new ArrayList<>();
        collectManagedFiles(base, base, files, section, 0);
        int shown = 0;
        for (String relative : files) {
            try {
                File entry = resolveManagedPath(base, relative);
                addManagedRow(content, relative, disabled ? "ACTIVAR" : "DESACTIVAR",
                        () -> toggleManagedFile(section, relative, !disabled),
                        () -> confirmDeleteManaged(section, entry, relative, null));
                shown++;
                if (shown >= 100) break;
            } catch (Exception error) {
                DiagnosticsManager.record("Se omitió una ruta de mod no válida: " + error.getMessage());
            }
        }
        if (shown >= 100) addSettingNote(content, "Se muestran los primeros 100 archivos.");
        return shown;
    }

    private void addExistingFiles(LinearLayout content, File directory, int section) {
        String empty = section == 6 ? "Todavía no hay canciones añadidas."
                : "Todavía no hay archivos de reemplazo instalados.";
        addSettingNote(content, "ACTIVOS");
        int count = addManagedFilesFromDirectory(content, directory, section, false);
        addSettingNote(content, "DESACTIVADOS");
        count += addManagedFilesFromDirectory(content, disabledModsDirectory(section), section, true);
        if (count == 0) addSettingNote(content, empty);
    }

    private void collectManagedFiles(File base, File current, List<String> files,
                                     int section, int depth) {
        if (depth > 12 || files.size() >= 100) return;
        File[] entries = current.listFiles();
        if (entries == null) return;
        java.util.Arrays.sort(entries, (a, b) -> a.getName().compareToIgnoreCase(b.getName()));
        for (File entry : entries) {
            if (files.size() >= 100) return;
            if (entry.isDirectory()) {
                if (section >= 2 && section <= 4
                        && new File(entry, "mod.lua").isFile()) continue;
                if (section == 5) continue; // The stage loader scans .unk files at the root.                collectManagedFiles(base, entry, files, section, depth + 1);
            } else if (entry.isFile()) {
                String lower = entry.getName().toLowerCase(java.util.Locale.ROOT);
                boolean accepted = section >= 2 && section <= 4
                        || section == 5 && lower.endsWith(".unk")
                        || section == 6 && isSupportedSong(lower);
                if (accepted) {
                    String relative = base.toURI().relativize(entry.toURI()).getPath();
                    files.add(relative.isEmpty() ? entry.getName() : relative);
                }
            }
        }
    }

    private static boolean isSupportedSong(String name) {
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        return lower.endsWith(".mp3") || lower.endsWith(".wav")
                || lower.endsWith(".flac") || lower.endsWith(".adx");
    }

    private void showEmpezarMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Jugar", true);
        addMenuOption(currentMenuColumn, "Biblioteca", true);
        addMenuOption(currentMenuColumn, "Gameplay", true);
        addMenuOption(currentMenuColumn, "Misc", true);
        currentMenuRoot = root;
        menuScreen = 2;
        activePanel = 0;
        activeSidePanel = null;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private GradientDrawable panelBackground(int color, float radius) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        drawable.setStroke(dp(1), Color.argb(105, 255, 255, 255));
        return drawable;
    }

    private GradientDrawable sidePanelFrameBackground() {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(Color.argb(226, 8, 10, 17));
        drawable.setCornerRadius(dp(16));
        drawable.setStroke(dp(1), Color.argb(150, 255, 190, 65));
        return drawable;
    }

    private TextView createPanelText(String value, int size, int color) {
        TextView text = new TextView(this);
        text.setText(launcherText(value));
        text.setTextColor(color);
        text.setTextSize(size);
        text.setTypeface(launcherTypeface);
        text.setLetterSpacing(0.025f);
        text.setGravity(Gravity.CENTER_VERTICAL);
        return text;
    }

    private void addPanelAction(LinearLayout content, String label, boolean enabled, Runnable callback) {
        TextView action = createPanelText(launcherPanelLabel(label), 15, enabled ? NORMAL_COLOR : DISABLED_COLOR);
        // Keep the large green settings panel's original vertical text alignment.
        action.setGravity(Gravity.CENTER_VERTICAL);
        action.setPadding(dp(16), dp(8), dp(16), dp(8));
        action.setMinHeight(dp(48));
        action.setBackgroundColor(Color.TRANSPARENT);
        action.setEnabled(enabled);
        action.setFocusable(enabled);
        action.setClickable(enabled);
        if (enabled) {
            action.setOnTouchListener((view, event) -> {
                switch (event.getActionMasked()) {
                    case MotionEvent.ACTION_DOWN:
                        action.setShadowLayer(dp(9), 0, 0, Color.rgb(255, 183, 35));

                        break;
                    case MotionEvent.ACTION_UP:
                    case MotionEvent.ACTION_CANCEL:
                        action.setShadowLayer(0, 0, 0, Color.TRANSPARENT);

                        break;
                }
                return false;
            });
        }
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(10);
        content.addView(action, params);
        if (enabled && callback != null) {
            action.setOnClickListener(v -> callback.run());
        }
    }

    private void showSidePanel(int panel) {
        if (transitioning || (menuScreen != 2 && menuScreen != 3) || panel < 1 || panel > 9) return;
        if (activePanel == panel && activeSidePanel != null) return;
        if (activeSidePanel != null) {
            currentMenuRoot.removeView(activeSidePanel);
        }

        activePanel = panel;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackgroundColor(Color.TRANSPARENT);
        panelRoot.setElevation(dp(8));
        // Match the same artwork-relative bounds used by every launcher panel.
        panelRoot.setLayoutParams(sidePanelLayoutParams());

        ScrollView panelScroll = new ScrollView(this);
        panelScroll.setFillViewport(false);
        panelScroll.setClipToPadding(false);
        panelScroll.setVerticalScrollBarEnabled(true);
        panelScroll.setOverScrollMode(View.OVER_SCROLL_IF_CONTENT_SCROLLS);

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.TOP);
        content.setPadding(dp(8), dp(10), dp(8), dp(8));
        panelScroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(panelScroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        String panelTitle = panel == 1 ? "JUGAR" : panel == 2 ? "BIBLIOTECA" : panel == 3 ? "INFO" : panel == 4 ? "DEBUG" : panel == 5 ? "HISTORIAL" : panel == 7 ? "DIAGNÓSTICO" : panel == 8 ? "EXPERIMENTAL" : panel == 9 ? "PERSONAJES" : "MISC";
        TextView title = createPanelText(panelTitle, 23, HIGHLIGHT_COLOR);
        content.addView(title, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));

        TextView subtitle = createPanelText(
                panel == 1
                        ? "Inicia Budokai Tenkaichi 3 con la ISO seleccionada."
                        : panel == 2
                        ? "Administra las imágenes ISO de tu biblioteca."
                        : panel == 3
                        ? "Información técnica del dispositivo."
                        : panel == 4
                        ? "Diagnóstico y métricas disponibles."
                        : panel == 5
                        ? "Registros de sesiones y errores guardados."
                        : panel == 8
                        ? "Opciones en prueba para mejorar el rendimiento. Pueden cambiar un poco la imagen o fallar en algunos equipos: compáralas y desactívalas si algo se ve mal."
                        : panel == 9
                        ? "Herramientas para estudiar y preparar personajes con los archivos de tu propio juego."
                        : panel == 7
                        ? "Opciones para hacer pruebas y enviar registros. Escriben en el registro del juego; no cambian cómo se ve ni cómo se juega."
                        : "Ajustes de inicio compartidos con el motor y el menú del juego.",
                12, Color.rgb(210, 210, 210));
        subtitle.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        subtitle.setLetterSpacing(0.01f);
        LinearLayout.LayoutParams subtitleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        subtitleParams.topMargin = dp(5);
        content.addView(subtitle, subtitleParams);

        if (panel == 1) {
            addPanelAction(content, "JUGAR", true, this::launchSelectedGame);
            TextView note = createPanelText(
                    "La partida utilizará la instalación que esté seleccionada en Biblioteca.",
                    11, Color.LTGRAY);
            note.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            LinearLayout.LayoutParams noteParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            noteParams.topMargin = dp(14);
            content.addView(note, noteParams);
        } else if (panel == 2) {
            addPanelAction(content, "IMPORTAR ISO", true, this::openIsoPicker);
            addIsoIdentificationSwitch(content);
            addSettingNote(content, "OFF: exige los SHA-1 exactos de la ISO original USA. ON: permite continuar con una ISO modificada si conserva una estructura PS2 válida. No omite las comprobaciones estructurales ni garantiza compatibilidad con todos los mods.");
            addTlotIdentificationSwitch(content);
            addSettingNote(content, "TLOT OFF: identificación estricta. TLOT ON: permite identificar la ISO The Legacy Of Tenkaichi con checksums modificados, manteniendo las comprobaciones estructurales de PS2.");

            TextView section = createPanelText("ISO IMPORTADAS", 14, HIGHLIGHT_COLOR);
            LinearLayout.LayoutParams sectionParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(42));
            sectionParams.topMargin = dp(18);
            content.addView(section, sectionParams);

            JSONArray entries = libraryCatalog().readEntries();
            if (entries.length() == 0) {
                TextView empty = createPanelText("Todavía no hay ISO en la biblioteca.", 12, Color.LTGRAY);
                empty.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
                empty.setGravity(Gravity.CENTER);
                empty.setPadding(dp(12), dp(18), dp(12), dp(18));
                empty.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
                content.addView(empty, new LinearLayout.LayoutParams(
                        LinearLayout.LayoutParams.MATCH_PARENT, dp(76)));
            } else {
                String selectedFolder = libraryStore().selectedFolder();
                for (int i = 0; i < entries.length(); i++) {
                    JSONObject entry = entries.optJSONObject(i);
                    if (entry == null) continue;
                    String name = entry.optString("name", "ISO");
                    String folder = entry.optString("folder", "");
                    boolean selected = folder.equals(selectedFolder);
                    addPanelAction(content, (selected ? "✓  " : "") + name
                            + (selected ? "  · SELECCIONADA" : ""), true,
                            () -> selectLibraryEntry(folder));
                    addPanelAction(content, "ELIMINAR ISO", true,
                            () -> confirmDeleteLibraryEntry(name, folder));
                }
            }

            TextView hint = createPanelText(
                    "Las ISO compatibles (USA: SLUS-21678) aparecerán aquí para que puedas elegir cuál utilizar.",
                    11, Color.LTGRAY);
            hint.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
            LinearLayout.LayoutParams hintParams = new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
            hintParams.topMargin = dp(12);
            content.addView(hint, hintParams);
        } else if (panel == 3) {
            addPanelAction(content, "COPIAR INFORMACION", true,
                    () -> copyText(launcherText("Información del dispositivo"), launcherTextLines(DiagnosticsManager.deviceInfo(this))));
            addPanelAction(content, "ACTUALIZAR INFORMACION", true,
                    () -> refreshSidePanel(3));
            TextView info = createPanelText(DiagnosticsManager.deviceInfo(this), 12, Color.LTGRAY);
            info.setTypeface(Typeface.create("monospace", Typeface.NORMAL));
            content.addView(info, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        } else if (panel == 4) {
            addPanelAction(content, "DIAGNOSTICO DEL JUEGO", true,
                    this::showDiagnosticReport);
            addPanelAction(content, "ACTUALIZAR DATOS", true,
                    () -> refreshSidePanel(4));
            addPanelAction(content, "ABRIR HISTORIAL", true,
                    () -> showSidePanel(5));
            TextView debug = createPanelText(buildDebugReport(),                    12, Color.LTGRAY);
            debug.setTypeface(Typeface.create("monospace", Typeface.NORMAL));
            content.addView(debug, new LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        } else if (panel == 5) {
            addPanelAction(content, "ACTUALIZAR HISTORIAL", true,
                    () -> refreshSidePanel(5));
            DiagnosticsManager.importNativeLog(this);
            File[] logs = DiagnosticsManager.listLogs(this);
            if (logs.length == 0) {
                TextView empty = createPanelText("Todavía no hay registros guardados.", 12, Color.LTGRAY);
                content.addView(empty);
            } else {
                for (File log : logs) {
                    String label = log.getName() + "  ·  "
                            + android.text.format.DateFormat.format("dd/MM/yyyy HH:mm", log.lastModified());
                    addPanelAction(content, label, true, () -> showLogActions(log));
                }
            }
        } else if (panel == 9) {
            addCharacterExtractor(content);
        } else if (panel == 8) {
            addSideEngineChoice(content, "Presupuesto de creación de texturas", "tex_create_experimental", 0, 8,
                    new int[] {0, 1}, new String[] {"Normal", "Experimental"});
            addSettingNote(content, "Solo Android. Se aplica al backend gráfico activo. Normal conserva el límite de 32 creaciones de texturas por frame. Experimental permite hasta 96, manteniendo el mismo límite de memoria de 16 MB por frame. Puede reducir los aplazamientos y los reemplazos blancos durante cargas intensas, pero también aumentar los picos de trabajo del controlador gráfico. Si aparecen tirones, errores gráficos o cierres, vuelve a Normal. Se aplica dinámicamente durante la ejecución.");
            addSideEngineToggle(content, "Omitir comparación de profundidad redundante (experimental)", "gpu_skip_always_depth", 0, 8);
            addSettingNote(content, "Solo Vulkan. Omite la comparación de profundidad cuando el estado es ALWAYS, el dibujo no escribe profundidad y no usa stencil. Es una operación redundante por definición; no modifica la profundidad almacenada ni el orden de dibujo. Puede no aportar FPS en GPU móviles basadas en tiles. Desactivado por defecto y requiere reiniciar.");
            addSideEngineToggle(content, "Índices VU de 16 bits (experimental)", "gpu_vu_index16", 0, 8);
            addSettingNote(content, "Solo funciona con Vulkan. Reduce a la mitad el tamaño de los índices transferidos cuando el frame tiene como máximo 65.536 vértices VU; requiere una conversión en CPU y podría no mejorar el rendimiento en todos los equipos. Si se supera ese límite, el motor vuelve automáticamente a índices de 32 bits. Desactivado por defecto y requiere reiniciar el juego.");
            addSideEngineChoice(content, "Cadena de brillo del juego (rendimiento)", "gpu_glare_chain", 1, 8,
                    new int[] {0, 1, 2}, new String[] {"Completa (original)", "Mínima (recomendada)", "A la mitad"});
            addSettingNote(content, "Solo Vulkan. El juego calcula un color medio de la escena con unos 14 pases minúsculos de 64x64; cada pase cuesta lo mismo a la GPU sin importar su tamaño. Esta opción recorta esa cadena (Mínima deja 3 pases, A la mitad deja la mitad). El color medio queda algo menos asentado, así que el brillo de las auras puede cambiar un poco: compara un combate con y sin ella. Se aplica al instante.");
            addSideEngineToggle(content, "Caché de destinos GS para VU0 (experimental)", "gpu_vu0_state_cache", 0, 8);
            addSettingNote(content, "Mantiene en caché hasta cuatro destinos GS usados recientemente por la preparación VU0. Cada acierto comprueba que la ranura siga apuntando al mismo framebuffer y actualiza su último uso; las asignaciones, liberaciones, generaciones y estados stale siguen pasando por la ruta original. Desactivado por defecto. Requiere reiniciar el juego.");
        } else if (panel == 7) {
            addSideEngineToggle(content, "Registrar estadísticas de rendimiento", "perf_log", 0, 7);
            addSettingNote(content, "Cada dos segundos escribe en el registro una línea por medida (busca \"perf:\"): duración del tick del juego, su trabajo propio, el fotograma del renderizador y el intervalo entre imágenes, con un pequeño histograma. Sirve para localizar tirones en combate y enviar registros; casi no consume. Se aplica al instante.");
            addSideEngineToggle(content, "Medir el tiempo de GPU", "gpu_time_probe", 0, 7);
            addSettingNote(content, "Un frame de cada 30 espera a que la GPU esté libre y mide su tiempo a solas, y lo escribe en el registro (gpu-alone). Provoca un tirón pequeño cada segundo; úsalo solo para enviar registros. En Vulkan, 10 frames después se mide otro con todos los recortes a 1 píxel (gpu-lab) para separar el coste de relleno del coste por draw, y otro sin ningún draw (gpu-lab-nodraw) para medir solo los pases, otro sin cargar ni guardar adjuntos (gpu-lab-nopass) otro sin repetir nada, solo las subidas (gpu-lab-uploads) y otro sin copias ni efectos (gpu-lab-nonative); también se mide el frame sin los personajes (gpu-lab-nofighters), sin el escenario (gpu-lab-nostage), sin sus abanicos (gpu-lab-nofans) y sin los dibujos planos (gpu-lab-no2d), que además se parten en los que leen un frame buffer (gpu-lab-nofbtex), los que cubren más de un cuarto de la imagen (gpu-lab-nobig) y los que van a otros buffers de trabajo (gpu-lab-nowork), para ver cuánto cuesta cada clase: esos frames se ven mal a propósito. Con OpenGL ES no hay tirón: se mide un frame de cada 4 con una consulta asíncrona de la GPU (gpu-gl), si el driver la ofrece.");
            addSettingNote(content, "Para comparar rendimiento: activa las estadísticas, juega un combate de un minuto y envía el registro desde Historial. Cambiar de ajuste con el juego en segundo plano se aplica en un segundo.");
        } else if (panel == 6) {
            addSettingNote(content, "Estos ajustes se guardan en bt3_settings.txt y se comparten con Misc dentro del juego. Se aplican al iniciar una partida.");
            addMiscEngineToggle(content, "Skip Logo", "skip_logos");
            addMiscEngineToggle(content, "Skip Video", "skip_intro");
            addMiscEngineToggle(content, "Skip Copyright", "skip_copyright");
        }

        if (content.getChildCount() > 0 && submenuArtworkView != null) {
            submenuArtworkView.setVisibility(View.VISIBLE);
        }
        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;

    }



    private static final String PREFS_GAME_SETTINGS = "dragonlr_game_settings";

    private File engineSettingsFile() {
        File root = storagePaths().externalFilesDirectory();
        return root == null ? null : new File(root, "bt3_settings.txt");
    }

    private Map<String, String> readEngineSettings() {
        Map<String, String> values = new LinkedHashMap<>();
        File file = engineSettingsFile();
        if (file == null || !file.isFile()) return values;
        try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.FileReader(file))) {
            String line;
            while ((line = reader.readLine()) != null) {
                int equals = line.indexOf('=');
                if (equals <= 0) continue;
                values.put(line.substring(0, equals).trim(), line.substring(equals + 1).trim());
            }
        } catch (Exception error) {
            DiagnosticsManager.record("No se pudieron leer los ajustes nativos: " + error.getMessage());
        }
        return values;
    }

    private int engineSetting(String key, int fallback) {
        String value = readEngineSettings().get(key);
        if (value == null) return fallback;
        try { return Integer.parseInt(value); }
        catch (NumberFormatException ignored) { return fallback; }
    }

    private void saveEngineSetting(String key, int value) {
        Map<String, String> values = readEngineSettings();
        values.put(key, Integer.toString(value));
        writeEngineSettings(values);
    }

    private void saveEngineTextSetting(String key, String value) {
        Map<String, String> values = readEngineSettings();
        String quote = String.valueOf((char) 34);
        values.put(key, quote + value.replace(quote, "'").replace('\n', ' ') + quote);
        writeEngineSettings(values);
    }

    private void writeEngineSettings(Map<String, String> values) {
        File file = engineSettingsFile();
        if (file == null) {
            Toast.makeText(this, launcherText("No se pudo acceder al almacenamiento de ajustes."), Toast.LENGTH_LONG).show();
            return;
        }
        File temp = new File(file.getParentFile(), file.getName() + ".tmp");
        try {
            StringBuilder data = new StringBuilder();
            for (Map.Entry<String, String> entry : values.entrySet()) {
                data.append(entry.getKey()).append('=').append(entry.getValue()).append('\n');
            }
            try (FileOutputStream output = new FileOutputStream(temp)) {
                output.write(data.toString().getBytes("UTF-8"));
                output.getFD().sync();
            }
            // POSIX rename replaces the destination atomically on the same filesystem.
            // If publication fails, the previous settings file remains untouched.
            android.system.Os.rename(temp.getAbsolutePath(), file.getAbsolutePath());
            Toast.makeText(this, launcherText("Ajuste guardado. Se aplicará al iniciar el juego."), Toast.LENGTH_SHORT).show();
        } catch (Exception error) {
            temp.delete();
            DiagnosticsManager.record("Error guardando ajustes: " + error.getMessage());
            Toast.makeText(this, launcherText("No se pudo guardar el ajuste."), Toast.LENGTH_LONG).show();
        }
    }

    private void addSettingNote(LinearLayout content, String message) {
        TextView note = createPanelText(message, 11, Color.LTGRAY);
        note.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        note.setGravity(Gravity.TOP);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(8);
        params.bottomMargin = dp(10);
        content.addView(note, params);
    }

    private void addEngineSlider(LinearLayout content, String label, String key,
                                 int fallback, int min, int max, String suffix) {
        int initial = Math.max(min, Math.min(max, engineSetting(key, fallback)));
        TextView value = createPanelText(launcherText(label) + " · " + initial + suffix, 14, NORMAL_COLOR);
        value.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);
        SeekBar slider = new SeekBar(this);
        slider.setMax(max - min);
        slider.setProgress(initial - min);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                selected = min + progress;
                value.setText(launcherText(label) + " · " + selected + suffix);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                if (selected != initial) saveEngineSetting(key, selected);
            }
        });
    }

    private static final int[] INTERNAL_RESOLUTION_Q = {
            1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,
            20, 24, 28, 32
    };

    private String internalResolutionLabel(int quarterScale) {
        if (quarterScale % 4 == 0) return (quarterScale / 4) + "x";
        return String.format(java.util.Locale.US, "%.2fx", quarterScale / 4.0);
    }

    private void saveInternalResolution(int quarterScale) {
        Map<String, String> values = readEngineSettings();
        values.put("scale_q", Integer.toString(quarterScale));
        // Keep the legacy whole-number setting usable by older builds.
        values.put("scale", Integer.toString(Math.max(1, quarterScale / 4)));
        writeEngineSettings(values);
    }

    private void addInternalResolutionSlider(LinearLayout content) {
        int legacyScale = Math.max(1, Math.min(8, engineSetting("scale", 1)));
        int savedQuarterScale = engineSetting("scale_q", legacyScale * 4);
        int initialIndex = 0;
        int nearestDistance = Integer.MAX_VALUE;
        for (int i = 0; i < INTERNAL_RESOLUTION_Q.length; i++) {
            int distance = Math.abs(INTERNAL_RESOLUTION_Q[i] - savedQuarterScale);
            if (distance < nearestDistance) {
                nearestDistance = distance;
                initialIndex = i;
            }
        }

        final int initial = INTERNAL_RESOLUTION_Q[initialIndex];
        TextView value = createPanelText(launcherText("Resolución interna · ") + internalResolutionLabel(initial), 14, NORMAL_COLOR);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);

        SeekBar slider = new SeekBar(this);
        slider.setMax(INTERNAL_RESOLUTION_Q.length - 1);
        slider.setProgress(initialIndex);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                int index = Math.max(0, Math.min(INTERNAL_RESOLUTION_Q.length - 1, progress));
                selected = INTERNAL_RESOLUTION_Q[index];
                value.setText(launcherText("Resolución interna · ") + internalResolutionLabel(selected));
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                if (selected != initial) saveInternalResolution(selected);
            }
        });
    }

    private void addMiscEngineToggle(LinearLayout content, String label, String key) {
        int initial = engineSetting(key, 0);
        addPanelAction(content, label + " · " + (initial != 0 ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting(key, 0) == 0 ? 1 : 0;
            saveEngineSetting(key, next);
            refreshSidePanel(6);
        });
    }

    /* An engine setting's toggle in one of the side panels (Avanzado), which it redraws after a change. */
    private void addSideEngineToggle(LinearLayout content, String label, String key, int fallback, int panel) {
        boolean initial = engineSetting(key, fallback) != 0;
        addPanelAction(content, launcherText(label) + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            saveEngineSetting(key, engineSetting(key, fallback) == 0 ? 1 : 0);
            refreshSidePanel(panel);
        });
    }

    /* An engine choice in one of the side panels (Avanzado), which it redraws after a change. */
    private void addSideEngineChoice(LinearLayout content, String label, String key, int fallback, int panel,
                                     int[] values, String[] names) {
        int current = engineSetting(key, fallback);
        int index = 0;
        for (int i = 0; i < values.length; i++) { if (values[i] == current) { index = i; } }
        final int idx = index;
        addPanelAction(content, label + " · " + launcherText(names[idx]).toUpperCase(), true, () -> {
            saveEngineSetting(key, values[(idx + 1) % values.length]);
            refreshSidePanel(panel);
        });
    }

    private void addEngineToggle(LinearLayout content, String label, String key, int fallback) {
        boolean initial = engineSetting(key, fallback) != 0;
        addPanelAction(content, launcherText(label) + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting(key, fallback) == 0 ? 1 : 0;
            saveEngineSetting(key, next);
            showSettingsPanel(activePanel);
        });
    }

    private void addEngineToggle(LinearLayout content, String label, String key, int fallback, boolean enabled) {
        boolean initial = engineSetting(key, fallback) != 0;
        addPanelAction(content, launcherText(label) + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), enabled, () -> {
            int next = engineSetting(key, fallback) == 0 ? 1 : 0;
            saveEngineSetting(key, next);
            showSettingsPanel(activePanel);
        });
    }

    private void addEngineChoice(LinearLayout content, String label, String key, int fallback,
                                 int[] values, String[] names) {
        addSettingNote(content, label);
        int current = engineSetting(key, fallback);
        for (int i = 0; i < values.length; i++) {
            final int selected = values[i];
            final String name = names[i];
            addPanelAction(content, (current == selected ? "✓  " : "") + name, true, () -> {
                saveEngineSetting(key, selected);
                showSettingsPanel(activePanel);
            });
        }
    }

    private void addEngineBitToggle(LinearLayout content, String label, int bit) {
        int flags = engineSetting("fx_off", 0);
        boolean enabled = (flags & bit) == 0;
        addPanelAction(content, launcherText(label) + " · " + (enabled ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            int next = engineSetting("fx_off", 0);
            next = (next & bit) == 0 ? (next | bit) : (next & ~bit);
            saveEngineSetting("fx_off", next);
            showSettingsPanel(activePanel);
        });
    }

    private void addMenuLayoutOptions(LinearLayout content) {
        addSettingNote(content, "Presentación de los menús");
        int wide = engineSetting("menus_wide", 1); // the engine's default is Panorámicos
        int fourThree = engineSetting("menus_43", 0); // wins over wide, as in the engine
        int current = fourThree != 0 ? 1 : wide != 0 ? 2 : 0;
        String[] names = {"Estirados", "Proporción 4:3", "Panorámicos (beta)"};
        for (int i = 0; i < names.length; i++) {
            final int choice = i;
            addPanelAction(content, (current == i ? "✓  " : "") + names[i], true, () -> {
                saveEngineSetting("menus_43", choice == 1 ? 1 : 0);
                saveEngineSetting("menus_wide", choice == 2 ? 1 : 0);
                showSettingsPanel(activePanel);
            });
        }
    }

    private void addPreferenceToggle(LinearLayout content, String label, String key, boolean fallback) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        boolean initial = prefs.getBoolean(key, fallback);
        addPanelAction(content, label + " · " + (initial ? "ACTIVADO" : "DESACTIVADO"), true, () -> {
            boolean next = !prefs.getBoolean(key, fallback);
            prefs.edit().putBoolean(key, next).apply();
            showSettingsPanel(activePanel);
        });
    }

    private void addTouchStyleChoice(LinearLayout content) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        int saved = prefs.getInt("touch_style", TouchControls.STYLE_PS2);
        int style = saved >= 0 && saved < TouchControls.STYLE_NAMES.length ? saved : TouchControls.STYLE_PS2;
        addPanelAction(content, "Estilo de controles · " + TouchControls.STYLE_NAMES[style], true, () -> {
            prefs.edit().putInt("touch_style", (style + 1) % TouchControls.STYLE_NAMES.length).apply();
            showSettingsPanel(activePanel);
        });
    }

    private void addPreferenceSlider(LinearLayout content, String label, String key,
                                     int fallback, int min, int max, String suffix) {
        android.content.SharedPreferences prefs = getSharedPreferences(PREFS_GAME_SETTINGS, MODE_PRIVATE);
        int initial = Math.max(min, Math.min(max, prefs.getInt(key, fallback)));
        TextView value = createPanelText(launcherText(label) + " · " + initial + suffix, 14, NORMAL_COLOR);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(30));
        titleParams.topMargin = dp(14);
        content.addView(value, titleParams);
        SeekBar slider = new SeekBar(this);
        slider.setMax(max - min);
        slider.setProgress(initial - min);
        slider.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        slider.setThumbTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        content.addView(slider, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, dp(36)));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            int selected = initial;
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                selected = min + progress;
                value.setText(launcherText(label) + " · " + selected + suffix);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) {
                prefs.edit().putInt(key, selected).apply();
            }
        });
    }

    private File selectedGameDataDirectory() {
        JSONObject selected = selectedLibraryEntry();
        return selected == null ? null : installationManager().gameDataDirectory(selected);
    }

    private List<String[]> availableUiLanguages() {
        File gameData = selectedGameDataDirectory();
        return gameData == null ? new ArrayList<>() : TranslationInstaller.list(gameData);
    }

    private void promptExportLanguageTemplate() {
        File gameData = selectedGameDataDirectory();
        if (gameData == null) {
            Toast.makeText(this, launcherText("Selecciona primero una instalación del juego."), Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Plantilla en inglés"))
                .setItems(new String[] { launcherText(TranslationInstaller.KIND_NAMES[0]),
                        launcherText(TranslationInstaller.KIND_NAMES[1]),
                        launcherText(TranslationInstaller.KIND_NAMES[2]) }, (dialog, which) -> {
                    File source = TranslationInstaller.source(gameData, TranslationInstaller.KINDS[which]);
                    if (!source.isFile()) {
                        Toast.makeText(this, launcherText("Esa plantilla se crea al iniciar el juego una vez."), Toast.LENGTH_LONG).show();
                        return;
                    }
                    pendingTemplateSource = source;
                    Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                    create.addCategory(Intent.CATEGORY_OPENABLE);
                    create.setType(ConfigProfiles.MIME);
                    create.putExtra(Intent.EXTRA_TITLE, TranslationInstaller.KINDS[which] + "-en.json");
                    startActivityForResult(create, REQUEST_EXPORT_LANGUAGE_TEMPLATE);
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    private void importLanguageFiles(List<Uri> uris) {
        File gameData = selectedGameDataDirectory();
        if (gameData == null) {
            Toast.makeText(this, launcherText("Selecciona primero una instalación del juego."), Toast.LENGTH_LONG).show();
            return;
        }
        new Thread(() -> {
            StringBuilder report = new StringBuilder();
            for (Uri uri : uris) {
                String label = uri.getLastPathSegment() == null ? "archivo" : uri.getLastPathSegment();
                TranslationInstaller.Result result;
                try (InputStream input = getContentResolver().openInputStream(uri)) {
                    result = input == null ? new TranslationInstaller.Result(label, "No se pudo abrir.", null)
                            : TranslationInstaller.install(gameData, label, input);
                } catch (Exception error) {
                    result = new TranslationInstaller.Result(label, "No se pudo abrir.", null);
                }
                if (result.error == null) {
                    String detail = result.detail;
                    for (String kind : TranslationInstaller.KIND_NAMES) {
                        detail = detail.replace(kind, launcherText(kind));
                    }
                    detail = detail.replace(" textos", " texts");
                    report.append("✓ ").append(detail).append('\n');
                } else {
                    report.append("✗ ").append(result.file).append(": ").append(launcherText(result.error)).append('\n');
                }
                DiagnosticsManager.record("Idioma importado: " + (result.error == null ? result.detail : result.file + " - " + result.error));
            }
            String text = report.toString().trim();
            runOnUiThread(() -> {
                new AlertDialog.Builder(this).setTitle(launcherText("Importar idioma")).setMessage(text)
                        .setPositiveButton(launcherText("Aceptar"), null).show();
                if (menuScreen == 4 && activePanel == 7) showSettingsPanel(7);
            });
        }, "dragonlr-language-import").start();
    }

    private void addAspectOptions(LinearLayout content) {
        addSettingNote(content, "Relación de aspecto");
        int current = engineSetting("aspect_milli", 1333);
        int[] values = {1333, 1600, 1778, 2389, 3556};
        String[] names = {"4:3 · Original", "16:10", "16:9 · Panorámica", "21:9 · Ultrapanorámica", "32:9 · Super ultrapanorámica"};
        for (int i = 0; i < values.length; i++) {
            final int aspect = values[i];
            final String name = names[i];
            addPanelAction(content, (current == aspect ? "✓  " : "") + name, true, () -> {
                saveEngineSetting("aspect_milli", aspect);
                showSettingsPanel(1);
            });
        }
    }

    // ---- Importar/Exportar y perfiles de configuración --------------------------------

    private void addConfigPanel(LinearLayout content) {
        addPanelAction(content, "EXPORTAR CONFIGURACIÓN", true, () -> {
            try {
                pendingConfigExport = ConfigProfiles.snapshot(this, readEngineSettings()).toString(2);
                Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                create.addCategory(Intent.CATEGORY_OPENABLE);
                create.setType(ConfigProfiles.MIME);
                create.putExtra(Intent.EXTRA_TITLE, ConfigProfiles.DEFAULT_FILE);
                startActivityForResult(create, REQUEST_EXPORT_CONFIG);
            } catch (Exception error) {
                DiagnosticsManager.record("Error preparando exportación: " + error.getMessage());
                Toast.makeText(this, launcherText("No se pudo preparar la exportación."), Toast.LENGTH_LONG).show();
            }
        });
        addPanelAction(content, "IMPORTAR CONFIGURACIÓN", true, () -> {
            Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            open.addCategory(Intent.CATEGORY_OPENABLE);
            open.setType("*/*");
            startActivityForResult(open, REQUEST_IMPORT_CONFIG);
        });
        addSettingNote(content, "Incluye los ajustes del juego y del Launcher (controles táctiles, sonido, capas). No incluye rutas, archivos del dispositivo, tu biblioteca ni datos de diagnóstico, así que el archivo sirve en otro teléfono.");

        content.addView(createPanelText("PERFILES", 19, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));
        addPanelAction(content, "GUARDAR CONFIGURACIÓN ACTUAL…", true, this::promptSaveProfile);
        List<String> profiles = ConfigProfiles.list(this);
        if (profiles.isEmpty()) {
            addSettingNote(content, "Aún no hay perfiles guardados.");
        }
        for (String name : profiles) {
            addPanelAction(content, name.toUpperCase(java.util.Locale.ROOT), true, () -> new AlertDialog.Builder(this)
                    .setTitle(name)
                    .setItems(new CharSequence[]{launcherText("Aplicar"), launcherText("Reemplazar con la configuración actual"), launcherText("Eliminar")}, (dialog, which) -> {
                        try {
                            if (which == 0) {
                                JSONObject root = ConfigProfiles.load(this, name);
                                if (root == null) Toast.makeText(this, launcherText("El perfil está dañado."), Toast.LENGTH_LONG).show();
                                else confirmApplyConfig(root, launcherText("el perfil \"") + name + "\"");
                            } else if (which == 1) {
                                ConfigProfiles.save(this, name, ConfigProfiles.snapshot(this, readEngineSettings()));
                                Toast.makeText(this, launcherText("Perfil actualizado."), Toast.LENGTH_SHORT).show();
                            } else {
                                ConfigProfiles.delete(this, name);
                                showSettingsPanel(9);
                            }
                        } catch (Exception error) {
                            DiagnosticsManager.record("Error en el perfil: " + error.getMessage());
                            Toast.makeText(this, launcherText("No se pudo completar la acción."), Toast.LENGTH_LONG).show();
                        }
                    })
                    .setNegativeButton(launcherText("Cancelar"), null)
                    .show());
        }
        addSettingNote(content, "Un perfil guarda todos tus ajustes actuales para volver a ellos cuando quieras. Los perfiles se guardan solo en este dispositivo; usa Exportar para llevarlos a otro.");
    }

    private void promptSaveProfile() {
        android.widget.EditText input = new android.widget.EditText(this);
        input.setSingleLine(true);
        input.setHint(launcherText("Nombre del perfil"));
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Guardar perfil"))
                .setView(input)
                .setPositiveButton(launcherText("Guardar"), (dialog, which) -> {
                    String name = ConfigProfiles.cleanName(input.getText().toString());
                    if (name.isEmpty()) {
                        Toast.makeText(this, launcherText("Escribe un nombre (letras, números, espacio, . _ -)."), Toast.LENGTH_LONG).show();
                        return;
                    }
                    Runnable save = () -> {
                        try {
                            ConfigProfiles.save(this, name, ConfigProfiles.snapshot(this, readEngineSettings()));
                            Toast.makeText(this, launcherText("Perfil guardado."), Toast.LENGTH_SHORT).show();
                            showSettingsPanel(9);
                        } catch (Exception error) {
                            DiagnosticsManager.record("Error guardando perfil: " + error.getMessage());
                            Toast.makeText(this, launcherText("No se pudo guardar el perfil."), Toast.LENGTH_LONG).show();
                        }
                    };
                    if (ConfigProfiles.exists(this, name)) {
                        new AlertDialog.Builder(this)
                                .setTitle(launcherText("Ya existe"))
                                .setMessage(launcherText("¿Reemplazar el perfil \"") + name + launcherText("\"?"))
                                .setPositiveButton(launcherText("Reemplazar"), (d, w) -> save.run())
                                .setNegativeButton(launcherText("Cancelar"), null)
                                .show();
                    } else {
                        save.run();
                    }
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    private void confirmApplyConfig(JSONObject root, String origin) {
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Aplicar configuración"))
                .setMessage(launcherText("Se reemplazarán tus ajustes actuales por los de ") + launcherText(origin)
                        + launcherText(". Algunos cambios se aplican al iniciar el juego de nuevo."))
                .setPositiveButton(launcherText("Aplicar"), (dialog, which) -> {
                    try {
                        writeEngineSettings(ConfigProfiles.mergedEngine(root, readEngineSettings()));
                        ConfigProfiles.applyLauncher(this, root);
                        Toast.makeText(this, launcherText("Configuración aplicada."), Toast.LENGTH_SHORT).show();
                        showSettingsPanel(9);
                    } catch (Exception error) {
                        DiagnosticsManager.record("Error aplicando configuración: " + error.getMessage());
                        Toast.makeText(this, launcherText("No se pudo aplicar la configuración."), Toast.LENGTH_LONG).show();
                    }
                })
                .setNegativeButton(launcherText("Cancelar"), null)
                .show();
    }

    private void showSettingsPanel(int category) {
        if ((menuScreen != 4 && !(menuScreen == 2 && category == 8))
                || category < 1 || category > 10 || currentMenuRoot == null) return;
        if (currentMenuRoot.getWidth() <= 0 || currentMenuRoot.getHeight() <= 0) {
            FrameLayout root = currentMenuRoot;
            root.post(() -> {
                if (currentMenuRoot == root
                        && ((menuScreen == 4) || (menuScreen == 2 && category == 8))) {
                    showSettingsPanel(category);
                }
            });
            return;
        }
        if (activeSidePanel != null) currentMenuRoot.removeView(activeSidePanel);
        activePanel = category;
        FrameLayout panelRoot = new FrameLayout(this);
        panelRoot.setBackgroundColor(Color.TRANSPARENT);
        panelRoot.setElevation(dp(8));
        panelRoot.setLayoutParams(sidePanelLayoutParams());

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(false);
        scroll.setClipToPadding(false);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(26), dp(26), dp(26), dp(22));
        scroll.addView(content, new ScrollView.LayoutParams(
                ScrollView.LayoutParams.MATCH_PARENT, ScrollView.LayoutParams.WRAP_CONTENT));
        panelRoot.addView(scroll, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        String title = category == 1 ? "PANTALLA" : category == 2 ? "EFECTOS"
                : category == 3 ? "SONIDO" : category == 4 ? "CONTROLES"
                : category == 5 ? "RENDIMIENTO" : category == 6 ? "INTERFAZ"
                : category == 7 ? "IDIOMA" : category == 9 ? "IMPORTAR/EXPORTAR" : category == 10 ? "DRIVERS" : "GAMEPLAY";
        String subtitle = category == 1 ? "Resolución, calidad visual de escenarios, proporción y sincronización."
                : category == 2 ? "Activa, desactiva y ajusta los efectos gráficos del juego."
                : category == 3 ? "Controla por separado cada grupo de sonido."
                : category == 4 ? "Personaliza los controles táctiles de la pantalla."
                : category == 5 ? "Ajustes para equilibrar fluidez y calidad visual."
                : category == 6 ? "Configura el HUD, los menús y los elementos de la interfaz."
                : category == 7 ? "Selecciona un idioma instalado para los textos del juego."
                : category == 9 ? "Exporta, importa o guarda tu configuración como perfiles."
                : category == 10 ? "Controladores gráficos opcionales para Vulkan. El perfil del sistema permanece disponible como recuperación."
                : "Opciones que modifican los controles y la experiencia de juego.";
        content.addView(createPanelText(title, 23, HIGHLIGHT_COLOR),
                new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(42)));        addSettingNote(content, subtitle);

        if (category == 1) {
            addInternalResolutionSlider(content);
            addSettingNote(content, "1x = 512 × 448 (resolución original). De 0.25x a 4x hay pasos de 0.25x; después se conservan 5x, 6x, 7x y 8x. Las escalas inferiores a 1x reducen la resolución interna.");
            addEngineSlider(content, "Calidad de escenarios", "stage_quality", 100, 0, 100, "%");
            addSettingNote(content, "100% conserva los escenarios originales. Al bajar el nivel se simplifican progresivamente las texturas, elementos animados y capas visuales; 0% aplica un aspecto más plano y tipo plástico. No modifica colisiones ni funcionamiento de objetos.");
            addAspectOptions(content);
            addEngineToggle(content, "Filtrado 2D suave", "smooth_2d", 1);
            addEngineChoice(content, "Antialiasing", "post_filter", 0,
                    new int[] {0, 1}, new String[] {"Desactivado", "FXAA"});
            addSettingNote(content, "FXAA suaviza los bordes del juego antes de dibujar el HUD y los menús. Es opcional y permanece desactivado por defecto.");
            addEngineToggle(content, "AMD FSR 1 (EASU + RCAS)", "fsr_enabled", 0);
            addEngineSlider(content, "Nitidez FSR 1", "fsr_sharpness", 50, 0, 100, "%");
            addSettingNote(content, "FSR 1 usa el escalado EASU y la nitidez RCAS oficiales. Para activarlo, configura la resolución interna entre 0.5x y menos de 1x; a 1x o más se omite el escalado.");
            addEngineToggle(content, "Nitidez CAS independiente", "cas_enabled", 0);
            addEngineSlider(content, "Intensidad CAS", "cas_strength", 50, 0, 100, "%");
            addSettingNote(content, "CAS es independiente de FXAA. Ajusta la nitidez adaptativa sin activar el antialiasing.");
            addEngineToggle(content, "Corrección de color", "color_enabled", 0);
            addEngineSlider(content, "Saturación", "color_saturation", 100, 0, 200, "%");
            addEngineSlider(content, "Contraste", "color_contrast", 100, 0, 200, "%");
            addEngineSlider(content, "Brillo", "color_brightness", 0, -50, 50, "");
            addEngineToggle(content, "Sincronización vertical (V-Sync)", "vsync", 0);
            addSettingNote(content, "Android mantiene el juego en pantalla completa e inmersiva.");
        } else if (category == 2) {
            addEngineSlider(content, "Reducción de efectos", "fx_reduction", 100, 0, 100, "%");
            addSettingNote(content, "100% conserva los efectos originales. Los niveles inferiores reducen gradualmente los filtros gráficos configurables; 0% desactiva estos filtros. El ajuste se guarda y se aplica al iniciar el juego.");
            addEngineBitToggle(content, "Contorno", 1);
            addEngineBitToggle(content, "Tinte translúcido", 2);
            addEngineBitToggle(content, "Tinte de profundidad", 4);
            addEngineBitToggle(content, "Resplandor y brillo", 8);
            addEngineBitToggle(content, "Desenfoque de distancia", 16);
            addEngineBitToggle(content, "Desenfoque de movimiento", 32);
            addEngineBitToggle(content, "Clima", 64);
            addEngineSlider(content, "Intensidad del resplandor", "glow", 60, 0, 200, "%");
            addEngineSlider(content, "Intensidad del brillo", "glare", 60, 0, 200, "%");
            addEngineToggle(content, "Desenfoque de escenario nítido", "sharp_blur", 1);
            addSettingNote(content, "La reducción de efectos también limita impactos visuales de combate. No modifica daño, colisiones ni lógica de combate. 100% conserva todos los efectos; valores menores reducen su frecuencia. Por debajo de 100% puede cambiar la apariencia.");
        } else if (category == 3) {
            addEngineSlider(content, "Música", "music", 100, 0, 200, "%");
            addEngineSlider(content, "Efectos", "effects", 100, 0, 200, "%");
            addEngineSlider(content, "Voces", "voices", 100, 0, 200, "%");
            addEngineSlider(content, "Sonidos del escenario", "stage_sounds", 100, 0, 200, "%");
            addEngineToggle(content, "La música sigue la velocidad del juego", "music_follows_speed", 0);
            addSettingNote(content, "Los niveles usan la misma escala de 0 a 200% que el menú interno, apartado Audio.");
            addEngineChoice(content, "Búfer de audio", "audio_buffer", 0,
                    new int[] {0, 1, 2, 3}, new String[] {"Automático (recomendado)", "256 muestras (menor latencia)", "512 muestras", "1024 muestras (más estable)"});
            addSettingNote(content, "Tamaño del búfer de salida de audio. Un búfer pequeño reduce el retraso del sonido pero puede cortarse en teléfonos modestos; uno grande es más estable y retrasa un poco el sonido. Requiere reiniciar el juego.");
        } else if (category == 4) {
            addPreferenceToggle(content, "Mostrar controles táctiles", "touch_visible", true);
            addTouchStyleChoice(content);
            addPreferenceSlider(content, "Tamaño de botones", "touch_size", 104, 80, 120, "%");
            addPreferenceSlider(content, "Opacidad", "touch_opacity", 50, 0, 90, "%");
            addEngineSlider(content, "Vibración háptica (botones táctiles)", "touch_haptic_strength", 5, 0, 10, "/10");
            addSettingNote(content, "0 desactiva la vibración. El nivel se comparte con el menú interno del juego y solo afecta a los botones táctiles, no a la vibración del mando físico.");
        } else if (category == 5) {
            addSettingNote(content, "DRAGONOPTIMIZATION · MÓDULO NATIVO. Requiere DragonLR 0.1.39.6-android como versión mínima. Los controles siguientes escriben bt3_settings.txt y son consumidos por el motor nativo C/C++; no se crea una segunda copia de los ajustes.");
            addEngineToggle(content, "Salto de fotogramas", "frame_skip", 1);
            addEngineChoice(content, "Renderizador", "gpu_api", 0,
                    new int[] {0, 1}, new String[] {"Vulkan (recomendado)", "OpenGL ES"});
            addEngineChoice(content, "Hilo de renderizado", "render_thread", 1,
                    new int[] {1, 0}, new String[] {"Activado (recomendado)", "Desactivado"});
            addSettingNote(content, "En Vulkan y equipos con más de 2 núcleos lógicos, separa el envío gráfico del hilo del juego para solapar trabajo de CPU. Requiere reiniciar. OpenGL y equipos de 2 núcleos o menos lo desactivan automáticamente.");
            addEngineChoice(content, "Movimiento fluido", "interp", 0,
                    new int[] {0, 1, 2, 3},
                    new String[] {"Desactivado · 30 imágenes", "60 imágenes", "120 imágenes", "240 imágenes"});
            addEngineToggle(content, "Reducir el movimiento fluido si el teléfono se calienta", "thermal_guard", 1);
            addSettingNote(content, "Cuando Android indica que el teléfono está tibio, las imágenes intermedias bajan a dos por tick; si está caliente, se detienen para que el sistema no limite el rendimiento de todo el juego. Tu elección de Movimiento fluido no se modifica y las imágenes vuelven al enfriarse. Se aplica al instante.");
            addEngineToggle(content, "Compartir la copia de alfa por frame", "gpu_date_share", 0);
            addSettingNote(content, "Hace una sola copia de los bytes alfa por frame en vez de una por cada tanda de capas que los consultan. Cada copia corta el pase de render y en la Mali de un combate pesado cuestan unos 12 ms. Solo comparte entre tandas de capas del escenario (las de la interfaz, como las barras de vida, siguen con su copia propia). Puede cambiar el aspecto de alguna capa del escenario: si lo ves, déjalo desactivado. Requiere reiniciar.");
            addEngineToggle(content, "Caché de estado del escenario", "gpu_state_cache", 0);
            addSettingNote(content, "Reduce el trabajo de la CPU en combate: las tiras del escenario que comparten exactamente el mismo estado se unen sin recalcularlo. No cambia la imagen, pero es nuevo; si ves algo distinto en el escenario, desactívalo.");
            addEngineChoice(content, "Sombreado toon de los luchadores", "gpu_fighter_toon", 1,
                    new int[] {1, 0}, new String[] {"Activado (original)", "Desactivado"});
            addSettingNote(content, "Cada luchador se dibuja en dos capas: la textura y encima el sombreado toon. En un combate eso son unos mil draws por capa y en una GPU modesta (por ejemplo Adreno 610) el tiempo de GPU sigue al número de draws. Desactivado omite la segunda capa: casi la mitad de los draws de los luchadores, a cambio de perder el sombreado tipo cel. No altera la lógica del juego. Se aplica en unos segundos, incluso con el juego en segundo plano.");
            addEngineToggle(content, "Caché persistente de texturas", "tex_cache", 0);
            addSettingNote(content, "La caché guarda en almacenamiento las texturas de reemplazo ya decodificadas y sus mipmaps para reutilizarlas al iniciar de nuevo. No almacena modelos, animaciones, colisiones ni el estado de destrucción de los escenarios. Los hashes de las texturas del juego se siguen comprobando en tiempo real. Requiere reiniciar el juego y ocupa almacenamiento adicional.");
            addSettingNote(content, "Son opciones del apartado Video del menú interno. El renderizador y el movimiento fluido pueden requerir reiniciar el juego; el movimiento fluido puede aumentar la carga y la latencia.");
        } else if (category == 6) {
            addEngineChoice(content, "Estilo del HUD", "hud_layout", 0,
                    new int[] {0, 1, 2},
                    new String[] {"En los bordes", "Barras de vida extendidas", "Centrado · estilo 4:3"});
            addMenuLayoutOptions(content);
            addEngineChoice(content, "Barras laterales", "side_bars", 0,
                    new int[] {0, 1, 2},
                    new String[] {"Negras", "Borde", "Paneles de personajes"});
            addSettingNote(content, "Las opciones avanzadas de fuentes y tipografías permanecen en el apartado UI del menú interno porque dependen del catálogo de fuentes nativo.");
        } else if (category == 9) {
            addConfigPanel(content);
        } else if (category == 10) {
            addDriverSettingsPanel(content);
        } else if (category == 8) {
            addEngineToggle(content, "Remaster", "gameplay_modern", 0);
            addSettingNote(content, "Controles y HUD modernizados. La carga de ki se realiza con L2 y el panel de técnicas se abre con L1, el cambio de personajes en batallas por equipos se ejecuta L1+R1.");
            addEngineChoice(content, "Estilo de controles", "gameplay_controls", 1,
                    new int[] {0, 1},
                    new String[] {"Controles clásicos", "Controles modernos"});
            addSettingNote(content, "Controles clásicos: respetan los comandos originales ahora ejecutándose con L1 y su comando correspondiente.");
            addSettingNote(content, "Controles modernos: los controles estándar de Sparking Zero ejecutándose con L1 presionado.");
            addEngineToggle(content, "Navegación táctil", "touch_menu", 0);
            addSettingNote(content, "Permite navegar por los menús compatibles tocando para confirmar y deslizando para cambiar de opción. Mantén pulsado o usa dos dedos para volver. No modifica los controles táctiles del combate.");
            addEngineToggle(content, "Fila MISC en Opciones", "misc_item", 1);
            addSettingNote(content, "Añade una fila MISC bajo Controller en la pantalla de Opciones del juego para abrir los ajustes del puerto. Si la desactivas, no hay acceso a MISC desde esa pantalla.");
            addEngineToggle(content, "Intercambio de cuerpos de Ginyu", "ginyu_body_swap", 0);
            addSettingNote(content, "Cuando la Ultimate de Ginyu impacta correctamente, intercambia su cuerpo con el del rival alcanzado. Esta opción es independiente y está desactivada por defecto.");
            boolean modernGameplayEnabled = engineSetting("gameplay_modern", 0) != 0;
            addEngineToggle(content, "Transformaciones vinculadas", "gameplay_linked_transformations", 1, modernGameplayEnabled);
            addSettingNote(content, "Permite las rutas especiales: Goku SSJ3 a SSJ4, Vegeta SSJ2 a SSJ4, Gohan a Ultimate y Freezer de primera forma a forma final. Desactívala para conservar las rutas normales. Requiere Estilo Sparking Zero (Gameplay Modern).");
            addEngineToggle(content, "Modo PSP", "gameplay_ttt", 0, !modernGameplayEnabled);
            addSettingNote(content, "Controles al estilo Tenkaichi Tag Team (PSP). SELECT: transformar, combinado con el stick izquierdo para elegir la transformación. SELECT + L2: cambiar de personaje. Cruceta arriba: subir. Cruceta abajo: bajar. Cruceta a los lados: moverse como siempre. Doble toque de L2: explosión. Mantener L2: cargar ki. R2: elegir a qué compañero cambiar en un 5vs5 (cada toque pasa al siguiente; se necesitan 3 o más vivos). Se ocultan L1, R1, L3, R3 y el stick derecho. Se activa al iniciar el juego. Desactivado, todo es como siempre. No se combina con Estilo Sparking Zero.");
        } else {
            addSettingNote(content, "Idioma del Launcher");
            addSettingNote(content, "Elige cómo se muestran los textos del Launcher. Esto no cambia el idioma del juego.");
            String launcherChoice = getSharedPreferences(PREFS_LAUNCHER_LANGUAGE, MODE_PRIVATE)
                    .getString(PREF_LAUNCHER_LANGUAGE, "auto");
            addPanelAction(content, ("auto".equals(launcherChoice) ? "✓  " : "")
                    + "Automático (idioma del dispositivo)", true,
                    () -> setLauncherLanguage("auto"));
            addPanelAction(content, ("es".equals(launcherChoice) ? "✓  " : "")
                    + "Español", true, () -> setLauncherLanguage("es"));
            addPanelAction(content, ("en".equals(launcherChoice) ? "✓  " : "")
                    + "English", true, () -> setLauncherLanguage("en"));
            addSettingNote(content, "Idioma del juego");
            String current = readEngineSettings().get("menu_lang");
            if (current == null) current = "en";
            else current = current.replace("\"", "");
            final String selectedLocale = current;
            addPanelAction(content, (current.equals("en") ? "✓  " : "") + "English (original)", true,
                    () -> { saveEngineTextSetting("menu_lang", "en"); showSettingsPanel(7); });
            List<String[]> languages = availableUiLanguages();
            if (languages.isEmpty()) {
                addSettingNote(content, "No se encontraron paquetes de idioma adicionales en la instalación seleccionada. Usa Importar idioma para añadir uno.");
            } else {
                for (String[] language : languages) {
                    final String locale = language[0], name = language[1];
                    addPanelAction(content, (selectedLocale.equals(locale) ? "✓  " : "") + name, true,
                            () -> { saveEngineTextSetting("menu_lang", locale); showSettingsPanel(7); });
                }
            }
            addPanelAction(content, "IMPORTAR IDIOMA…", true, () -> {
                Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                open.addCategory(Intent.CATEGORY_OPENABLE);
                open.setType("*/*");
                open.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                startActivityForResult(open, REQUEST_IMPORT_LANGUAGE);
            });
            addPanelAction(content, "EXPORTAR PLANTILLA EN INGLÉS…", true, this::promptExportLanguageTemplate);
            addSettingNote(content, "Un idioma son hasta tres archivos .json (etiquetas, interfaz y textos del port) con el mismo código de idioma. Impórtalos juntos; cada uno se instala en su carpeta y lo que falte se muestra en inglés. Para traducir: exporta la plantilla, cambia \"locale\" (y el nombre del archivo), \"name\" y los campos \"text\", y vuelve a importarlo.");
            addPreferenceToggle(content, "Mostrar selector de idioma al iniciar", "language_prompt_always", false);
            addSettingNote(content, "El idioma elegido se guarda en menu_lang, la misma preferencia que utiliza el apartado UI del menú interno. Se aplica al volver a iniciar el juego.");
        }

        if (content.getChildCount() > 0 && submenuArtworkView != null) {
            submenuArtworkView.setVisibility(View.VISIBLE);
        }
        currentMenuRoot.addView(panelRoot);
        activeSidePanel = panelRoot;

    }

    private void showSettingsMenu() {
        showSettingsMenu(1);
    }

    private void showSettingsMenu(int initialCategory) {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Pantalla", true);
        addMenuOption(currentMenuColumn, "Efectos", true);
        addMenuOption(currentMenuColumn, "Sonido", true);
        addMenuOption(currentMenuColumn, "Controles", true);
        addMenuOption(currentMenuColumn, "Rendimiento", true);
        addMenuOption(currentMenuColumn, "Interfaz", true);
        addMenuOption(currentMenuColumn, "Idioma", true);
        addMenuOption(currentMenuColumn, "Importar/Exportar", true);
        addMenuOption(currentMenuColumn, "Drivers", true);
        currentMenuRoot = root;
        menuScreen = 4;
        activePanel = 0;
        activeSidePanel = null;
        displayMenuRoot(root);
        applyImmersiveMode();
        showSettingsPanel(initialCategory);
    }

    private void transitionToSettingsMenu() {
        transitionToSettingsMenu(1);
    }

    private void transitionToSettingsMenu(int initialCategory) {
        if (currentMenuRoot == null) return;
        clearHighlight();
        transitioning = false;
        showSettingsMenu(initialCategory);
    }

    private void showAdvancedMenu() {
        FrameLayout root = createMenuRoot(true);
        addMenuOption(currentMenuColumn, "Info", true);
        addMenuOption(currentMenuColumn, "Debug", true);
        addMenuOption(currentMenuColumn, "Historial", true);
        addMenuOption(currentMenuColumn, "Diagnóstico", true);
        addMenuOption(currentMenuColumn, "Experimental", true);
        currentMenuRoot = root;
        menuScreen = 3;
        activePanel = 0;
        activeSidePanel = null;
        displayMenuRoot(root);
        applyImmersiveMode();
    }

    private void transitionToAdvancedMenu() {
        if (currentMenuRoot == null) return;
        clearHighlight();
        transitioning = false;
        showAdvancedMenu();
    }

    private void copyText(String label, String value) {
        ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        if (clipboard == null) {
            Toast.makeText(this, launcherText("No se pudo acceder al portapapeles."), Toast.LENGTH_LONG).show();
            return;
        }
        clipboard.setPrimaryClip(ClipData.newPlainText(label, value));
        Toast.makeText(this, launcherText("Información copiada."), Toast.LENGTH_SHORT).show();
    }

    private String buildDebugReport() {
        android.app.ActivityManager manager =
                (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
        android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
        if (manager != null) manager.getMemoryInfo(memory);
        android.os.Debug.MemoryInfo processMemory = new android.os.Debug.MemoryInfo();
        android.os.Debug.getMemoryInfo(processMemory);
        Runtime runtime = Runtime.getRuntime();
        return "=== ESTADO DEL DISPOSITIVO ===\n"
                + "RAM disponible: " + String.format(java.util.Locale.getDefault(), "%.2f GB", memory.availMem / 1073741824.0)
                + "\nRAM total: " + String.format(java.util.Locale.getDefault(), "%.2f GB", memory.totalMem / 1073741824.0)
                + "\nMemoria PSS de la app: " + processMemory.getTotalPss() / 1024 + " MB"
                + "\nHeap usado por Java: " + (runtime.totalMemory() - runtime.freeMemory()) / 1048576 + " MB"
                + "\nHeap máximo de Java: " + runtime.maxMemory() / 1048576 + " MB"
                + "\n\nFPS: sin telemetría conectada al renderizador nativo."
                + "\nVelocidad del juego: sin telemetría conectada al motor."
                + "\n\nLos registros de sesión, errores y salida nativa están en Historial.";
    }

    private void showDiagnosticReport() {
        new AlertDialog.Builder(this)
                .setTitle(launcherText("DIAGNOSTICO DEL JUEGO"))
                .setMessage(launcherTextLines(DiagnosticsManager.deviceInfo(this) + "\n" + buildDebugReport()))
                .setPositiveButton(launcherText("COPIAR INFORME"), (dialog, which) ->
                        copyText("Informe de diagnóstico", launcherTextLines(DiagnosticsManager.deviceInfo(this)
                                + "\n" + buildDebugReport())))
                .setNegativeButton(launcherText("CERRAR"), null)
                .show();
    }

    private void refreshSidePanel(int panel) {
        if (activeSidePanel != null && currentMenuRoot != null) {
            currentMenuRoot.removeView(activeSidePanel);
            activeSidePanel = null;
        }
        activePanel = 0;
        showSidePanel(panel);
    }

    private void showLogActions(File log) {
        try {
            String value = DiagnosticsManager.read(log);
            new AlertDialog.Builder(this)
                    .setTitle(log.getName())
                    .setMessage(launcherText("¿Qué deseas hacer con este registro?"))
                    .setPositiveButton(launcherText("COPIAR"), (dialog, which) -> {
                        ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                        if (clipboard != null) clipboard.setPrimaryClip(ClipData.newPlainText(log.getName(), value));
                        Toast.makeText(this, launcherText("Log copiado."), Toast.LENGTH_SHORT).show();
                    })
                    .setNeutralButton(launcherText("COMPARTIR"), (dialog, which) -> {
                        Intent share = new Intent(Intent.ACTION_SEND);
                        share.setType("text/plain");
                        share.putExtra(Intent.EXTRA_SUBJECT, log.getName());
                        share.putExtra(Intent.EXTRA_TEXT, value);
                        startActivity(Intent.createChooser(share, "Compartir registro"));
                    })
                    .setNegativeButton(launcherText("GUARDAR .TXT"), (dialog, which) -> {
                        pendingLogText = value;
                        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                        save.addCategory(Intent.CATEGORY_OPENABLE);
                        save.setType("text/plain");
                        save.putExtra(Intent.EXTRA_TITLE, log.getName());
                        startActivityForResult(save, REQUEST_SAVE_LOG);
                    }).show();
        } catch (Exception error) {
            Toast.makeText(this, launcherText("No se pudo leer el registro."), Toast.LENGTH_LONG).show();
        }
    }

    private void hideSidePanel(Runnable after) {
        if (activeSidePanel == null) {
            if (after != null) after.run();
            return;
        }
        FrameLayout panel = activeSidePanel;
        activeSidePanel = null;
        activePanel = 0;
        if (currentMenuRoot != null) currentMenuRoot.removeView(panel);
        if (submenuArtworkView != null) submenuArtworkView.setVisibility(View.GONE);
        if (currentMenuColumn != null) currentMenuColumn.setVisibility(View.VISIBLE);
        if (after != null) after.run();
    }

    private TextView findOptionAt(LinearLayout column, float x, float y) {
        for (int i = 0; i < column.getChildCount(); i++) {
            View child = column.getChildAt(i);
            if (!(child instanceof TextView) || !child.isEnabled()) continue;
            Rect bounds = new Rect();
            child.getHitRect(bounds);
            if (bounds.contains((int) x, (int) y)) return (TextView) child;
        }
        return null;
    }

    private Drawable createGoldSelectionFrame() {
        GradientDrawable frame = new GradientDrawable();
        frame.setColor(Color.TRANSPARENT);
        frame.setStroke(dp(1), Color.argb(155, 225, 177, 65));
        return frame;
    }

    private boolean highlightedByGamepad;

    private void highlightOption(TextView option, boolean gamepadSelection) {
        if (option == null || !option.isEnabled()) return;
        if (highlightedOption == option) {
            if (highlightedByGamepad != gamepadSelection) {
                highlightedByGamepad = gamepadSelection;
                option.setBackground(gamepadSelection
                        ? createGoldSelectionFrame() : null);
            }
            return;
        }
        clearHighlight();
        highlightedOption = option;
        highlightedByGamepad = gamepadSelection;
        option.setTextColor(HIGHLIGHT_COLOR);
        // El marco fino dorado se reserva exclusivamente para la navegación con mando.
        option.setBackground(gamepadSelection ? createGoldSelectionFrame() : null);
        option.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
        option.animate().cancel();
        option.animate().setDuration(250L).scaleX(1.035f).scaleY(1.035f).start();
    }

    private void updateHighlight(LinearLayout column, float x, float y) {
        highlightOption(findOptionAt(column, x, y), false);
    }

    private void clearHighlight() {
        if (highlightedOption != null) {
            highlightedOption.setTextColor(menuScreen == 0
                    && !highlightedOption.isEnabled() ? DISABLED_COLOR : NORMAL_COLOR);
            highlightedOption.setShadowLayer(0, 0, 0, Color.TRANSPARENT);
            highlightedOption.setBackgroundColor(Color.TRANSPARENT);
            highlightedOption.animate().cancel();
            highlightedOption.animate().setDuration(250L).scaleX(1f).scaleY(1f).start();
            highlightedOption = null;
        }
        highlightedByGamepad = false;
    }

    private boolean trackingMenuTouch;

    private void updateHighlightFromRawTouch(MotionEvent event) {
        if (currentMenuColumn == null || event == null) return;
        int[] location = new int[2];
        currentMenuColumn.getLocationOnScreen(location);
        float x = event.getRawX() - location[0];
        float y = event.getRawY() - location[1];
        updateHighlight(currentMenuColumn, x, y);
    }

    @Override
    public boolean dispatchTouchEvent(MotionEvent event) {
        if (event != null && !transitioning) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    trackingMenuTouch = true;
                    updateHighlightFromRawTouch(event);
                    break;
                case MotionEvent.ACTION_MOVE:
                    if (trackingMenuTouch) updateHighlightFromRawTouch(event);
                    break;
                case MotionEvent.ACTION_UP:
                    if (trackingMenuTouch) updateHighlightFromRawTouch(event);
                    trackingMenuTouch = false;
                    break;
                case MotionEvent.ACTION_CANCEL:
                    trackingMenuTouch = false;
                    break;
                case MotionEvent.ACTION_POINTER_UP:
                    if (event.getPointerCount() <= 2) trackingMenuTouch = false;
                    break;
            }
        } else if (transitioning) {
            trackingMenuTouch = false;
        }
        return super.dispatchTouchEvent(event);
    }

    private void attachMenuInput(LinearLayout column) {
        column.setOnTouchListener((view, event) -> {
            if (transitioning) return true;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                case MotionEvent.ACTION_MOVE:
                case MotionEvent.ACTION_POINTER_DOWN:
                    updateHighlight(column, event.getX(), event.getY());
                    return true;
                case MotionEvent.ACTION_UP:
                    TextView selected = findOptionAt(column, event.getX(), event.getY());
                    clearHighlight();
                    if (selected != null) onOptionSelected(selected);
                    return true;
                case MotionEvent.ACTION_CANCEL:
                    clearHighlight();
                    return true;
                default:
                    return true;
            }
        });
        column.setOnHoverListener((view, event) -> {
            if (transitioning) return true;
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_HOVER_ENTER:
                case MotionEvent.ACTION_HOVER_MOVE:
                    updateHighlight(column, event.getX(), event.getY());
                    return true;
                case MotionEvent.ACTION_HOVER_EXIT:
                    clearHighlight();
                    return true;
                default:
                    return false;
            }
        });
    }

    private TextView gamepadOption(int direction) {
        if (currentMenuColumn == null) return null;
        int count = currentMenuColumn.getChildCount();
        int current = -1;
        for (int i = 0; i < count; i++) {
            View child = currentMenuColumn.getChildAt(i);
            if (child == highlightedOption) { current = i; break; }
        }
        int start = current < 0 ? (direction > 0 ? -1 : count) : current;
        for (int step = 1; step <= count; step++) {
            int index = start + direction * step;
            if (index < 0 || index >= count) break;            View child = currentMenuColumn.getChildAt(index);
            if (child instanceof TextView && child.isEnabled() && child.isClickable()) {
                return (TextView) child;
            }
        }
        return null;
    }

    private boolean handleGamepadKey(int keyCode) {
        if (transitioning || isoExtracting) return true;
        switch (keyCode) {
            case android.view.KeyEvent.KEYCODE_DPAD_UP:
                TextView up = gamepadOption(-1);
                if (up != null) highlightOption(up, true);
                return true;
            case android.view.KeyEvent.KEYCODE_DPAD_DOWN:
                TextView down = gamepadOption(1);
                if (down != null) highlightOption(down, true);
                return true;
            case android.view.KeyEvent.KEYCODE_DPAD_CENTER:
            case android.view.KeyEvent.KEYCODE_ENTER:
            case android.view.KeyEvent.KEYCODE_BUTTON_A:
                if (highlightedOption == null) {
                    TextView first = gamepadOption(1);
                    if (first != null) highlightOption(first, true);
                } else {
                    TextView selected = highlightedOption;
                    clearHighlight();
                    onOptionSelected(selected);
                }
                return true;
            case android.view.KeyEvent.KEYCODE_BUTTON_B:
            case android.view.KeyEvent.KEYCODE_BACK:
            case android.view.KeyEvent.KEYCODE_ESCAPE:
                navigateBack();
                return true;
            default:
                return false;
        }
    }

    @Override
    public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        int source = event.getSource();
        boolean controller = (source & android.view.InputDevice.SOURCE_GAMEPAD) == android.view.InputDevice.SOURCE_GAMEPAD
                || (source & android.view.InputDevice.SOURCE_JOYSTICK) == android.view.InputDevice.SOURCE_JOYSTICK
                || (source & android.view.InputDevice.SOURCE_DPAD) == android.view.InputDevice.SOURCE_DPAD;
        if (controller && event.getAction() == android.view.KeyEvent.ACTION_DOWN
                && event.getRepeatCount() == 0 && handleGamepadKey(event.getKeyCode())) {
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    private void onOptionSelected(TextView option) {
        if (menuScreen >= 8 && menuScreen <= 12) TttDiagnostics.record(this, "Opción seleccionada: " + option.getText());
        else DiagnosticsManager.record("Opción seleccionada: " + option.getText());
        Object originalOption = option.getTag();
        CharSequence selectedText = originalOption instanceof CharSequence ? (CharSequence) originalOption : option.getText();
        if (menuScreen == 0
                && "Personalización".contentEquals(selectedText)) {
            showLauncherPersonalizationMenu();
        } else if (menuScreen == 6 && "Importar música del Launcher".contentEquals(selectedText)) {
            openLauncherMusicPicker();
        } else if (menuScreen == 6 && "Capas del Launcher".contentEquals(selectedText)) {
            showLauncherLayersMenu();
        } else if (menuScreen == 6 && "Importar vídeo del Launcher".contentEquals(selectedText)) {
            openLauncherVideoPicker();
        } else if (menuScreen == 6 && selectedText.toString().startsWith("Audio del vídeo:")) {
            boolean enabled = launcherVideoPrefs().getBoolean(PREF_LAUNCHER_VIDEO_ENABLED, false);
            launcherVideoPrefs().edit().putBoolean(PREF_LAUNCHER_VIDEO_ENABLED, !enabled).apply();
            applyLauncherVideoVolume();
            showLauncherPersonalizationMenu();
        } else if (menuScreen == 6 && selectedText.toString().startsWith("Audio de la música:")) {
            boolean enabled = launcherMusicPrefs().getBoolean(PREF_LAUNCHER_MUSIC_ENABLED, true);
            launcherMusicPrefs().edit().putBoolean(PREF_LAUNCHER_MUSIC_ENABLED, !enabled).apply();
            applyLauncherMusicVolume();
            showLauncherPersonalizationMenu();
        } else if (menuScreen == 4 && "Drivers".contentEquals(selectedText)) {
            showSettingsPanel(10);
        } else if (menuScreen == 13 && selectedText.toString().endsWith("Predeterminado del sistema")) {
            DriverPackageManager.selectSystemDriver(this);
            Toast.makeText(this, launcherText("Controlador seleccionado: Predeterminado del sistema."), Toast.LENGTH_LONG).show();
            showDriversMenu();
        } else if (menuScreen == 13 && "Descargar MaliSX2 (Mali)".contentEquals(selectedText)) {
            downloadGraphicsDriver("malisx2");
        } else if (menuScreen == 13 && "Descargar Turnip estable (Adreno)".contentEquals(selectedText)) {
            downloadGraphicsDriver("turnip-stable");
        } else if (menuScreen == 13 && "Descargar Turnip AIO experimental (Adreno)".contentEquals(selectedText)) {
            downloadGraphicsDriver("turnip-aio");
        } else if (menuScreen == 13 && "Paquetes descargados".contentEquals(selectedText)) {
            showDownloadedDriversMenu();
        } else if (menuScreen == 14 && selectedText.toString().startsWith("Instalar y activar · ")) {
            installDownloadedDriver(selectedText.toString().substring("Instalar y activar · ".length()));
        } else if (menuScreen == 14 && selectedText.toString().startsWith("Eliminar paquete · ")) {
            confirmDeleteDriverPackage(selectedText.toString().substring("Eliminar paquete · ".length()));
        } else if (menuScreen == 13 && "Actualizar detección".contentEquals(selectedText)) {
            showDriversMenu();
        } else if (menuScreen == 13
                && "Opciones de desarrollador de Android".contentEquals(selectedText)) {
            openAndroidDriverSettings();
        } else if (menuScreen == 0
                && "Budokai Tenkaichi 3".contentEquals(selectedText)) {
            transitionToBudokaiTenkaichi3Menu();
        } else if (menuScreen == 8 && "Iniciar Tag Team (experimental)".contentEquals(option.getText())) {
            startTttGame();
        } else if (menuScreen == 8 && "Motor TTTRecomp".contentEquals(option.getText())) {
            showTttEngineMenu();
        } else if (menuScreen == 8 && "Archivos del juego".contentEquals(option.getText())) {
            showTttFilesMenu();
        } else if (menuScreen == 8 && "Ajustes de TTT".contentEquals(option.getText())) {
            showTttSettingsMenu();
        } else if (menuScreen == 12 && option.getText().toString().startsWith("Pantalla:")) {
            TttSettings.toggleStretch(this); showTttSettingsMenu();
        } else if (menuScreen == 12 && option.getText().toString().startsWith("Controles táctiles:")) {
            TttSettings.toggleTouch(this); showTttSettingsMenu();
        } else if (menuScreen == 12 && option.getText().toString().startsWith("Opacidad de los controles:")) {
            TttSettings.cycleAlpha(this); showTttSettingsMenu();
        } else if (menuScreen == 12 && option.getText().toString().startsWith("Tamaño de los controles:")) {
            TttSettings.cycleSize(this); showTttSettingsMenu();
        } else if (menuScreen == 8 && "Registros de TTT".contentEquals(option.getText())) {
            showTttLogsMenu();
        } else if (menuScreen == 11 && "Borrar registros de TTT".contentEquals(option.getText())) {
            Toast.makeText(this, TttDiagnostics.clearAll(this) + " " + launcherText("registros borrados."), Toast.LENGTH_SHORT).show();
            showTttLogsMenu();
        } else if (menuScreen == 11 && tttLogByLabel.containsKey(option.getText().toString())) {
            showLogActions(tttLogByLabel.get(option.getText().toString()));
        } else if (menuScreen == 9 && "Descargar/actualizar motor".contentEquals(option.getText())) {
            requestTttEngineDownload();
        } else if (menuScreen == 9 && "Estado del motor".contentEquals(option.getText())) {
            showTttEngineStatus();
        } else if (menuScreen == 9 && "Eliminar motor".contentEquals(option.getText())) {
            confirmTttRemoveEngine();
        } else if (menuScreen == 10 && "Importar EBOOT ELF descifrado".contentEquals(option.getText())) {
            openTttBootPicker(true);
        } else if (menuScreen == 10 && "Importar ISO del juego PSP".contentEquals(option.getText())) {
            openTttIsoPicker();
        } else if (menuScreen == 10 && "Estado de los archivos".contentEquals(option.getText())) {
            showTttFilesStatus();
        } else if (menuScreen == 10 && "Eliminar archivos importados".contentEquals(option.getText())) {
            confirmTttClearFiles();
        } else if (menuScreen == 1
                && "Empezar".contentEquals(selectedText)) {
            transitionToEmpezarMenu();
        } else if (menuScreen == 2
                && "Jugar".contentEquals(selectedText)) {
            showSidePanel(1);
        } else if (menuScreen == 2
                && "Biblioteca".contentEquals(selectedText)) {
            showSidePanel(2);
        } else if (menuScreen == 2
                && "Gameplay".contentEquals(selectedText)) {
            showSettingsPanel(8);
        } else if (menuScreen == 2
                && "Misc".contentEquals(selectedText)) {
            showSidePanel(6);
        } else if (menuScreen == 1
                && "Mods".contentEquals(selectedText)) {
            transitionToModsMenu();
        } else if (menuScreen == 1
                && "Opciones".contentEquals(selectedText)) {
            transitionToSettingsMenu();
        } else if (menuScreen == 1
                && "Avanzado".contentEquals(selectedText)) {
            transitionToAdvancedMenu();
        } else if (menuScreen == 5) {
            if ("Extra".contentEquals(selectedText)) showModsPanel(8);
            else if ("Mods Lua".contentEquals(selectedText)) showModsPanel(1);
            else if ("Texturas".contentEquals(selectedText)) showModsPanel(2);
            else if ("Voces".contentEquals(selectedText)) showModsPanel(4);
            else if ("Escenarios".contentEquals(selectedText)) showModsPanel(5);
            else if ("Musicas".contentEquals(selectedText)) showModsPanel(6);
            else if ("Extraer personaje".contentEquals(option.getText())) showModsPanel(11);
        } else if (menuScreen == 4) {
            if ("Pantalla".contentEquals(selectedText)) showSettingsPanel(1);
            else if ("Efectos".contentEquals(selectedText)) showSettingsPanel(2);
            else if ("Sonido".contentEquals(selectedText)) showSettingsPanel(3);
            else if ("Controles".contentEquals(selectedText)) showSettingsPanel(4);
            else if ("Rendimiento".contentEquals(selectedText)) showSettingsPanel(5);
            else if ("Interfaz".contentEquals(selectedText)) showSettingsPanel(6);
            else if ("Idioma".contentEquals(selectedText)) showSettingsPanel(7);
            else if ("Importar/Exportar".contentEquals(selectedText)) showSettingsPanel(9);
        } else if (menuScreen == 3) {
            if ("Info".contentEquals(selectedText)) showSidePanel(3);
            else if ("Debug".contentEquals(selectedText)) showSidePanel(4);
            else if ("Historial".contentEquals(selectedText)) showSidePanel(5);
            else if ("Diagnóstico".contentEquals(selectedText)) showSidePanel(7);
            else if ("Experimental".contentEquals(selectedText)) showSidePanel(8);
        }
    }

    private void transitionToEmpezarMenu() {
        if (currentMenuRoot == null) return;
        clearHighlight();
        transitioning = false;
        showEmpezarMenu();
    }

    private void transitionToBudokaiTenkaichi3Menu() {
        if (currentMenuRoot == null) return;
        clearHighlight();
        transitioning = false;
        showBudokaiTenkaichi3Menu();
    }

    private void navigateBack() {
        if (isoExtracting || menuScreen == 0 || currentMenuRoot == null) return;
        if (activeSidePanel != null) {
            hideSidePanel(null);
            return;
        }
        clearHighlight();
        transitioning = false;
        if (menuScreen == 2 || menuScreen == 3 || menuScreen == 4 || menuScreen == 5) {
            showBudokaiTenkaichi3Menu();
        } else if (menuScreen == 7) {
            showLauncherPersonalizationMenu();
        } else if (menuScreen == 13 || menuScreen == 14) {
            showBudokaiTenkaichi3Menu();
        } else if (menuScreen >= 9 && menuScreen <= 12) {
            showTenkaichiTagTeamBetaMenu();
        } else {
            showMainMenu();
        }
    }


    private SharedPreferences launcherVideoPrefs() { return getSharedPreferences(PREFS_LAUNCHER_VIDEO, MODE_PRIVATE); }
    private void openLauncherVideoPicker() {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT); picker.addCategory(Intent.CATEGORY_OPENABLE); picker.setType("video/mp4");
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION); startActivityForResult(picker, REQUEST_IMPORT_LAUNCHER_VIDEO);
    }
    private void importLauncherVideo(Uri uri) {
        String name = displayName(uri);
        if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".mp4")) { Toast.makeText(this, launcherText("Selecciona un vídeo MP4 compatible."), Toast.LENGTH_LONG).show(); return; }
        File directory = new File(getExternalFilesDir(null), "launcher_video");
        if (!directory.exists() && !directory.mkdirs()) { Toast.makeText(this, launcherText("No se pudo crear la carpeta del vídeo."), Toast.LENGTH_LONG).show(); return; }
        File destination = new File(directory, "custom_background.mp4"); File temporary = new File(directory, "custom_background.mp4.tmp");
        try (InputStream input = getContentResolver().openInputStream(uri); FileOutputStream output = new FileOutputStream(temporary)) {
            if (input == null) throw new java.io.IOException("No se pudo abrir el vídeo.");
            byte[] buffer = new byte[256 * 1024]; int count; while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count); output.getFD().sync();
            if (destination.exists() && !destination.delete()) throw new java.io.IOException("No se pudo reemplazar el vídeo anterior.");
            if (!temporary.renameTo(destination)) throw new java.io.IOException("No se pudo guardar el vídeo importado.");
            launcherVideoPrefs().edit().putString(PREF_LAUNCHER_VIDEO_PATH, destination.getAbsolutePath()).putString("video_name", name).apply();
            releaseLauncherVideoPlayback(); Toast.makeText(this, launcherText("Vídeo del Launcher importado: ") + name, Toast.LENGTH_LONG).show(); showMainMenu();
        } catch (Exception error) { temporary.delete(); Toast.makeText(this, launcherText("No se pudo importar el vídeo: ") + launcherText(error.getMessage()), Toast.LENGTH_LONG).show(); }
    }

    private SharedPreferences launcherMusicPrefs() {
        return getSharedPreferences(PREFS_LAUNCHER_MUSIC, MODE_PRIVATE);
    }

    private void openLauncherMusicPicker() {
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("audio/*");
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_IMPORT_LAUNCHER_MUSIC);
    }

    private void importLauncherMusic(Uri uri) {
        String name = displayName(uri);
        String extension = ".audio";
        int dot = name.lastIndexOf('.');
        if (dot >= 0 && dot < name.length() - 1) {
            String candidate = name.substring(dot).toLowerCase(java.util.Locale.ROOT);
            if (candidate.matches("\\.(mp3|ogg|wav|m4a|aac|flac|opus)")) extension = candidate;
        }
        File directory = new File(getExternalFilesDir(null), "launcher_music");
        if (!directory.exists() && !directory.mkdirs()) {
            Toast.makeText(this, launcherText("No se pudo crear la carpeta de música."), Toast.LENGTH_LONG).show();
            return;
        }
        File destination = new File(directory, "custom_track" + extension);
        try (InputStream input = getContentResolver().openInputStream(uri);
             FileOutputStream output = new FileOutputStream(destination)) {
            if (input == null) throw new java.io.IOException("No se pudo abrir el audio.");
            byte[] buffer = new byte[64 * 1024];
            int count;
            while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            output.getFD().sync();
            launcherMusicPrefs().edit().putString(PREF_LAUNCHER_MUSIC_PATH,
                    destination.getAbsolutePath()).putString("track_name", name).apply();
            releaseLauncherMusic();
            startLauncherMusic();
            Toast.makeText(this, launcherText("Música del Launcher importada: ") + name,
                    Toast.LENGTH_LONG).show();
            showMainMenu();
        } catch (Exception error) {
            destination.delete();
            Toast.makeText(this, launcherText("No se pudo importar la canción: ") + launcherText(error.getMessage()),
                    Toast.LENGTH_LONG).show();
        }
    }

    private void startLauncherMusic() {
        if (launcherMusicPlayer != null) return;
        String path = launcherMusicPrefs().getString(PREF_LAUNCHER_MUSIC_PATH, "");
        if (path.isEmpty()) return;
        File track = new File(path);
        if (!track.isFile()) return;
        try {
            MediaPlayer player = new MediaPlayer();
            launcherMusicPlayer = player;
            player.setDataSource(track.getAbsolutePath());
            player.setLooping(true);
            boolean audioEnabled = launcherMusicPrefs().getBoolean(PREF_LAUNCHER_MUSIC_ENABLED, true);
            float audioVolume = launcherMusicPrefs().getInt(PREF_LAUNCHER_MUSIC_VOLUME, 70) / 100f;
            player.setVolume(audioEnabled ? audioVolume : 0f, audioEnabled ? audioVolume : 0f);
            player.setOnPreparedListener(prepared -> { applyLauncherMusicVolume(); prepared.start(); });
            player.setOnErrorListener((mp, what, extra) -> {
                releaseLauncherMusic();
                runOnUiThread(() -> Toast.makeText(this,
                        launcherText("No se pudo reproducir la música personalizada."), Toast.LENGTH_LONG).show());
                return true;
            });
            player.prepareAsync();
        } catch (Exception error) {
            releaseLauncherMusic();
            DiagnosticsManager.record("Error al iniciar música del Launcher: " + error.getMessage());
        }
    }

    private void releaseLauncherMusic() {
        if (launcherMusicPlayer != null) {
            try { launcherMusicPlayer.stop(); } catch (Exception ignored) { }
            try { launcherMusicPlayer.release(); } catch (Exception ignored) { }
            launcherMusicPlayer = null;
        }
    }

    private GameLibraryStore libraryStore() {
        if (libraryStore == null) libraryStore = new GameLibraryStore(this);
        return libraryStore;
    }

    private InstallationManager installationManager() {
        if (installationManager == null) installationManager = new InstallationManager(this);
        return installationManager;
    }

    private GameLibraryCatalog libraryCatalog() {
        if (libraryCatalog == null) libraryCatalog = new GameLibraryCatalog(libraryStore());
        return libraryCatalog;
    }

    private void refreshLibraryPanel() {
        if (activeSidePanel != null && currentMenuRoot != null) {
            activeSidePanel.animate().cancel();
            currentMenuRoot.removeView(activeSidePanel);
            activeSidePanel = null;
        }
        activePanel = 0;
        showSidePanel(2);
    }

    // Once an installation is complete, its source ISO is no longer needed by the game.
    // Older versions retained a second 3-4 GB copy in files/library.
    private void cleanupRedundantIsoCopies() {
        File libraryDir = storagePaths().externalLibraryDirectory();
        if (libraryDir == null) return;
        synchronized (GameLibraryStore.LOCK) {
            JSONArray entries = libraryCatalog().readEntries();
            boolean changed = false;
            for (int i = 0; i < entries.length(); i++) {
                JSONObject entry = entries.optJSONObject(i);
                if (entry == null) continue;
                String folder = entry.optString("folder", "");
                if (folder.isEmpty()) continue;
                File internalInstalled = new File(
                        new File(storagePaths().internalGameDataDirectory(), folder), ".installed");
                File externalGameData = storagePaths().externalGameDataDirectory();
                File externalInstalled = externalGameData == null ? null
                        : new File(new File(externalGameData, folder), ".installed");
                if (!internalInstalled.isFile() && (externalInstalled == null || !externalInstalled.isFile())) continue;
                String sourcePath = entry.optString("path", "");
                if (!sourcePath.isEmpty()) {
                    boolean removePath = false;
                    try {
                        File source = new File(sourcePath).getCanonicalFile();
                        File allowedDir = libraryDir.getCanonicalFile();
                        if (source.getParentFile() != null
                                && source.getParentFile().equals(allowedDir)) {
                            if (!source.exists()) {
                                removePath = true;
                            } else if (source.isFile()) {
                                if (source.delete()) {
                                    removePath = true;
                                    DiagnosticsManager.record("ISO original eliminada tras verificar la instalación: "
                                            + source.getName());
                                } else {
                                    DiagnosticsManager.record("No se pudo eliminar la ISO original redundante: "
                                            + source.getName());
                                }
                            }
                        } else {
                            // The launcher does not own files outside its ISO library.
                            removePath = true;
                        }
                    } catch (Exception error) {
                        DiagnosticsManager.record("No se pudo verificar la ruta de una ISO antigua: "
                                + error.getMessage());
                    }
                    if (removePath) {
                        entry.remove("path");
                        changed = true;
                    }
                }
            }
            if (changed) {
                libraryStore().saveEntries(entries);
            }
        }
    }

    private void confirmDeleteLibraryEntry(String name, String folder) {
        if (isoExtracting) return;
        if (folder == null || !folder.matches("iso [0-9]+")) {
            Toast.makeText(this, launcherText("No se pudo validar la instalación seleccionada."), Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle(launcherText("Eliminar ISO de la biblioteca"))
                .setNegativeButton(launcherText("CANCELAR"), null)
                .setPositiveButton(launcherText("ELIMINAR"), (dialog, which) -> {
                    if (isoExtracting) return;
                    isoExtracting = true;
                    showExtractionProgress();
                    updateIsoProgressPhase("ELIMINANDO ISO", 0, true);
                    final android.content.Context appContext = getApplicationContext();
                    Thread deletionWorker = new Thread(() -> {
                        Exception failure = null;
                        try {
                            AndroidStoragePaths paths = new AndroidStoragePaths(appContext);
                            InstallationManager manager = new InstallationManager(appContext);
                            File internalRoot = paths.internalGameDataDirectory();
                            File externalRoot = paths.externalGameDataDirectory();
                            File internalInstall = new File(internalRoot, folder);
                            File externalInstall = externalRoot == null ? null : new File(externalRoot, folder);
                            long totalBytes = manager.libraryInstallDirectorySize(internalRoot, internalInstall);
                            if (externalInstall != null) {
                                totalBytes += manager.libraryInstallDirectorySize(externalRoot, externalInstall);
                            }
                            final long deletionTotal = totalBytes;
                            final long[] deletedBytes = {0L};
                            final java.util.concurrent.atomic.AtomicInteger lastPercent =
                                    new java.util.concurrent.atomic.AtomicInteger(-1);
                            InstallationManager.DeletionProgressListener progress = (deleted, total) -> {
                                int percent = total > 0
                                        ? (int) Math.min(100L, deleted * 100L / total) : -1;
                                if (percent == lastPercent.getAndSet(percent)) return;
                                runOnUiThread(() -> {
                                    if (!isFinishing() && !isDestroyed()) {
                                        updateIsoProgressPhase("ELIMINANDO ISO", percent, total <= 0);
                                    }
                                });
                            };

                            if (!manager.deleteLibraryInstallDirectory(internalRoot, internalInstall,
                                    progress, deletionTotal, deletedBytes)
                                    || (externalInstall != null
                                    && !manager.deleteLibraryInstallDirectory(externalRoot, externalInstall,
                                    progress, deletionTotal, deletedBytes))) {
                                throw new java.io.IOException("No se pudieron eliminar todos los archivos de la instalación.");
                            }

                            synchronized (GameLibraryStore.LOCK) {
                                GameLibraryStore store = new GameLibraryStore(appContext);
                                GameLibraryCatalog catalog = new GameLibraryCatalog(store);
                                if (!store.removeFolder(catalog.withoutFolder(folder), folder)) {
                                    throw new java.io.IOException("No se pudo actualizar la biblioteca.");
                                }
                            }
                        } catch (Exception error) {
                            failure = error;
                            DiagnosticsManager.record("Error al eliminar una instalación de la biblioteca: "
                                    + error.getMessage());
                        }

                        final Exception deletionError = failure;
                        runOnUiThread(() -> {
                            if (isFinishing() || isDestroyed()) return;
                            isoExtracting = false;
                            hideExtractionProgress();
                            if (deletionError == null) {
                                Toast.makeText(this, launcherText("ISO eliminada de la biblioteca."), Toast.LENGTH_SHORT).show();
                            } else {
                                Toast.makeText(this, launcherText("No se pudo eliminar la ISO: ")
                                        + launcherText(deletionError.getMessage()), Toast.LENGTH_LONG).show();
                            }
                            refreshLibraryPanel();
                        });
                    }, "DragonLR-ISO-Delete");
                    try {
                        deletionWorker.start();
                    } catch (RuntimeException error) {
                        isoExtracting = false;
                        hideExtractionProgress();
                        DiagnosticsManager.record("No se pudo iniciar el borrado de la ISO: " + error.getMessage());
                        Toast.makeText(this, launcherText("No se pudo iniciar la eliminación de la ISO."),
                                Toast.LENGTH_LONG).show();
                    }
                }).show();
    }


    private void selectLibraryEntry(String folder) {
        if (isoExtracting) return;
        libraryStore().selectFolder(folder);
        refreshLibraryPanel();
        Toast.makeText(this, launcherText("ISO seleccionada."), Toast.LENGTH_SHORT).show();
    }

    private JSONObject selectedLibraryEntry() {
        return libraryCatalog().selectedEntry();
    }

    private void launchSelectedGame() {
        if (isoExtracting) return;
        JSONObject entry = selectedLibraryEntry();
        if (entry == null) {
            Toast.makeText(this, launcherText("Primero importa y selecciona una ISO en Biblioteca."), Toast.LENGTH_LONG).show();
            return;
        }
        String folder = entry.optString("folder", "");
        if (folder.isEmpty() || !installationManager().isInstalled(folder)) {
            Toast.makeText(this, launcherText("Esta ISO todavía no está extraída. Vuelve a importarla desde Biblioteca."), Toast.LENGTH_LONG).show();
            return;
        }
        DiagnosticsManager.record("Iniciando juego desde la instalación: " + folder);
        Intent game = new Intent(this, GameActivity.class);
        game.putExtra(EXTRA_INSTALL_FOLDER, folder);
        game.putExtra("dragonlr.diagnostic.path", DiagnosticsManager.activeLogPath(this));
        // Used only for TLOT-gated native startup diagnostics.
        game.putExtra("dragonlr.tlot.enabled", isTlotIsoIdentificationEnabled());
        DriverPackageManager.LaunchConfig gpuDriver = DriverPackageManager.getSelectedLaunchConfig(this);
        if (gpuDriver != null) {
            game.putExtra("dragonlr.gpu.driver", gpuDriver.id);
            game.putExtra("dragonlr.gpu.driver_dir", gpuDriver.directory);
            game.putExtra("dragonlr.gpu.driver_library", gpuDriver.libraryName);
            game.putExtra("dragonlr.gpu.hook_dir", gpuDriver.hookLibraryDirectory);
            game.putExtra("dragonlr.gpu.redirect_dir", gpuDriver.redirectDirectory);
            DiagnosticsManager.record("Vulkan driver requested: " + gpuDriver.id +
                    " library=" + gpuDriver.libraryName);
        } else {
            if (!"system".equals(DriverPackageManager.getSelectedDriverId(this))) {
                DriverPackageManager.selectSystemDriver(this);
                DiagnosticsManager.record("Selected custom Vulkan driver is unavailable; reverting to system profile.");
            }
            game.putExtra("dragonlr.gpu.driver", "system");
        }
        DiagnosticsManager.record("Lanzando motor nativo. Instalacion: " + folder);
        startActivity(game);
    }


    private void openIsoPicker() {
        if (isoExtracting) return;
        Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        picker.addCategory(Intent.CATEGORY_OPENABLE);
        picker.setType("*/*");
        picker.putExtra(Intent.EXTRA_MIME_TYPES, new String[] {
                "application/x-iso9660-image", "application/octet-stream"
        });
        picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(picker, REQUEST_IMPORT_ISO);
    }

    private String displayName(Uri uri) {
        String name = null;
        try (Cursor cursor = getContentResolver().query(uri,
                new String[] { android.provider.OpenableColumns.DISPLAY_NAME }, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                int index = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (index >= 0) name = cursor.getString(index);
            }
        } catch (Exception ignored) { }
        if (name == null || name.trim().isEmpty()) name = "Budokai Tenkaichi 3.iso";
        return name;
    }



    private void importIso(Uri uri) {
        if (!IsoExtractionService.tryBeginRequest()) {
            Toast.makeText(this, launcherText("Ya hay una importación ISO en curso."), Toast.LENGTH_SHORT).show();
            return;
        }
        final String originalName = displayName(uri);
        final android.content.Context appContext = getApplicationContext();
        final File libraryDirectory = new AndroidStoragePaths(appContext).externalLibraryDirectory();
        final android.content.ContentResolver resolver = appContext.getContentResolver();
        final WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);
        showExtractionProgress();
        updateIsoProgressPhase("COPIANDO ISO", 0, false);
        Thread importWorker = new Thread(() -> {
            try {
                final File copiedIso = IsoImportService.copy(
                        resolver, libraryDirectory, uri, originalName,
                        new GameLibraryCatalog(new GameLibraryStore(appContext)).referencedIsoNames(),
                        (copied, total) -> {
                            LauncherActivity activity = activityRef.get();
                            if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                                int percent = total > 0 ? (int) Math.min(100, copied * 100L / total) : -1;
                                activity.runOnUiThread(() -> {
                                    LauncherActivity current = activityRef.get();
                                    if (current != null && !current.isFinishing() && !current.isDestroyed()) {
                                        current.updateIsoProgressPhase("COPIANDO ISO", percent, total <= 0);
                                    }
                                });
                            }
                        });
                LauncherActivity activity = activityRef.get();
                if (activity == null || activity.isFinishing() || activity.isDestroyed()) {
                    copiedIso.delete();
                    IsoExtractionService.endRequest();
                    return;
                }
                activity.runOnUiThread(() -> {
                    LauncherActivity current = activityRef.get();
                    if (current == null || current.isFinishing() || current.isDestroyed()) {
                        copiedIso.delete();
                        IsoExtractionService.endRequest();
                        return;
                    }
                    current.beginIsoExtraction(copiedIso, originalName, current.isFlexibleIsoIdentificationEnabled(), current.isTlotIsoIdentificationEnabled(), current.isTlotAlternateEnabled(), current.isTlotIgnoreZeroOffsetsEnabled());
                });
            } catch (Throwable error) {
                // Errors must release the request too, or imports stay blocked until the process dies.
                IsoExtractionService.endRequest();
                final String message = error.getMessage() != null ? error.getMessage() : "error de lectura";
                LauncherActivity activity = activityRef.get();
                if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                    activity.runOnUiThread(() -> {
                        LauncherActivity current = activityRef.get();
                        if (current != null && !current.isFinishing() && !current.isDestroyed()) {
                            current.isoExtracting = false;
                            current.hideExtractionProgress();
                            Toast.makeText(current, launcherText("No se pudo importar la ISO: ")
                                    + current.launcherText(message), Toast.LENGTH_LONG).show();
                        }
                    });
                }
            }
        }, "DragonLR-ISO-Import");
        try {
            importWorker.start();
        } catch (RuntimeException error) {
            IsoExtractionService.endRequest();
            hideExtractionProgress();
            Toast.makeText(this, launcherText("No se pudo iniciar la importación ISO."), Toast.LENGTH_LONG).show();
        }
    }

    private static final String PREFS_ISO_IMPORT = "dragonlr_iso_import";
    private static final String KEY_ISO_FLEXIBLE_IDENTIFICATION = "flexible_identification";
    private static final String KEY_TLOT_ISO_IDENTIFICATION = "tlot_identification";
    private static final String KEY_TLOT_ALTERNATE = "tlot_alternate";
    private static final String KEY_TLOT_IGNORE_ZERO_OFFSETS = "tlot_ignore_zero_offsets";

    private boolean isFlexibleIsoIdentificationEnabled() {
        return getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE)
                .getBoolean(KEY_ISO_FLEXIBLE_IDENTIFICATION, false);
    }

    private void addIsoIdentificationSwitch(LinearLayout content) {
        final boolean initialEnabled = isFlexibleIsoIdentificationEnabled();
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(14), dp(7), dp(12), dp(7));
        row.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
        row.setFocusable(true);
        row.setClickable(true);

        TextView label = createPanelText("Decompilación flexible", 14, NORMAL_COLOR);
        label.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(label, new LinearLayout.LayoutParams(0, dp(48), 1f));

        TextView state = createPanelText(initialEnabled ? "ON" : "OFF", 12,
                initialEnabled ? HIGHLIGHT_COLOR : Color.LTGRAY);
        state.setGravity(Gravity.CENTER);
        state.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        state.setPadding(dp(8), 0, dp(8), 0);
        row.addView(state, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));

        Switch toggle = new Switch(this);
        toggle.setTextOn("");
        toggle.setTextOff("");
        toggle.setShowText(false);
        toggle.setChecked(initialEnabled);
        toggle.setContentDescription(launcherText("Decompilación flexible"));
        toggle.setThumbTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { HIGHLIGHT_COLOR, Color.LTGRAY }));
        toggle.setTrackTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { Color.argb(190, 255, 183, 35), Color.argb(150, 220, 220, 220) }));
        row.addView(toggle, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));

        toggle.setOnCheckedChangeListener((button, checked) -> {
            getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE).edit()
                    .putBoolean(KEY_ISO_FLEXIBLE_IDENTIFICATION, checked).commit();
            state.setText(checked ? "ON" : "OFF");
            state.setTextColor(checked ? HIGHLIGHT_COLOR : Color.LTGRAY);
        });
        row.setOnClickListener(v -> toggle.setChecked(!toggle.isChecked()));

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(12);
        content.addView(row, params);
    }

    // Experimental VOL modes are temporarily disabled; ignore stale saved preferences.
    private boolean isTlotAlternateEnabled() { return false; }

    private boolean isTlotIgnoreZeroOffsetsEnabled() { return false; }

    private boolean isTlotIsoIdentificationEnabled() {
        return getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE)
                .getBoolean(KEY_TLOT_ISO_IDENTIFICATION, false);
    }

    private void addTlotIdentificationSwitch(LinearLayout content) {
        final boolean initialEnabled = isTlotIsoIdentificationEnabled();
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(14), dp(7), dp(12), dp(7));
        row.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
        row.setFocusable(true);
        row.setClickable(true);

        TextView label = createPanelText("TLOT", 14, NORMAL_COLOR);
        label.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(label, new LinearLayout.LayoutParams(0, dp(48), 1f));

        TextView state = createPanelText(initialEnabled ? "ON" : "OFF", 12,
                initialEnabled ? HIGHLIGHT_COLOR : Color.LTGRAY);
        state.setGravity(Gravity.CENTER);
        state.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        state.setPadding(dp(8), 0, dp(8), 0);
        row.addView(state, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));

        Switch toggle = new Switch(this);
        toggle.setTextOn("");
        toggle.setTextOff("");
        toggle.setShowText(false);
        toggle.setChecked(initialEnabled);
        toggle.setContentDescription(launcherText("TLOT"));
        toggle.setThumbTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { HIGHLIGHT_COLOR, Color.LTGRAY }));
        toggle.setTrackTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { Color.argb(190, 255, 183, 35), Color.argb(150, 220, 220, 220) }));
        row.addView(toggle, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));

        toggle.setOnCheckedChangeListener((button, checked) -> {
            getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE).edit()
                    .putBoolean(KEY_TLOT_ISO_IDENTIFICATION, checked).commit();
            state.setText(checked ? "ON" : "OFF");
            state.setTextColor(checked ? HIGHLIGHT_COLOR : Color.LTGRAY);
        });
        row.setOnClickListener(v -> toggle.setChecked(!toggle.isChecked()));

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(12);
        content.addView(row, params);
    }

    private void addTlotAlternateSwitch(LinearLayout content) {
        final boolean initialEnabled = isTlotAlternateEnabled();
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(14), dp(7), dp(12), dp(7));
        row.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
        row.setFocusable(true);
        row.setClickable(true);
        TextView label = createPanelText("TLOT alterno", 14, NORMAL_COLOR);
        label.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(label, new LinearLayout.LayoutParams(0, dp(48), 1f));
        TextView state = createPanelText(initialEnabled ? "ON" : "OFF", 12,
                initialEnabled ? HIGHLIGHT_COLOR : Color.LTGRAY);
        state.setGravity(Gravity.CENTER);
        state.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        state.setPadding(dp(8), 0, dp(8), 0);
        row.addView(state, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));
        Switch toggle = new Switch(this);
        toggle.setTextOn(""); toggle.setTextOff(""); toggle.setShowText(false);
        toggle.setChecked(initialEnabled);
        toggle.setContentDescription(launcherText("TLOT alterno"));
        toggle.setThumbTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { HIGHLIGHT_COLOR, Color.LTGRAY }));
        toggle.setTrackTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { Color.argb(190, 255, 183, 35), Color.argb(150, 220, 220, 220) }));
        row.addView(toggle, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));
        toggle.setOnCheckedChangeListener((button, checked) -> {
            getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE).edit()
                    .putBoolean(KEY_TLOT_ALTERNATE, checked).commit();
            state.setText(checked ? "ON" : "OFF");
            state.setTextColor(checked ? HIGHLIGHT_COLOR : Color.LTGRAY);
        });
        row.setOnClickListener(v -> toggle.setChecked(!toggle.isChecked()));
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(12);
        content.addView(row, params);
    }

    private void addTlotIgnoreZeroOffsetsSwitch(LinearLayout content) {
        final boolean initialEnabled = isTlotIgnoreZeroOffsetsEnabled();
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(14), dp(7), dp(12), dp(7));
        row.setBackground(panelBackground(Color.argb(35, 255, 255, 255), 8));
        row.setFocusable(true);
        row.setClickable(true);
        TextView label = createPanelText("Ignorar ceros", 14, NORMAL_COLOR);
        label.setGravity(Gravity.CENTER_VERTICAL);
        row.addView(label, new LinearLayout.LayoutParams(0, dp(48), 1f));
        TextView state = createPanelText(initialEnabled ? "ON" : "OFF", 12,
                initialEnabled ? HIGHLIGHT_COLOR : Color.LTGRAY);
        state.setGravity(Gravity.CENTER);
        state.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        state.setPadding(dp(8), 0, dp(8), 0);
        row.addView(state, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));
        Switch toggle = new Switch(this);
        toggle.setTextOn(""); toggle.setTextOff(""); toggle.setShowText(false);
        toggle.setChecked(initialEnabled);
        toggle.setContentDescription(launcherText("Ignorar ceros"));
        toggle.setThumbTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { HIGHLIGHT_COLOR, Color.LTGRAY }));
        toggle.setTrackTintList(new ColorStateList(
                new int[][] { new int[] { android.R.attr.state_checked }, new int[] {} },
                new int[] { Color.argb(190, 255, 183, 35), Color.argb(150, 220, 220, 220) }));
        row.addView(toggle, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(48)));
        toggle.setOnCheckedChangeListener((button, checked) -> {
            getSharedPreferences(PREFS_ISO_IMPORT, MODE_PRIVATE).edit()
                    .putBoolean(KEY_TLOT_IGNORE_ZERO_OFFSETS, checked).commit();
            state.setText(checked ? "ON" : "OFF");
            state.setTextColor(checked ? HIGHLIGHT_COLOR : Color.LTGRAY);
        });
        row.setOnClickListener(v -> toggle.setChecked(!toggle.isChecked()));
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        params.topMargin = dp(12);
        content.addView(row, params);
    }

    private void beginIsoExtraction(File iso, String originalName, boolean flexible, boolean tlot, boolean tlotAlternate, boolean tlotIgnoreZeroOffsets) {
        if (isoExtracting) {
            iso.delete();
            IsoExtractionService.endRequest();
            return;
        }
        isoExtracting = true;
        updateIsoProgressPhase("EXTRAYENDO ISO", 0, false);
        final android.content.Context appContext = getApplicationContext();
        final File nativeRoot = new AndroidStoragePaths(appContext).internalFilesDirectory();
        final WeakReference<LauncherActivity> activityRef = new WeakReference<>(this);

        Thread extractionWorker = new Thread(() -> {
            final IsoExtractionService.Result result;
            try {
                File installerLog = DiagnosticsManager.createInstallerLog(appContext);
                DiagnosticsManager.record("Inicio de diagnóstico de instalación ISO: " + originalName);
                result = IsoExtractionService.extractNext(new InstallationManager(appContext),
                        new GameLibraryCatalog(new GameLibraryStore(appContext)).readEntries(),
                        nativeRoot, iso, installerLog.getAbsolutePath(), flexible, tlot, tlotAlternate, tlotIgnoreZeroOffsets, new IsoExtractionService.ProgressListener() {
                            @Override public void onProgress(int percent) {
                                LauncherActivity activity = activityRef.get();
                                if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                                    activity.runOnUiThread(() -> {
                                        LauncherActivity current = activityRef.get();
                                        if (current != null && !current.isFinishing() && !current.isDestroyed()) {
                                            current.updateIsoProgressPhase("EXTRAYENDO ISO", percent, false);
                                        }
                                    });
                                }
                            }
                            @Override public void onPhase(String phase) {
                                LauncherActivity activity = activityRef.get();
                                if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                                    activity.runOnUiThread(() -> {
                                        LauncherActivity current = activityRef.get();
                                        if (current != null && !current.isFinishing() && !current.isDestroyed()) {
                                            String label = "verifying".equals(phase)
                                                    ? "VERIFICANDO ARCHIVOS" : "FINALIZANDO INSTALACIÓN";
                                            current.updateIsoProgressPhase(label, -1, true);
                                        }
                                    });
                                }
                            }
                        });
                DiagnosticsManager.record(result.success
                        ? "Extracción ISO completada."
                        : "Extracción ISO detenida: " + result.error);
                if (result.success) {
                    // Persist the entry first: the ISO copy is kept unless the install is registered.
                    new GameLibraryCatalog(new GameLibraryStore(appContext))
                            .addInstalledEntry(originalName, result.installFolder);
                    if (iso.isFile() && !iso.delete()) {
                        DiagnosticsManager.record("No se pudo eliminar la ISO temporal tras extraer: "
                                + iso.getName());
                    }
                }
            } catch (Throwable error) {
                // Preserve the source ISO: native extraction may still be using it after an unexpected Java failure.
                LauncherActivity activity = activityRef.get();
                if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                    activity.runOnUiThread(() -> {
                        LauncherActivity current = activityRef.get();
                        if (current == null || current.isFinishing() || current.isDestroyed()) return;
                        current.isoExtracting = false;
                        current.hideExtractionProgress();
                        Toast.makeText(current, launcherText("La instalación de la ISO falló: ")
                                + launcherText(error.getMessage()), Toast.LENGTH_LONG).show();
                    });
                }
                return;
            } finally {
                IsoExtractionService.endRequest();
            }

            LauncherActivity activity = activityRef.get();
            if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
                activity.runOnUiThread(() -> {
                    LauncherActivity current = activityRef.get();
                    if (current == null || current.isFinishing() || current.isDestroyed()) return;
                    current.isoExtracting = false;
                    current.hideExtractionProgress();
                    if (result.success) {
                        Toast.makeText(current, launcherText("ISO extraída y añadida a la biblioteca."),
                                Toast.LENGTH_LONG).show();
                        if (current.activePanel == 2) current.refreshLibraryPanel();
                    } else {
                        Toast.makeText(current, launcherText("No se pudo extraer la ISO: ")
                                + launcherText(result.error.isEmpty() ? "error desconocido" : result.error),
                                Toast.LENGTH_LONG).show();
                    }
                });
            }
        }, "DragonLR-ISO-Extract");
        try {
            extractionWorker.start();
        } catch (RuntimeException error) {
            isoExtracting = false;
            IsoExtractionService.endRequest();
            hideExtractionProgress();
            Toast.makeText(this, launcherText("No se pudo iniciar el proceso de extracción."), Toast.LENGTH_LONG).show();
        }
    }

    private void showExtractionProgress() {
        if (currentMenuRoot == null) return;
        extractionProgressView = new LinearLayout(this);
        extractionProgressView.setOrientation(LinearLayout.VERTICAL);
        extractionProgressView.setPadding(dp(12), dp(8), dp(12), dp(8));
        extractionProgressView.setBackground(panelBackground(Color.argb(190, 8, 10, 17), 8));

        extractionProgressLabel = createPanelText("COPIANDO ISO · PREPARANDO", 12, HIGHLIGHT_COLOR);
        extractionProgressView.addView(extractionProgressLabel,
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        extractionProgressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        extractionProgressBar.setMax(100);
        extractionProgressBar.setIndeterminate(true);
        extractionProgressBar.setVisibility(View.VISIBLE);
        extractionProgressBar.setMinimumHeight(dp(10));
        extractionProgressBar.setProgress(0);
        extractionProgressBar.setProgressTintList(ColorStateList.valueOf(HIGHLIGHT_COLOR));
        extractionProgressBar.setProgressBackgroundTintList(ColorStateList.valueOf(Color.argb(90, 255, 255, 255)));
        extractionProgressView.addView(extractionProgressBar,
                new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, dp(12)));

        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                Math.min(getResources().getDisplayMetrics().widthPixels - dp(32), dp(360)),
                FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER);
        params.leftMargin = dp(16);
        params.rightMargin = dp(16);
        extractionProgressView.setElevation(dp(16));
        extractionProgressView.setVisibility(View.VISIBLE);
        currentMenuRoot.addView(extractionProgressView, params);
        extractionProgressView.bringToFront();
    }

    private void updateIsoProgressPhase(String phase, int percent, boolean indeterminate) {
        if (extractionProgressBar == null || extractionProgressLabel == null) return;
        extractionProgressLabel.setText(launcherText(indeterminate || percent < 0
                ? phase + " · EN CURSO" : phase + " · " + percent + "%"));
        extractionProgressBar.setIndeterminate(indeterminate || percent < 0);
        if (!indeterminate && percent >= 0) extractionProgressBar.setProgress(Math.max(0, Math.min(100, percent)));
        extractionProgressView.setVisibility(View.VISIBLE);
        extractionProgressView.bringToFront();
    }

    private void hideExtractionProgress() {
        if (extractionProgressView != null && currentMenuRoot != null) {
            currentMenuRoot.removeView(extractionProgressView);
        }
        extractionProgressView = null;
        extractionProgressBar = null;
        extractionProgressLabel = null;
    }

    private void deleteRecursively(File file) {
        ModFileStore.deleteRecursively(file);
    }
    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQUEST_TTT_GAME_ISO) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                importTttIsoFile(data.getData());
            }
            return;
        }
        if (requestCode == REQUEST_TTT_EBOOT_ORIGINAL || requestCode == REQUEST_TTT_EBOOT_DECRYPTED) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                importTttBootFile(data.getData(), requestCode == REQUEST_TTT_EBOOT_DECRYPTED);
            }
            return;
        }
        if (requestCode == REQUEST_INSTALL_CHARACTER) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                Uri uri = data.getData();
                File mods = sharedModsDirectory();
                new Thread(() -> {
                    CharacterReplacementInstaller.Result result;
                    try (InputStream input = getContentResolver().openInputStream(uri)) {
                        result = mods == null || input == null
                                ? new CharacterReplacementInstaller.Result(false, "No se pudo abrir el paquete o la carpeta de mods.")
                                : CharacterReplacementInstaller.install(mods, input);
                    } catch (Exception error) {
                        result = new CharacterReplacementInstaller.Result(false, "No se pudo leer el paquete: " + error.getMessage());
                    }
                    DiagnosticsManager.record("Paquete de personaje: " + result.message);
                    CharacterReplacementInstaller.Result shown = result;
                    runOnUiThread(() -> {
                        new AlertDialog.Builder(this).setTitle(launcherText("Instalar paquete de personaje"))
                                .setMessage(launcherText(shown.message) + (shown.ok ? "\n\n" + launcherText("Experimental: se aplica al iniciar el juego. Si el juego falla, quita el reemplazo desde este mismo panel.") : ""))
                                .setPositiveButton(launcherText("Aceptar"), null).show();
                        if (menuScreen == 3 && activePanel == 9) refreshSidePanel(9);
                    });
                }, "dragonlr-character-install").start();
            }
            return;
        }
        if (requestCode == REQUEST_EXPORT_LANGUAGE_TEMPLATE) {
            File source = pendingTemplateSource;
            pendingTemplateSource = null;
            if (resultCode == RESULT_OK && data != null && data.getData() != null && source != null) {
                try (java.io.OutputStream output = getContentResolver().openOutputStream(data.getData(), "wt")) {
                    if (output == null) throw new java.io.IOException("No se pudo abrir el destino.");
                    TranslationInstaller.copyTo(source, output);
                    Toast.makeText(this, launcherText("Plantilla exportada. Traduce los campos \"text\" y cambia locale y name."), Toast.LENGTH_LONG).show();
                } catch (Exception error) {
                    DiagnosticsManager.record("Error exportando plantilla: " + error.getMessage());
                    Toast.makeText(this, launcherText("No se pudo exportar la plantilla."), Toast.LENGTH_LONG).show();
                }
            }
            return;
        }
        if (requestCode == REQUEST_IMPORT_LANGUAGE) {
            if (resultCode == RESULT_OK && data != null) {
                List<Uri> uris = new ArrayList<>();
                ClipData clip = data.getClipData();
                if (clip != null) {
                    for (int i = 0; i < clip.getItemCount(); i++) {
                        if (clip.getItemAt(i).getUri() != null) uris.add(clip.getItemAt(i).getUri());
                    }
                } else if (data.getData() != null) {
                    uris.add(data.getData());
                }
                if (!uris.isEmpty()) importLanguageFiles(uris);
            }
            return;
        }
        if (requestCode == REQUEST_EXPORT_CONFIG) {
            String json = pendingConfigExport;
            pendingConfigExport = null;
            if (resultCode == RESULT_OK && data != null && data.getData() != null && json != null) {
                try (java.io.OutputStream output = getContentResolver().openOutputStream(data.getData(), "wt")) {
                    if (output == null) throw new java.io.IOException("No se pudo abrir el destino.");
                    output.write(json.getBytes("UTF-8"));
                    Toast.makeText(this, launcherText("Configuración exportada."), Toast.LENGTH_SHORT).show();
                } catch (Exception error) {
                    DiagnosticsManager.record("Error exportando configuración: " + error.getMessage());
                    Toast.makeText(this, launcherText("No se pudo exportar la configuración."), Toast.LENGTH_LONG).show();
                }
            }
            return;
        }
        if (requestCode == REQUEST_IMPORT_CONFIG) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                try (InputStream input = getContentResolver().openInputStream(data.getData())) {
                    JSONObject root = input == null ? null : ConfigProfiles.parse(input);
                    if (root == null) {
                        Toast.makeText(this, launcherText("El archivo no es una configuración de DragonLR."), Toast.LENGTH_LONG).show();
                    } else {
                        confirmApplyConfig(root, "el archivo importado");
                    }
                } catch (Exception error) {
                    DiagnosticsManager.record("Error leyendo configuración: " + error.getMessage());
                    Toast.makeText(this, launcherText("No se pudo leer el archivo."), Toast.LENGTH_LONG).show();
                }
            }
            return;
        }
        if ((requestCode == REQUEST_MOD_FILES || requestCode == REQUEST_MOD_FOLDER)
                && resultCode == RESULT_OK && data != null) {
            if (requestCode == REQUEST_MOD_FOLDER) {
                Uri selectedFolder = data.getData();
                if (selectedFolder == null) return;
                try {
                    getContentResolver().takePersistableUriPermission(
                            selectedFolder, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                } catch (SecurityException ignored) { }
                importModFolder(selectedFolder, pendingModSection);
            } else {
                List<Uri> selectedFiles = new ArrayList<>();
                ClipData clipData = data.getClipData();
                if (clipData != null) {
                    for (int i = 0; i < clipData.getItemCount(); i++) {
                        Uri item = clipData.getItemAt(i).getUri();
                        if (item != null && !selectedFiles.contains(item)) {
                            selectedFiles.add(item);
                        }
                    }
                } else if (data.getData() != null) {
                    selectedFiles.add(data.getData());
                }
                if (selectedFiles.isEmpty()) return;
                for (Uri selectedFile : selectedFiles) {
                    try {
                        getContentResolver().takePersistableUriPermission(
                                selectedFile, Intent.FLAG_GRANT_READ_URI_PERMISSION);
                    } catch (SecurityException ignored) { }
                }
                importSelectedModFiles(selectedFiles, pendingModSection);
            }
            return;
        }
        if (requestCode == REQUEST_IMPORT_LAUNCHER_VIDEO && resultCode == RESULT_OK
                && data != null && data.getData() != null) { importLauncherVideo(data.getData()); return; }
        if (requestCode == REQUEST_IMPORT_LAUNCHER_MUSIC && resultCode == RESULT_OK
                && data != null && data.getData() != null) {
            importLauncherMusic(data.getData());
            return;
        }
        if (requestCode == REQUEST_SAVE_LOG && resultCode == RESULT_OK && data != null && data.getData() != null) {
            try (java.io.OutputStream output = getContentResolver().openOutputStream(data.getData())) {
                if (output != null) output.write(pendingLogText.getBytes("UTF-8"));
                Toast.makeText(this, launcherText("Registro guardado como .txt."), Toast.LENGTH_SHORT).show();
            } catch (Exception error) {
                Toast.makeText(this, launcherText("No se pudo guardar el registro."), Toast.LENGTH_LONG).show();
            }
            pendingLogText = "";
            return;
        }
        if (resultCode != RESULT_OK || data == null) return;
        if (requestCode != REQUEST_IMPORT_ISO) return;
        Uri uri = data.getData();
        if (uri == null) return;
        try {
            getContentResolver().takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException ignored) { }
        importIso(uri);
    }

    @Override
    public void onBackPressed() {
        if (!transitioning && menuScreen > 0) {
            navigateBack();
        }
        // On the first launcher screen, keep the app open instead of exiting.
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    @Override
    protected void onResume() {
        super.onResume();
        DiagnosticsManager.record("Launcher en primer plano.");
        DiagnosticsManager.importNativeLog(this);
        startLauncherMusic();
        if (launcherVideoPlayer != null && launcherVideoPrepared) {
            try { if (!launcherVideoPlayer.isPlaying()) launcherVideoPlayer.start(); } catch (Exception ignored) { }
        } else if (launcherVideoTexture != null && launcherVideoTexture.isAvailable()) {
            startLauncherVideoPlayback(launcherVideoTexture.getSurfaceTexture());
        }
        if (menuScreen == 3 && activePanel == 5 && activeSidePanel != null) {
            refreshSidePanel(5);
        }
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        DiagnosticsManager.installCrashHandler(this);
        DiagnosticsManager.startSession(this);
        DiagnosticsManager.record("Launcher iniciado.");
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        launcherTypeface = Typeface.createFromAsset(
                getAssets(), "fonts/Barge-Black.otf");
        applyImmersiveMode();
        launcherContentHost = new FrameLayout(this);
        launcherContentHost.setBackgroundColor(Color.BLACK);
        setContentView(launcherContentHost);
        DiagnosticsManager.importNativeLog(this);
        cleanupRedundantIsoCopies();
        migrateDownloadsToPrivateStorage();
        showMainMenu();
        startLauncherMusic();
    }

    /** Earlier versions saved downloaded Extra modules and map packs in the shared folders; they now live in private storage. */
    private void migrateDownloadsToPrivateStorage() {
        final android.content.Context appContext = getApplicationContext();
        new Thread(() -> {
            String moved = PrivateContentMigration.run(appContext);
            if (!moved.isEmpty()) {
                DiagnosticsManager.record("Descargas movidas al almacenamiento privado de la app: " + moved + ".");
            }
        }, "DragonLR-PrivateContent-Migration").start();
    }

    @Override
    protected void onPause() {
        releaseLauncherMusic();
        if (launcherVideoPlayer != null) {
            try { launcherVideoPlayer.pause(); } catch (Exception ignored) { }
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        releaseLauncherMusic();
        releaseLauncherVideoPlayback();
        launcherArtworkBitmaps = null;
        launcherVideoOverlayBitmap = null;
        submenuArtworkBitmap = null;
        DiagnosticsManager.record("Launcher Activity destruida; el registro unificado permanece abierto.");
        super.onDestroy();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) applyImmersiveMode();
        else clearHighlight();
    }
}