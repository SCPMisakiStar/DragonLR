package com.dragonlr.bt3;

import android.Manifest;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothServerSocket;
import android.bluetooth.BluetoothSocket;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.os.Build;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.TimeUnit;

/**
 * Bluetooth Classic RFCOMM transport for local two-player sessions.
 * The game protocol stays in native code; this class only provides framed byte streams.
 */
final class BluetoothTransport {
    static final int IDLE = 0;
    static final int PERMISSION = 1;
    static final int DISCOVERING = 2;
    static final int WAITING = 3;
    static final int CONNECTING = 4;
    static final int CONNECTED = 5;
    static final int ERROR = -1;

    private static final int REQUEST_PERMISSIONS = 7520;
    private static final int REQUEST_ENABLE = 7521;
    private static final int REQUEST_DISCOVERABLE = 7522;
    private static final int DISCOVERABLE_SECONDS = 300;
    private static final int FRAME_BYTES = 28;
    private static final UUID SERVICE_UUID =
            UUID.fromString("a7c9d7e2-6b8f-4b61-9c30-5f3a7d2e1b40");

    private final Activity activity;
    private final BluetoothAdapter adapter;
    private final Object lock = new Object();
    private final Map<String, BluetoothDevice> devices = new LinkedHashMap<>();
    private final BlockingQueue<byte[]> incoming = new ArrayBlockingQueue<>(64);

    private volatile int status = IDLE;
    private volatile String error = "";
    private volatile boolean stopped;
    private int pendingAction;
    private BluetoothServerSocket serverSocket;
    private BluetoothSocket socket;
    private BluetoothSocket pendingSocket;
    private InputStream input;
    private OutputStream output;
    private BroadcastReceiver discoveryReceiver;
    private Thread connectionThread;
    private Thread readerThread;

    BluetoothTransport(Activity activity) {
        this.activity = activity;
        BluetoothAdapter found = null;
        android.bluetooth.BluetoothManager manager =
                (android.bluetooth.BluetoothManager) activity.getSystemService(Context.BLUETOOTH_SERVICE);
        if (manager != null) found = manager.getAdapter();
        adapter = found;
    }

    int status() { return status; }
    String error() { return error; }
    boolean connectionPending() {
        return status == PERMISSION || status == WAITING || status == CONNECTING;
    }
    void cancel() {
        pendingAction = 0;
        pendingAddress = null;
        stop();
        fail("Conexion Bluetooth cancelada.");
    }

