package com.dragonlr.bt3;

/** Immutable, format-independent metadata for one declared character-package asset. */
final class CharacterAssetMetadata {
    final String path;
    final long sizeBytes;

    CharacterAssetMetadata(String path, long sizeBytes) {
        this.path = path;
        this.sizeBytes = sizeBytes;
    }
}
