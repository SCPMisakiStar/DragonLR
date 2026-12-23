package com.dragonlr.bt3;

import android.content.ContentResolver;
import android.media.AudioFormat;
import android.media.MediaCodec;
import android.media.MediaExtractor;
import android.media.MediaFormat;
import android.net.Uri;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;

/** Android-native import and M4A-to-WAV conversion for user-provided music files. */
final class AndroidSongImportService {
    private AndroidSongImportService() { }

    static String normalizeName(ContentResolver resolver, Uri uri, String name, int section) {
        if (section != 6 || isSupportedSong(name)) return name;
        String mime = resolver.getType(uri);
        if (mime == null) return name;
        String lower = mime.toLowerCase(java.util.Locale.ROOT);
        if ("audio/mpeg".equals(lower) || "audio/mp3".equals(lower)) return name + ".mp3";
        if ("audio/mp4".equals(lower) || "audio/x-m4a".equals(lower)) return name + ".m4a";
        if ("audio/wav".equals(lower) || "audio/x-wav".equals(lower)) return name + ".wav";
        if ("audio/flac".equals(lower) || "audio/x-flac".equals(lower)) return name + ".flac";
        if ("audio/vnd.dlna.adts".equals(lower)) return name + ".aac";
        return name;
    }

    private static boolean isSupportedSong(String name) {
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        return lower.endsWith(".mp3") || lower.endsWith(".wav")
                || lower.endsWith(".flac") || lower.endsWith(".adx")
                || lower.endsWith(".m4a");
    }

    static void importSong(ContentResolver resolver, File cacheDirectory, Uri uri,
                           String name, File destination) throws Exception {
        importSong(resolver, cacheDirectory, uri, name, destination,
                new ModFileStore.ImportBudget());
    }

    static void importSong(ContentResolver resolver, File cacheDirectory, Uri uri,
                           String name, File destination, ModFileStore.ImportBudget budget) throws Exception {
        if (!name.toLowerCase(java.util.Locale.ROOT).endsWith(".m4a")) {
            File output = ModFileStore.uniqueDestination(destination, name);
            try (InputStream input = resolver.openInputStream(uri)) {
                if (input == null) throw new IOException("No se pudo leer " + name);
                ModFileStore.copyStream(input, output, new byte[65536], budget);
            }
            return;
        }

        File staged = File.createTempFile("dragonlr-song-", ".m4a", cacheDirectory);
        try {
            try (InputStream input = resolver.openInputStream(uri);
                 FileOutputStream stream = new FileOutputStream(staged)) {
                if (input == null) throw new IOException("No se pudo leer " + name);
                byte[] buffer = new byte[65536];
                int count;
                budget.beginFile();
                while ((count = input.read(buffer)) != -1) {
                    budget.consume(count, cacheDirectory);
                    stream.write(buffer, 0, count);
                }
                stream.getFD().sync();
            }
            String base = name.substring(0, name.length() - 4);
            File wav = ModFileStore.uniqueDestination(destination, base + ".wav");
            decodeM4aToWav(staged, wav, budget);
        } finally {
            staged.delete();
        }
    }

