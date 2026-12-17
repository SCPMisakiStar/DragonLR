package com.dragonlr.bt3;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * The system HTTPS behind the matchmaking client (port/src/gs/net_match.c), which on Android has
 * neither libcurl nor a curl program to use. Blocking: never call it on the UI thread.
 */
final class NetHttp {
    private static final int CONNECT_TIMEOUT_MS = 8000;
    private static final int READ_TIMEOUT_MS = 12000;
    private static final int MAX_ANSWER_BYTES = 256 * 1024;

    private NetHttp() { }

    /**
     * POSTs body as JSON, or GETs url when body is null. Error statuses still return their answer,
     * which the service uses to say why it refused. Returns null when there is no answer.
     */
    static byte[] request(String url, byte[] body, String[] headers) {
        HttpURLConnection connection = null;
        try {
            connection = (HttpURLConnection) new URL(url).openConnection();
            connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
            connection.setReadTimeout(READ_TIMEOUT_MS);
            connection.setUseCaches(false);
            connection.setRequestProperty("User-Agent", "Tenkaichi3Decomp");
            for (String header : headers) {
                int colon = header.indexOf(':');
                if (colon > 0) {
                    connection.setRequestProperty(header.substring(0, colon),
                            header.substring(colon + 1).trim());
                }
            }
            if (body != null) {
                connection.setRequestMethod("POST");
                connection.setDoOutput(true);
                connection.setRequestProperty("Content-Type", "application/json");
                connection.setFixedLengthStreamingMode(body.length);
                try (OutputStream output = connection.getOutputStream()) {
                    output.write(body);
                }
            }
            InputStream stream = connection.getResponseCode() < 400
                    ? connection.getInputStream() : connection.getErrorStream();
            if (stream == null) return null;
            try (InputStream input = stream;
                 ByteArrayOutputStream answer = new ByteArrayOutputStream()) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (answer.size() + count > MAX_ANSWER_BYTES) return null;
                    answer.write(buffer, 0, count);
                }
                return answer.toByteArray();
            }
        } catch (IOException | RuntimeException error) {
            android.util.Log.w("DragonLR", "Matchmaking request failed: "
                    + error.getClass().getSimpleName() + ": " + error.getMessage());
            return null;
        } finally {
            if (connection != null) connection.disconnect();
        }
    }
}
