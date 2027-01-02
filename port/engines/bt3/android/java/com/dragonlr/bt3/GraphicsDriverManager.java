package com.dragonlr.bt3;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Intent;
import android.content.pm.FeatureInfo;
import android.content.pm.PackageManager;
import android.content.res.ConfigurationInfo;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.os.Build;
import android.provider.Settings;

import java.util.Locale;

/**
 * Read-only graphics stack inspection for the launcher.
 *
 * This class deliberately does not copy native driver libraries or attempt to replace
 * Android's vendor graphics stack. Loading a different ICD/driver requires platform support
 * and a device-specific integration; an ordinary app cannot safely replace the system driver.
 */
public final class GraphicsDriverManager {
    private GraphicsDriverManager() { }

    public static String getReport(Activity activity) {
        StringBuilder report = new StringBuilder();
        report.append("GPU / RENDERER\n");
        String[] gl = queryOpenGl();
        report.append("Fabricante: ").append(unknownIfEmpty(gl[0])).append('\n');
        report.append("Renderer: ").append(unknownIfEmpty(gl[1])).append('\n');
        report.append("OpenGL ES: ").append(unknownIfEmpty(gl[2])).append("\n\n");

        report.append("DISPOSITIVO\n");
        report.append("SoC: ").append(socModel()).append('\n');
        report.append("Hardware: ").append(unknownIfEmpty(Build.HARDWARE)).append('\n');
        report.append("Android: ").append(Build.VERSION.RELEASE)
                .append(" (API ").append(Build.VERSION.SDK_INT).append(")\n");
        report.append("ABI: ");
        String[] abis = Build.SUPPORTED_ABIS;
        if (abis == null || abis.length == 0) {
            report.append("desconocida");
        } else {
            for (int i = 0; i < abis.length; i++) {
                if (i > 0) report.append(", ");
                report.append(abis[i]);
            }
        }
        report.append("\n");

        ActivityManager manager = (ActivityManager) activity.getSystemService(Activity.ACTIVITY_SERVICE);
        ConfigurationInfo config = manager != null ? manager.getDeviceConfigurationInfo() : null;
        if (config != null && config.reqGlEsVersion != 0) {
            int major = (config.reqGlEsVersion & 0xffff0000) >> 16;
            int minor = config.reqGlEsVersion & 0xffff;
            report.append("OpenGL ES anunciado: ").append(major).append('.').append(minor).append('\n');
        }

        report.append("\nVULKAN\n");
        PackageManager pm = activity.getPackageManager();
        FeatureInfo[] features = pm.getSystemAvailableFeatures();
        int vulkanVersion = -1;
        int vulkanLevel = -1;
        if (features != null) {
            for (FeatureInfo feature : features) {
                if (feature == null || feature.name == null) continue;
                if ("android.hardware.vulkan.version".equals(feature.name)) vulkanVersion = feature.version;
                if ("android.hardware.vulkan.level".equals(feature.name)) vulkanLevel = feature.version;
            }
        }
        if (vulkanVersion >= 0) {
            int major = (vulkanVersion >>> 22) & 0x3ff;
            int minor = (vulkanVersion >>> 12) & 0x3ff;
            int patch = vulkanVersion & 0xfff;
            report.append("Soporte declarado: Vulkan ")
                    .append(major).append('.').append(minor).append('.').append(patch).append('\n');
        } else if (pm.hasSystemFeature(PackageManager.FEATURE_VULKAN_HARDWARE_LEVEL)) {
            report.append("Soporte Vulkan: hardware anunciado; versión no disponible\n");
        } else {
            report.append("Soporte Vulkan: no anunciado por Android\n");
        }
        if (vulkanLevel >= 0) report.append("Nivel Vulkan declarado: ").append(vulkanLevel).append('\n');

        report.append("\nCONTROLADOR ACTIVO\n");
        report.append("Se utiliza el controlador gráfico proporcionado por Android/el fabricante.\n");
        report.append("Los paquetes externos pueden descargarse y verificarse; su activación nativa está pendiente.");
        return report.toString();
    }

