package org.themoonpeople.chronicletwo;

import android.util.Base64;
import android.util.Log;
import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.TimeUnit;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

/**
 * The connection to the Palm Brinks hub (server/hub/PROTOCOL.md): a WebSocket over TLS on threads of its own, so a slow
 * network never holds the game. It passes whole messages to and from port/src/platform/hub_link.cpp and knows nothing of what
 * is in them. A broken connection is made again, a little later each time, until {@link #stop}. While the game does not run, as
 * when the device sleeps, there is none.
 */
final class ChronicleTwoHub {
    private static final String TAG = "ChronicleTwo";
    private static final int LARGEST = 4096; // the hub's messages are far smaller
    private static final int SILENT_MS = 60000;
    private static final byte[] PING = new byte[0];

    private static native void nativeMessage(byte[] data);

    private static native void nativeLost();

    private static final ArrayBlockingQueue<byte[]> out = new ArrayBlockingQueue<>(64);
    private static final SecureRandom random = new SecureRandom();
    private static final long IDLE_NS = 30_000_000_000L;
    private static Thread thread; // the connection's; another one's messages are not passed on
    private static Socket current;
    private static ChronicleTwoDemoLink.Sink sink; // who hears it; null for the game
    private static volatile boolean open;
    private static volatile long beaten;

    private ChronicleTwoHub() {}

    static String address() {
        return BuildConfig.HUB_URL;
    }

    /** Connects, and keeps connected, to ws:// (this device only) or wss://. Called from the game's thread. */
    static void start(String address, byte[] hello) {
        start(address, hello, null);
    }

    /** The same for the install demo, which hears the messages itself. */
    static synchronized void start(String address, byte[] hello, ChronicleTwoDemoLink.Sink to) {
        if (thread != null) return;
        sink = to;
        URI uri = URI.create(address);
        boolean secure = "wss".equals(uri.getScheme());
        if (!secure && !("ws".equals(uri.getScheme()) && "127.0.0.1".equals(uri.getHost()))) {
            Log.w(TAG, "hub: the address must be wss://");
            return;
        }
        beat();
        thread = new Thread(() -> run(uri, secure, hello), "hub");
        thread.setDaemon(true);
        thread.start();
    }

    /** Leaves. When this returns nothing more is passed on. */
    static synchronized void stop() {
        if (thread == null) return;
        Log.i(TAG, "hub: left");
        thread.interrupt();
        thread = null;
        open = false;
        Socket socket = current;
        current = null;
        // On a thread of its own: closing TLS says goodbye first, and the game must not wait for that.
        if (socket != null) new Thread(() -> close(socket), "hub-close").start();
    }

    static void beat() {
        beaten = System.nanoTime();
    }

    private static boolean idle() {
        return System.nanoTime() - beaten > IDLE_NS;
    }

    private static synchronized boolean mine() {
        return thread == Thread.currentThread();
    }

    private static synchronized boolean opened(Socket socket) {
        if (thread != Thread.currentThread()) return false;
        current = socket;
        out.clear();
        open = true;
        return true;
    }

    private static synchronized void deliver(byte[] message) {
        if (thread != Thread.currentThread()) return;
        if (sink != null) sink.message(message); else nativeMessage(message);
    }

    private static synchronized void lost() {
        if (thread != Thread.currentThread()) return;
        open = false;
        current = null;
        if (sink != null) sink.lost(); else nativeLost();
    }

    private static void close(Socket socket) {
        try {
            socket.close();
        } catch (IOException ignored) {
        }
    }

    /** Queues a message; while there is no connection, or it cannot keep up, the message is dropped. */
    static void send(byte[] message) {
        if (open) out.offer(message);
    }

    private static void run(URI uri, boolean secure, byte[] hello) {
        long wait = 2000;
        while (mine()) {
            long began = System.nanoTime();
            try (Socket socket = connect(uri, secure)) {
                DataInputStream in = new DataInputStream(new BufferedInputStream(socket.getInputStream()));
                shake(uri, in, socket.getOutputStream());
                write(socket.getOutputStream(), 2, hello);
                if (!opened(socket)) return;
                Log.i(TAG, "hub: connected");
                Thread writer = new Thread(() -> writeAll(socket), "hub-out");
                writer.setDaemon(true);
                writer.start();
                try {
                    readAll(in);
                } finally {
                    writer.interrupt();
                }
            } catch (IOException | RuntimeException e) {
                if (mine()) Log.i(TAG, "hub: " + e);
            }
            lost();
            wait = System.nanoTime() - began > 60_000_000_000L ? 2000 : Math.min(wait * 2, 60000);
            try {
                if (idle()) {
                    while (idle()) Thread.sleep(2000);
                    wait = 2000;
                } else {
                    Thread.sleep(wait + random.nextInt(1000)); // not everyone at once after the hub was away
                }
            } catch (InterruptedException e) {
                return;
            }
        }
    }

