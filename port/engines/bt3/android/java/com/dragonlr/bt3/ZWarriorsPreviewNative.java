package com.dragonlr.bt3;

public final class ZWarriorsPreviewNative {
    public static final boolean LOADED;

    static {
        boolean loaded;
        try {
            System.loadLibrary("main");
            loaded = true;
        } catch (Throwable error) {
            loaded = false;
        }
        LOADED = loaded;
    }

    private ZWarriorsPreviewNative() {}

    public static native String nativeInstallRecipePackage(
            String recipeText, String packageId, String displayName,
            String gameDataDirectory, String modsDirectory);

    public static native void nativeOnSurfaceCreated();
    public static native void nativeOnSurfaceChanged(int width, int height);
    public static native void nativeOnDrawFrame();
    public static native void nativeRelease();
    public static native void nativeSetTransparentCapture(boolean enabled);
    public static native void nativeSetExtraLayers(int[] slots, int[] fighters, int[] costumes);
    public static native void nativeSetCharacterEx(
            String gameDataDirectory, String gameId, int bodyId, int costumeIndex,
            int damageLevel, int[] partIds12, int[] sizes7, String customBodyPak,
            int hairRgb, int outfitRgb, int accentRgb, int auraRgb, int auraStyleIndex,
            float auraIntensity, float bodyScale, int poseIndex);
    public static native void nativeOrbit(float deltaYaw, float deltaPitch);
    public static native void nativeSetCamera(float yawDegrees, float pitchDegrees, float zoom);
    public static native void nativeAddZoom(float delta);
    public static native void nativeSetViewportOffset(float offsetX, float offsetY);
    public static native void nativeZoomDelta(float delta);
}
