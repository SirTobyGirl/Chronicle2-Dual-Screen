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
 * is in them. A broken connection is made again, a little later each time.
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
    private static Thread thread;
    private static volatile boolean open;

    private ChronicleTwoHub() {}

    /** Connects, and keeps connected, to ws:// (this device only) or wss://. Called from the game's thread. */
    static synchronized void start(String address, byte[] hello) {
        if (thread != null) return;
        URI uri = URI.create(address);
        boolean secure = "wss".equals(uri.getScheme());
        if (!secure && !("ws".equals(uri.getScheme()) && "127.0.0.1".equals(uri.getHost()))) {
            Log.w(TAG, "hub: the address must be wss://");
            return;
        }
        thread = new Thread(() -> run(uri, secure, hello), "hub");
        thread.setDaemon(true);
        thread.start();
    }

    /** Queues a message; while there is no connection, or it cannot keep up, the message is dropped. */
    static void send(byte[] message) {
        if (open) out.offer(message);
    }

    private static void run(URI uri, boolean secure, byte[] hello) {
        long wait = 2000;
        while (true) {
            long began = System.nanoTime();
            try (Socket socket = connect(uri, secure)) {
                DataInputStream in = new DataInputStream(new BufferedInputStream(socket.getInputStream()));
                shake(uri, in, socket.getOutputStream());
                Log.i(TAG, "hub: connected");
                write(socket.getOutputStream(), 2, hello);
                out.clear();
                open = true;
                Thread writer = new Thread(() -> writeAll(socket), "hub-out");
                writer.setDaemon(true);
                writer.start();
                try {
                    readAll(in);
                } finally {
                    open = false;
                    writer.interrupt();
                }
            } catch (IOException | RuntimeException e) {
                Log.i(TAG, "hub: " + e);
            }
            nativeLost();
            wait = System.nanoTime() - began > 60_000_000_000L ? 2000 : Math.min(wait * 2, 60000);
            try {
                Thread.sleep(wait + random.nextInt(1000)); // not everyone at once after the hub was away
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
            if ((first & 15) == 2) nativeMessage(data);
            else if ((first & 15) == 8) throw new IOException("closed by the hub");
        }
    }

    private static void writeAll(Socket socket) {
        try {
            OutputStream to = socket.getOutputStream();
            while (true) {
                // The hub lets go of the silent, as when a menu or a loading screen has stopped the town; and its answer to a
                // ping shows this side that it is still there.
                byte[] message = out.poll(10, TimeUnit.SECONDS);
                if (message == null) write(to, 9, PING);
                else write(to, 2, message);
            }
        } catch (InterruptedException e) {
            // the reader ended
        } catch (IOException e) {
            try {
                socket.close(); // wakes the reader
            } catch (IOException ignored) {
            }
        }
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