    private boolean hasPermissions(int action) {
        if (Build.VERSION.SDK_INT >= 31) {
            boolean connect = activity.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT)
                    == PackageManager.PERMISSION_GRANTED;
            boolean scan = action != 2 || activity.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN)
                    == PackageManager.PERMISSION_GRANTED;
            boolean advertise = action != 1 || activity.checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE)
                    == PackageManager.PERMISSION_GRANTED;
            return connect && scan && advertise;
        }
        return action != 2 || activity.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION)
                == PackageManager.PERMISSION_GRANTED;
    }

    private boolean requestPermissions(int action) {
        if (hasPermissions(action)) return true;
        pendingAction = action;
        status = PERMISSION;
        if (Build.VERSION.SDK_INT >= 31) {
            ArrayList<String> requested = new ArrayList<>();
            requested.add(Manifest.permission.BLUETOOTH_CONNECT);
            if (action == 2) requested.add(Manifest.permission.BLUETOOTH_SCAN);
            if (action == 1) requested.add(Manifest.permission.BLUETOOTH_ADVERTISE);
            activity.requestPermissions(requested.toArray(new String[0]), REQUEST_PERMISSIONS);
        } else if (action == 2) {
            activity.requestPermissions(new String[] { Manifest.permission.ACCESS_FINE_LOCATION },
                    REQUEST_PERMISSIONS);
        }
        return false;
    }

    void startHost() {
        stop();
        stopped = false;
        DiagnosticsManager.record("[CONEXION][BLUETOOTH] solicitud de anfitrion; Android=" + Build.VERSION.SDK_INT);
        if (adapter == null) { fail("Este dispositivo no tiene Bluetooth."); return; }
        if (!requestPermissions(1)) return;
        beginHostPermissionFlow();
    }

    private void beginHostPermissionFlow() {
        if (adapter == null) { fail("Bluetooth no disponible."); return; }
        if (!adapter.isEnabled()) {
            pendingAction = 1;
            status = PERMISSION;
            activity.startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQUEST_ENABLE);
            return;
        }
        pendingAction = 0;
        status = WAITING;
        Intent discoverable = new Intent(BluetoothAdapter.ACTION_REQUEST_DISCOVERABLE);
        discoverable.putExtra(BluetoothAdapter.EXTRA_DISCOVERABLE_DURATION, DISCOVERABLE_SECONDS);
        activity.startActivityForResult(discoverable, REQUEST_DISCOVERABLE);
        startServer();
    }

    void startDiscovery() {
        stop();
        stopped = false;
        DiagnosticsManager.record("[CONEXION][BLUETOOTH] inicio de busqueda de dispositivos; Android=" + Build.VERSION.SDK_INT);
        if (adapter == null) { fail("Este dispositivo no tiene Bluetooth."); return; }
        if (!requestPermissions(2)) return;
        beginDiscovery();
    }

    private void beginDiscovery() {
        if (adapter == null) { fail("Bluetooth no disponible."); return; }
        if (!adapter.isEnabled()) {
            pendingAction = 2;
            status = PERMISSION;
            activity.startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQUEST_ENABLE);
            return;
        }
        synchronized (lock) {
            devices.clear();
            try {
                for (BluetoothDevice device : adapter.getBondedDevices()) addDevice(device);
            } catch (SecurityException e) {
                fail("Falta permiso para consultar dispositivos Bluetooth.");
                return;
            }
        }
        registerDiscoveryReceiver();
        try {
            adapter.cancelDiscovery();
            if (!adapter.startDiscovery()) {
                fail("Android no pudo iniciar la busqueda Bluetooth.");
                return;
            }
            status = DISCOVERING;
            DiagnosticsManager.record("[CONEXION][BLUETOOTH] descubrimiento iniciado; dispositivos emparejados=" + deviceCount());
        } catch (SecurityException e) {
            fail("Falta permiso para buscar dispositivos Bluetooth.");
        }
    }

    private void registerDiscoveryReceiver() {
        if (discoveryReceiver != null) return;
        discoveryReceiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                if (BluetoothDevice.ACTION_FOUND.equals(intent.getAction())) {
                    BluetoothDevice device = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                    if (device != null) addDevice(device);
                } else if (BluetoothAdapter.ACTION_DISCOVERY_FINISHED.equals(intent.getAction())) {
                    if (status == DISCOVERING) {
                        try {
                            if (adapter != null && adapter.isEnabled()) adapter.startDiscovery();
                        } catch (SecurityException ignored) { }
                    }
                }
            }
        };
        IntentFilter filter = new IntentFilter(BluetoothDevice.ACTION_FOUND);
        filter.addAction(BluetoothAdapter.ACTION_DISCOVERY_FINISHED);
        if (Build.VERSION.SDK_INT >= 33) {
            /*
             * ACTION_FOUND and ACTION_DISCOVERY_FINISHED are broadcast by Android's
             * Bluetooth system service, not by this application. A NOT_EXPORTED
             * dynamic receiver can miss broadcasts sent by privileged companion
             * services on some Android releases, leaving the device list empty.
             * Export only this narrowly filtered receiver so system discovery events
             * can reach it.
             */
            activity.registerReceiver(discoveryReceiver, filter, Context.RECEIVER_EXPORTED);
        } else {
            activity.registerReceiver(discoveryReceiver, filter);
        }
    }

    private String deviceNameForLog(BluetoothDevice device) {
        try {
            String name = device.getName();
            return name == null || name.isEmpty() ? "Dispositivo Bluetooth" : name;
        } catch (SecurityException e) { return "Dispositivo Bluetooth"; }
    }

    private void addDevice(BluetoothDevice device) {
        try {
            String address = device.getAddress();
            if (address == null || address.isEmpty()) return;
            boolean added;
            synchronized (lock) { added = !devices.containsKey(address); devices.put(address, device); }
            if (added) DiagnosticsManager.record("[CONEXION][BLUETOOTH] dispositivo detectado: " + deviceNameForLog(device));
        } catch (SecurityException ignored) { }
    }

    int deviceCount() {
        synchronized (lock) { return devices.size(); }
    }

    String deviceName(int index) {
        BluetoothDevice device = deviceAt(index);
        if (device == null) return "";
        try {
            String name = device.getName();
            return name == null || name.isEmpty() ? "Dispositivo Bluetooth" : name;
        } catch (SecurityException e) { return "Dispositivo Bluetooth"; }
    }

    String deviceAddress(int index) {
        BluetoothDevice device = deviceAt(index);
        if (device == null) return "";
        try { return device.getAddress(); }
        catch (SecurityException e) { return ""; }
    }

    private BluetoothDevice deviceAt(int index) {
        synchronized (lock) {
            if (index < 0 || index >= devices.size()) return null;
            return new ArrayList<>(devices.values()).get(index);
        }
    }

    void connect(String address) {
        if (adapter == null || address == null || address.isEmpty()) {
            fail("Dispositivo Bluetooth no valido.");
            return;
        }
        DiagnosticsManager.record("[CONEXION][BLUETOOTH] solicitud de conexion cliente; direccion=" + address);
        pendingAddress = address;
        if (!requestPermissions(3)) return;
        pendingAddress = null;
        beginConnect(address);
    }

    private void beginConnect(String address) {
        if (adapter == null || !adapter.isEnabled()) { fail("Activa Bluetooth para continuar."); return; }
        final BluetoothDevice device;
        try {
            device = adapter.getRemoteDevice(address);
            adapter.cancelDiscovery();
        } catch (RuntimeException e) {
            fail("No se pudo seleccionar el dispositivo Bluetooth.");
            return;
        }
        status = CONNECTING;
        error = "";
        android.util.Log.i("BT3-Bluetooth", "RFCOMM client connecting to " + address);
        connectionThread = new Thread(() -> {
            BluetoothSocket candidate = null;
            try {
                candidate = device.createRfcommSocketToServiceRecord(SERVICE_UUID);
                synchronized (lock) {
                    if (stopped) { closeQuietly(candidate); return; }
                    pendingSocket = candidate;
                }
                candidate.connect();
                synchronized (lock) { pendingSocket = null; }
                android.util.Log.i("BT3-Bluetooth", "RFCOMM client socket connected");
                DiagnosticsManager.record("[CONEXION][BLUETOOTH] RFCOMM cliente conectado; esperando handshake del juego.");
                attach(candidate);
            } catch (IOException | SecurityException e) {
                synchronized (lock) { if (pendingSocket == candidate) pendingSocket = null; }
                closeQuietly(candidate);
                if (!stopped) {
                    DiagnosticsManager.record("[CONEXION][BLUETOOTH][ERROR] connect: " + e.getClass().getSimpleName() + ": " + e.getMessage());
                    fail("No se pudo conectar por Bluetooth (" + e.getClass().getSimpleName() + "): " + e.getMessage());
                }
            }
        }, "BT3-Bluetooth-Connect");
        connectionThread.start();
    }

    private void startServer() {
        connectionThread = new Thread(() -> {
            BluetoothServerSocket listener = null;
            try {
                listener = adapter.listenUsingRfcommWithServiceRecord("Tenkaichi Duo", SERVICE_UUID);
                synchronized (lock) {
                    if (stopped) { closeQuietly(listener); return; }
                    serverSocket = listener;
                }
                android.util.Log.i("BT3-Bluetooth", "RFCOMM server listening; waiting for client");
                DiagnosticsManager.record("[CONEXION][BLUETOOTH] servidor RFCOMM escuchando; esperando cliente.");
                BluetoothSocket accepted = listener.accept();
                synchronized (lock) { serverSocket = null; }
                closeQuietly(listener);
                android.util.Log.i("BT3-Bluetooth", "RFCOMM server accepted client");
                DiagnosticsManager.record("[CONEXION][BLUETOOTH] servidor RFCOMM acepto cliente.");
                attach(accepted);
            } catch (IOException | SecurityException e) {
                closeQuietly(listener);
                if (!stopped) {
                DiagnosticsManager.record("[CONEXION][BLUETOOTH][ERROR] server: " + e.getClass().getSimpleName() + ": " + e.getMessage());
                fail("No se pudo abrir el servidor Bluetooth (" + e.getClass().getSimpleName() + "): " + e.getMessage());
            }
            }
        }, "BT3-Bluetooth-Server");
        connectionThread.start();
    }

    private void attach(BluetoothSocket connected) throws IOException {
        InputStream newInput = connected.getInputStream();
        OutputStream newOutput = connected.getOutputStream();
        synchronized (lock) {
            if (stopped) { closeQuietly(connected); return; }
            socket = connected;
            input = newInput;
            output = newOutput;
            incoming.clear();
            status = CONNECTED;
            error = "";
            android.util.Log.i("BT3-Bluetooth", "RFCOMM data streams attached");
            DiagnosticsManager.record("[CONEXION][BLUETOOTH] streams RFCOMM adjuntos; transporte listo.");
        }
        readerThread = new Thread(() -> readLoop(connected, newInput), "BT3-Bluetooth-Reader");
        readerThread.start();
    }

    private void readLoop(BluetoothSocket source, InputStream stream) {
        byte[] frame = new byte[FRAME_BYTES];
        try {
            while (!stopped && source.isConnected()) {
                int offset = 0;
                while (offset < frame.length) {
                    int count = stream.read(frame, offset, frame.length - offset);
                    if (count < 0) throw new IOException("Conexion cerrada.");
                    offset += count;
                }
                byte[] copy = frame.clone();
                if (!incoming.offer(copy)) {
                    incoming.poll();
                    incoming.offer(copy);
                }
            }
        } catch (IOException e) {
            if (!stopped) {
                android.util.Log.e("BT3-Bluetooth", "RFCOMM reader stopped", e);
                DiagnosticsManager.record("[CONEXION][BLUETOOTH][ERROR] lectura RFCOMM: " + e.getClass().getSimpleName() + ": " + e.getMessage());
                fail("Se perdio la conexion Bluetooth (" + e.getClass().getSimpleName() + "): " + e.getMessage());
            }
        }
    }

    boolean writeFrame(byte[] frame) {
        if (frame == null || frame.length != FRAME_BYTES) return false;
        synchronized (lock) {
            if (output == null || status != CONNECTED) return false;
            try {
                output.write(frame);
                output.flush();
                return true;
            } catch (IOException e) {
                android.util.Log.e("BT3-Bluetooth", "RFCOMM write failed", e);
                DiagnosticsManager.record("[CONEXION][BLUETOOTH][ERROR] escritura RFCOMM: " + e.getClass().getSimpleName() + ": " + e.getMessage());
                fail("No se pudo enviar por Bluetooth: " + e.getMessage());
                return false;
            }
        }
    }

    int readFrame(byte[] destination, int timeoutMs) {
        if (destination == null || destination.length < FRAME_BYTES) return 0;
        try {
            byte[] frame = incoming.poll(Math.max(0, timeoutMs), TimeUnit.MILLISECONDS);
            if (frame == null) return 0;
            System.arraycopy(frame, 0, destination, 0, FRAME_BYTES);
            return FRAME_BYTES;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return 0;
        }
    }

    void onPermissionsResult(boolean granted) {
        int action = pendingAction;
        pendingAction = 0;
        if (!granted) { fail("Permisos Bluetooth denegados."); return; }
        if (action == 1) beginHostPermissionFlow();
        else if (action == 2) beginDiscovery();
        else if (action == 3) beginConnectAfterPermission();
    }

    private String pendingAddress;
    private void beginConnectAfterPermission() {
        if (pendingAddress != null) {
            String address = pendingAddress;
            pendingAddress = null;
            beginConnect(address);
        }
    }

    void onActivityResult(int requestCode, int resultCode) {
        if (requestCode == REQUEST_ENABLE) {
            int action = pendingAction;
            pendingAction = 0;
            if (resultCode != Activity.RESULT_OK) { fail("Bluetooth no se activo."); return; }
            if (action == 1) beginHostPermissionFlow();
            else if (action == 2) beginDiscovery();
            else if (action == 3) beginConnectAfterPermission();
        } else if (requestCode == REQUEST_DISCOVERABLE) {
            if (resultCode == Activity.RESULT_CANCELED) {
                stop();
                fail("Se cancelo la visibilidad Bluetooth.");
            }
        }
    }

    private void fail(String message) {
        error = message == null ? "Error Bluetooth." : message;
        DiagnosticsManager.record("[CONEXION][BLUETOOTH][ERROR] estado=" + status + "; " + error);
        status = ERROR;
    }

    void stopDiscovery() {
        try { if (adapter != null) adapter.cancelDiscovery(); }
        catch (SecurityException ignored) { }
        unregisterReceiver();
        if (status == DISCOVERING) status = IDLE;
    }

    void stop() {
        stopped = true;
        stopDiscovery();
        synchronized (lock) {
            closeQuietly(serverSocket);
            closeQuietly(pendingSocket);
            closeQuietly(socket);
            serverSocket = null;
            pendingSocket = null;
            socket = null;
            input = null;
            output = null;
            incoming.clear();
        }
        status = IDLE;
        error = "";
    }

    private void unregisterReceiver() {
        if (discoveryReceiver != null) {
            try { activity.unregisterReceiver(discoveryReceiver); }
            catch (IllegalArgumentException ignored) { }
            discoveryReceiver = null;
        }
    }

    private static void closeQuietly(BluetoothSocket value) {
        if (value != null) try { value.close(); } catch (IOException ignored) { }
    }
    private static void closeQuietly(BluetoothServerSocket value) {
        if (value != null) try { value.close(); } catch (IOException ignored) { }
    }
}