    public static boolean openDeveloperOptions(Activity activity) {
        try {
            Intent intent = new Intent(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS);
            activity.startActivity(intent);
            return true;
        } catch (Exception ignored) {
            try {
                activity.startActivity(new Intent(Settings.ACTION_SETTINGS));
                return true;
            } catch (Exception ignoredAgain) {
                return false;
            }
        }
    }

    private static String[] queryOpenGl() {
        String[] result = new String[3];
        EGLDisplay display = EGL14.EGL_NO_DISPLAY;
        EGLContext context = EGL14.EGL_NO_CONTEXT;
        EGLSurface surface = EGL14.EGL_NO_SURFACE;
        boolean initialized = false;
        try {
            display = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            if (display == EGL14.EGL_NO_DISPLAY) return result;
            int[] version = new int[2];
            initialized = EGL14.eglInitialize(display, version, 0, version, 1);
            if (!initialized) return result;

            int[] configAttrs = {
                    EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
                    EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                    EGL14.EGL_RED_SIZE, 8,
                    EGL14.EGL_GREEN_SIZE, 8,
                    EGL14.EGL_BLUE_SIZE, 8,
                    EGL14.EGL_NONE
            };
            EGLConfig[] configs = new EGLConfig[1];
            int[] count = new int[1];
            if (!EGL14.eglChooseConfig(display, configAttrs, 0, configs, 0, 1, count, 0)
                    || count[0] == 0) return result;

            int[] contextAttrs = {
                    EGL14.EGL_CONTEXT_CLIENT_VERSION, 2,
                    EGL14.EGL_NONE
            };
            context = EGL14.eglCreateContext(display, configs[0], EGL14.EGL_NO_CONTEXT,
                    contextAttrs, 0);
            if (context == EGL14.EGL_NO_CONTEXT) return result;

            int[] surfaceAttrs = {
                    EGL14.EGL_WIDTH, 1,
                    EGL14.EGL_HEIGHT, 1,
                    EGL14.EGL_NONE
            };
            surface = EGL14.eglCreatePbufferSurface(display, configs[0], surfaceAttrs, 0);
            if (surface == EGL14.EGL_NO_SURFACE) return result;
            if (!EGL14.eglMakeCurrent(display, surface, surface, context)) return result;

            result[0] = GLES20.glGetString(GLES20.GL_VENDOR);
            result[1] = GLES20.glGetString(GLES20.GL_RENDERER);
            result[2] = GLES20.glGetString(GLES20.GL_VERSION);
        } catch (Throwable ignored) {
            // Some devices reject off-screen EGL contexts; the rest of the report remains useful.
        } finally {
            if (display != EGL14.EGL_NO_DISPLAY) {
                try { EGL14.eglMakeCurrent(display, EGL14.EGL_NO_SURFACE,
                        EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT); } catch (Throwable ignored) { }
                if (surface != EGL14.EGL_NO_SURFACE) {
                    try { EGL14.eglDestroySurface(display, surface); } catch (Throwable ignored) { }
                }
                if (context != EGL14.EGL_NO_CONTEXT) {
                    try { EGL14.eglDestroyContext(display, context); } catch (Throwable ignored) { }
                }
                if (initialized) {
                    try { EGL14.eglTerminate(display); } catch (Throwable ignored) { }
                }
            }
        }
        return result;
    }

    private static String socModel() {
        if (Build.VERSION.SDK_INT >= 31) {
            String model = Build.SOC_MODEL;
            if (model != null && !model.trim().isEmpty()) return model;
        }
        return unknownIfEmpty(Build.HARDWARE);
    }

    private static String unknownIfEmpty(String value) {
        return value == null || value.trim().isEmpty() ? "No disponible" : value;
    }
}