    private static void decodeM4aToWav(File input, File output,
                                        ModFileStore.ImportBudget budget) throws Exception {
        if (output.exists()) throw new IOException("El archivo WAV de destino ya existe.");
        File parent = output.getParentFile();
        if (parent == null || !parent.isDirectory()) {
            throw new IOException("La carpeta de destino no existe.");
        }
        File stagedOutput = File.createTempFile(".dragonlr-song-", ".part", parent);
        MediaExtractor extractor = null;
        MediaCodec decoder = null;
        boolean decoderStarted = false;
        boolean success = false;
        long dataBytes = 0;
        int sampleRate = 0;
        int channels = 0;
        FileOutputStream wav = null;
        try {
            extractor = new MediaExtractor();
            extractor.setDataSource(input.getAbsolutePath());
            int audioTrack = -1;
            MediaFormat sourceFormat = null;
            for (int i = 0; i < extractor.getTrackCount(); i++) {
                MediaFormat candidate = extractor.getTrackFormat(i);
                String mime = candidate.getString(MediaFormat.KEY_MIME);
                if (mime != null && mime.startsWith("audio/")) {
                    audioTrack = i;
                    sourceFormat = candidate;
                    break;
                }
            }
            if (audioTrack < 0 || sourceFormat == null) throw new IOException("El M4A no contiene una pista de audio compatible.");
            extractor.selectTrack(audioTrack);
            String mime = sourceFormat.getString(MediaFormat.KEY_MIME);
            decoder = MediaCodec.createDecoderByType(mime);
            decoder.configure(sourceFormat, null, null, 0);
            decoder.start();
            decoderStarted = true;

            wav = new FileOutputStream(stagedOutput);
            FileChannel channel = wav.getChannel();
            writeWavHeader(channel, 0, 0, 0);
            MediaCodec.BufferInfo info = new MediaCodec.BufferInfo();
            budget.beginFile();
            boolean inputDone = false;
            boolean outputDone = false;
            while (!outputDone) {
                if (!inputDone) {
                    int inputIndex = decoder.dequeueInputBuffer(10000);
                    if (inputIndex >= 0) {
                        ByteBuffer inputBuffer = decoder.getInputBuffer(inputIndex);
                        if (inputBuffer == null) throw new IOException("No se pudo acceder al búfer del decodificador.");
                        inputBuffer.clear();
                        int size = extractor.readSampleData(inputBuffer, 0);
                        if (size < 0) {
                            decoder.queueInputBuffer(inputIndex, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM);
                            inputDone = true;
                        } else {
                            decoder.queueInputBuffer(inputIndex, 0, size, extractor.getSampleTime(), 0);
                            extractor.advance();
                        }
                    }
                }
                int outputIndex = decoder.dequeueOutputBuffer(info, 10000);
                if (outputIndex == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    MediaFormat decoded = decoder.getOutputFormat();
                    sampleRate = decoded.getInteger(MediaFormat.KEY_SAMPLE_RATE);
                    channels = decoded.getInteger(MediaFormat.KEY_CHANNEL_COUNT);
                    int encoding = decoded.containsKey(MediaFormat.KEY_PCM_ENCODING)
                            ? decoded.getInteger(MediaFormat.KEY_PCM_ENCODING) : AudioFormat.ENCODING_PCM_16BIT;
                    if (encoding != AudioFormat.ENCODING_PCM_16BIT || sampleRate <= 0 || channels < 1 || channels > 2) {
                        throw new IOException("El M4A usa una salida PCM no compatible (se requiere PCM16 mono o estéreo).");
                    }
                } else if (outputIndex >= 0) {
                    ByteBuffer outputBuffer = decoder.getOutputBuffer(outputIndex);
                    if (info.size > 0) {
                        if (outputBuffer == null || sampleRate <= 0 || channels <= 0) {
                            throw new IOException("El decodificador M4A no entregó un formato PCM válido.");
                        }
                        if (dataBytes + info.size > 0xFFFFFFFFL - 36L) {
                            throw new IOException("El M4A convertido supera el límite del formato WAV.");
                        }
                        budget.consume(info.size, parent);
                        outputBuffer.position(info.offset);
                        outputBuffer.limit(info.offset + info.size);
                        while (outputBuffer.hasRemaining()) dataBytes += channel.write(outputBuffer);
                    }
                    boolean end = (info.flags & MediaCodec.BUFFER_FLAG_END_OF_STREAM) != 0;
                    decoder.releaseOutputBuffer(outputIndex, false);
                    if (end) outputDone = true;
                }
            }
            if (dataBytes == 0 || sampleRate == 0 || channels == 0) throw new IOException("No se pudo decodificar la pista de audio del M4A.");
            writeWavHeader(channel, sampleRate, channels, dataBytes);
            channel.force(true);
            success = true;
        } finally {
            try {
                if (decoder != null) {
                    if (decoderStarted) {
                        try { decoder.stop(); } catch (Exception ignored) { }
                    }
                    try { decoder.release(); } catch (Exception ignored) { }
                }
            } finally {
                try {
                    if (extractor != null) extractor.release();
                } catch (Exception ignored) {
                } finally {
                    try {
                        if (wav != null) wav.close();
                    } catch (IOException ignored) {
                        success = false;
                    } finally {
                        if (!success) stagedOutput.delete();
                    }
                }
            }
        }
        if (success) {
            if (output.exists() || !stagedOutput.renameTo(output)) {
                stagedOutput.delete();
                throw new IOException("No se pudo publicar el archivo WAV importado.");
            }
        } else {
            stagedOutput.delete();
        }
    }

    private static void writeWavHeader(FileChannel channel, int sampleRate, int channels, long dataBytes)
            throws IOException {
        ByteBuffer header = ByteBuffer.allocate(44).order(ByteOrder.LITTLE_ENDIAN);
        header.put(new byte[] {'R','I','F','F'});
        header.putInt((int) (36 + dataBytes));
        header.put(new byte[] {'W','A','V','E','f','m','t',' '});
        header.putInt(16);
        header.putShort((short) 1);
        header.putShort((short) channels);
        header.putInt(sampleRate);
        header.putInt(sampleRate * channels * 2);
        header.putShort((short) (channels * 2));
        header.putShort((short) 16);
        header.put(new byte[] {'d','a','t','a'});
        header.putInt((int) dataBytes);
        header.flip();
        channel.position(0);
        while (header.hasRemaining()) channel.write(header);
    }
}
