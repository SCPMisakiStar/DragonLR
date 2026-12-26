package com.dragonlr.bt3;

/** Immutable, format-independent metadata for one installed character package. */
final class CharacterPackageMetadata {
    final String name;
    final String packageId;
    final String version;
    final String directory;
    final long runtimeId;
    final int baseCharacterId;
    final int assetCount;

    CharacterPackageMetadata(String name, String packageId, String version, String directory,
                             long runtimeId, int baseCharacterId, int assetCount) {
        this.name = name;
        this.packageId = packageId;
        this.version = version;
        this.directory = directory;
        this.runtimeId = runtimeId;
        this.baseCharacterId = baseCharacterId;
        this.assetCount = assetCount;
    }
}
