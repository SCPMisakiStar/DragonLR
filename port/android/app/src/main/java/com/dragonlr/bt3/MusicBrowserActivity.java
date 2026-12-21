package com.dragonlr.bt3;

import android.app.Activity;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.CookieManager;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.ByteArrayInputStream;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicInteger;

public final class MusicBrowserActivity extends Activity {
    private static final String HOME_URL = "https://music.youtube.com/";
    private static final String PREFS = "dragonlr_music_browser";
    private static final String PREF_SHIELDS = "shields_enabled";

    private static final String[] ALLOWED_TOP_LEVEL_HOSTS = {
            "music.youtube.com",
            "youtube.com",
            "www.youtube.com",
            "m.youtube.com",
            "accounts.google.com",
            "consent.youtube.com"
    };

    // Conservative network filter: known third-party ad and analytics endpoints.
    // YouTube first-party media and application hosts are deliberately not blocked.
    private static final String[] BLOCKED_HOSTS = {
            "doubleclick.net",
            "googlesyndication.com",
            "googleadservices.com",
            "adservice.google.com",
            "adnxs.com",
            "criteo.com",
            "taboola.com",
            "outbrain.com",
            "scorecardresearch.com",
            "quantserve.com",
            "google-analytics.com",
            "googletagmanager.com",
            "hotjar.com",
            "connect.facebook.net",
            "analytics.tiktok.com",
            "ads-twitter.com",
            "amazon-adsystem.com"
    };