    private static Socket connect(URI uri, boolean secure) throws IOException {
        Socket plain = new Socket();
        try {
            plain.connect(new InetSocketAddress(uri.getHost(), uri.getPort() > 0 ? uri.getPort() : secure ? 443 : 80), 10000);
            plain.setTcpNoDelay(true);
            plain.setSoTimeout(SILENT_MS);
            if (!secure) return plain;
            SSLSocket socket = (SSLSocket) ((SSLSocketFactory) SSLSocketFactory.getDefault())
                    .createSocket(plain, uri.getHost(), plain.getPort(), true);
            SSLParameters parameters = socket.getSSLParameters();
            parameters.setEndpointIdentificationAlgorithm("HTTPS"); // the certificate must be this host's
            socket.setSSLParameters(parameters);
            socket.startHandshake();
            return socket;
        } catch (IOException | RuntimeException e) {
            plain.close();
            throw e;
        }
    }

    private static void shake(URI uri, DataInputStream in, OutputStream to) throws IOException {
        byte[] nonce = new byte[16];
        random.nextBytes(nonce);
        String key = Base64.encodeToString(nonce, Base64.NO_WRAP);
        to.write(("GET " + uri.getRawPath() + " HTTP/1.1\r\nHost: " + uri.getHost() + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                + "Sec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\nUser-Agent: chronicletwo-thor\r\n\r\n")
                .getBytes(StandardCharsets.US_ASCII));
        StringBuilder head = new StringBuilder();
        while (!head.toString().endsWith("\r\n\r\n")) {
            if (head.length() > 8192) throw new IOException("a long answer");
            head.append((char) in.readUnsignedByte());
        }
        String accept;
        try {
            accept = Base64.encodeToString(MessageDigest.getInstance("SHA-1").digest(
                    (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").getBytes(StandardCharsets.US_ASCII)), Base64.NO_WRAP);
        } catch (java.security.NoSuchAlgorithmException e) {
            throw new IOException(e);
        }
        if (!head.toString().startsWith("HTTP/1.1 101") || !head.toString().contains(accept)) {
            throw new IOException("answered " + head.substring(0, Math.max(0, head.indexOf("\r\n"))));
        }
    }

    private static void readAll(DataInputStream in) throws IOException {
        while (true) {
            int first = in.readUnsignedByte();
            int size = in.readUnsignedByte();
            if (size == 126) size = in.readUnsignedShort();
            else if (size == 127) throw new IOException("a message too long");
            if ((first & 0xF0) != 0x80 || size > LARGEST) throw new IOException("a strange message");
            byte[] data = new byte[size];
            in.readFully(data);
            if ((first & 15) == 2) deliver(data);
            else if ((first & 15) == 8) throw new IOException("closed by the hub");
        }
    }

    private static void writeAll(Socket socket) {
        try {
            OutputStream to = socket.getOutputStream();
            long pinged = System.nanoTime();
            while (!idle()) {
                byte[] message = out.poll(5, TimeUnit.SECONDS);
                if (message != null) write(to, 2, message);
                // The hub lets go of the silent, as when a menu or a loading screen has stopped the town. Its answer shows this
                // side that it is still there, so also while messages go out: it says nothing when nobody moves.
                if (System.nanoTime() - pinged > 10_000_000_000L) {
                    write(to, 9, PING);
                    pinged = System.nanoTime();
                }
            }
        } catch (InterruptedException e) {
            return; // the reader ended
        } catch (IOException e) {
            // closed below
        }
        close(socket); // wakes the reader
    }

    private static void write(OutputStream to, int opcode, byte[] data) throws IOException {
        if (data.length > 125) throw new IOException("a message too long to send");
        byte[] frame = new byte[6 + data.length];
        byte[] mask = new byte[4];
        random.nextBytes(mask);
        frame[0] = (byte) (0x80 | opcode);
        frame[1] = (byte) (0x80 | data.length);
        System.arraycopy(mask, 0, frame, 2, 4);
        for (int i = 0; i < data.length; i++) frame[6 + i] = (byte) (data[i] ^ mask[i & 3]);
        to.write(frame);
        to.flush();
    }
}