    private WebView webView;
    private ProgressBar progressBar;
    private TextView statusText;
    private Button shieldsButton;
    private final AtomicInteger blockedRequests = new AtomicInteger();
    private boolean shieldsEnabled;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        shieldsEnabled = getPreferences().getBoolean(PREF_SHIELDS, true);
        buildInterface();
        configureWebView();
        if (savedInstanceState == null) {
            webView.loadUrl(HOME_URL);
        } else {
            webView.restoreState(savedInstanceState);
            if (webView.getUrl() == null) webView.loadUrl(HOME_URL);
        }
    }

    private SharedPreferences getPreferences() {
        return getSharedPreferences(PREFS, MODE_PRIVATE);
    }

    private void buildInterface() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.rgb(15, 15, 15));

        LinearLayout toolbar = new LinearLayout(this);
        toolbar.setGravity(Gravity.CENTER_VERTICAL);
        toolbar.setPadding(dp(8), dp(5), dp(8), dp(5));
        toolbar.setBackgroundColor(Color.rgb(24, 24, 24));

        Button back = toolbarButton("‹", "Volver");
        back.setOnClickListener(v -> goBackOrClose());
        toolbar.addView(back, buttonParams());

        Button home = toolbarButton("⌂", "Inicio");
        home.setOnClickListener(v -> webView.loadUrl(HOME_URL));
        toolbar.addView(home, buttonParams());

        Button reload = toolbarButton("↻", "Actualizar");
        reload.setOnClickListener(v -> webView.reload());
        toolbar.addView(reload, buttonParams());

        shieldsButton = toolbarButton("", "Protección de privacidad");
        shieldsButton.setOnClickListener(v -> toggleShields());
        toolbar.addView(shieldsButton, new LinearLayout.LayoutParams(
                0, dp(42), 1f));
        updateShieldsLabel();

        root.addView(toolbar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(52)));

        progressBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setMax(100);
        progressBar.setProgressTintList(android.content.res.ColorStateList.valueOf(
                Color.rgb(255, 65, 75)));
        progressBar.setVisibility(View.GONE);
        root.addView(progressBar, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(3)));

        FrameLayout webContainer = new FrameLayout(this);
        webView = new WebView(this);
        webView.setBackgroundColor(Color.rgb(15, 15, 15));
        webContainer.addView(webView, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        root.addView(webContainer, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        statusText = new TextView(this);
        statusText.setTextColor(Color.LTGRAY);
        statusText.setTextSize(10);
        statusText.setPadding(dp(10), dp(4), dp(10), dp(4));
        statusText.setBackgroundColor(Color.rgb(24, 24, 24));
        statusText.setText("YouTube Music · Navegación restringida");
        root.addView(statusText, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(25)));

        setContentView(root);
        getWindow().setStatusBarColor(Color.rgb(15, 15, 15));
        getWindow().setNavigationBarColor(Color.rgb(15, 15, 15));
    }

    private LinearLayout.LayoutParams buttonParams() {
        return new LinearLayout.LayoutParams(dp(46), dp(42));
    }

    private Button toolbarButton(String label, String description) {
        Button button = new Button(this);
        button.setText(label);
        button.setTextSize(13);
        button.setTextColor(Color.WHITE);
        button.setAllCaps(false);
        button.setMinWidth(0);
        button.setMinimumWidth(0);
        button.setPadding(dp(4), 0, dp(4), 0);
        button.setContentDescription(description);
        button.setBackgroundTintList(android.content.res.ColorStateList.valueOf(
                Color.rgb(42, 42, 42)));
        return button;
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private void configureWebView() {
        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setDatabaseEnabled(true);
        settings.setMediaPlaybackRequiresUserGesture(true);
        settings.setSupportMultipleWindows(false);
        settings.setJavaScriptCanOpenWindowsAutomatically(false);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setBuiltInZoomControls(false);
        settings.setDisplayZoomControls(false);
        settings.setSupportZoom(false);
        settings.setLoadsImagesAutomatically(true);
        settings.setSafeBrowsingEnabled(true);

        CookieManager cookies = CookieManager.getInstance();
        cookies.setAcceptCookie(true);
        cookies.setAcceptThirdPartyCookies(webView, false);

        webView.setWebViewClient(new MusicWebViewClient());
        webView.setWebChromeClient(new WebChromeClient() {
            @Override
            public void onProgressChanged(WebView view, int progress) {
                progressBar.setProgress(progress);
                progressBar.setVisibility(progress >= 100 ? View.GONE : View.VISIBLE);
                if (progress >= 100) updateStatus();
            }

            @Override
            public void onReceivedTitle(WebView view, String title) {
                updateStatus();
            }
        });
        webView.setDownloadListener((url, userAgent, contentDisposition, mimeType, contentLength) ->
                Toast.makeText(this, "Las descargas están desactivadas en este navegador.",
                        Toast.LENGTH_SHORT).show());
    }

    private final class MusicWebViewClient extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
            if (!request.isForMainFrame()) return false;
            Uri uri = request.getUrl();
            String scheme = uri.getScheme();
            if (!"https".equalsIgnoreCase(scheme)) {
                showBlockedNavigation();
                return true;
            }
            if (!isAllowedTopLevelHost(uri.getHost())) {
                showBlockedNavigation();
                return true;
            }
            return false;
        }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
            Uri uri = request.getUrl();
            if (request.isForMainFrame()
                    && (!"https".equalsIgnoreCase(uri.getScheme())
                    || !isAllowedTopLevelHost(uri.getHost()))) {
                return emptyResponse();
            }
            if (!shieldsEnabled) return super.shouldInterceptRequest(view, request);
            String host = uri.getHost();
            if (isBlockedHost(host)) {
                blockedRequests.incrementAndGet();
                return emptyResponse();
            }
            return super.shouldInterceptRequest(view, request);
        }

        @Override
        public void onPageFinished(WebView view, String url) {
            super.onPageFinished(view, url);
            updateStatus();
        }

        @Override
        public void onReceivedError(WebView view, WebResourceRequest request,
                                    WebResourceError error) {
            super.onReceivedError(view, request, error);
            if (request.isForMainFrame()) {
                Toast.makeText(MusicBrowserActivity.this,
                        "No se pudo cargar YouTube Music. Comprueba tu conexión.",
                        Toast.LENGTH_LONG).show();
            }
        }

        @Override
        public boolean onRenderProcessGone(WebView view, android.webkit.RenderProcessGoneDetail detail) {
            Toast.makeText(MusicBrowserActivity.this,
                    "El componente web se cerró inesperadamente.", Toast.LENGTH_LONG).show();
            finish();
            return true;
        }
    }

    private WebResourceResponse emptyResponse() {
        return new WebResourceResponse("text/plain", "UTF-8",
                new ByteArrayInputStream(new byte[0]));
    }

    private boolean isAllowedTopLevelHost(String host) {
        if (host == null) return false;
        String normalized = host.toLowerCase(Locale.ROOT);
        for (String allowed : ALLOWED_TOP_LEVEL_HOSTS) {
            if (normalized.equals(allowed)
                    || normalized.endsWith("." + allowed)) return true;
        }
        return false;
    }

    private boolean isBlockedHost(String host) {
        if (host == null) return false;
        String normalized = host.toLowerCase(Locale.ROOT);
        // Never filter YouTube or Google first-party application/media hosts.
        if (normalized.equals("youtube.com") || normalized.endsWith(".youtube.com")
                || normalized.equals("google.com") || normalized.endsWith(".google.com")
                || normalized.equals("googlevideo.com") || normalized.endsWith(".googlevideo.com")
                || normalized.equals("ytimg.com") || normalized.endsWith(".ytimg.com")) {
            return false;
        }
        for (String blocked : BLOCKED_HOSTS) {
            if (normalized.equals(blocked) || normalized.endsWith("." + blocked)) return true;
        }
        return false;
    }

    private void toggleShields() {
        shieldsEnabled = !shieldsEnabled;
        getPreferences().edit().putBoolean(PREF_SHIELDS, shieldsEnabled).apply();
        blockedRequests.set(0);
        updateShieldsLabel();
        webView.reload();
        Toast.makeText(this, shieldsEnabled
                ? "Protección de rastreadores activada."
                : "Protección de rastreadores desactivada.",
                Toast.LENGTH_SHORT).show();
    }

    private void updateShieldsLabel() {
        if (shieldsButton != null) {
            shieldsButton.setText(shieldsEnabled ? "SHIELDS · ON" : "SHIELDS · OFF");
        }
        updateStatus();
    }

    private void updateStatus() {
        if (statusText == null) return;
        String state = shieldsEnabled ? "Protección activa" : "Protección desactivada";
        statusText.setText("YouTube Music · " + state + " · " + blockedRequests.get()
                + " solicitudes bloqueadas · los anuncios propios de YouTube pueden seguir apareciendo");
    }

    private void showBlockedNavigation() {
        Toast.makeText(this, "Este navegador solo permite YouTube Music y sus páginas de acceso.",
                Toast.LENGTH_SHORT).show();
    }

    private void goBackOrClose() {
        if (webView != null && webView.canGoBack()) {
            webView.goBack();
        } else {
            finish();
        }
    }

    @Override
    public void onBackPressed() {
        goBackOrClose();
    }

    @Override
    protected void onSaveInstanceState(Bundle outState) {
        if (webView != null) webView.saveState(outState);
        super.onSaveInstanceState(outState);
    }

    @Override
    protected void onPause() {
        if (webView != null) webView.onPause();
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (webView != null) webView.onResume();
    }

    @Override
    protected void onDestroy() {
        if (webView != null) {
            webView.stopLoading();
            webView.loadUrl("about:blank");
            webView.setWebChromeClient(null);
            webView.setWebViewClient(null);
            ViewGroup parent = (ViewGroup) webView.getParent();
            if (parent != null) parent.removeView(webView);
            webView.destroy();
            webView = null;
        }
        super.onDestroy();
    }
}
