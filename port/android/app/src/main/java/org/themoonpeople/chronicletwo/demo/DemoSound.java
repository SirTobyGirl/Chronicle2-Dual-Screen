package org.themoonpeople.chronicletwo.demo;

import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioTrack;
import android.util.Log;

/** The install demo's sounds, made here from tones and noise: the game's are on the player's disc. */
final class DemoSound {
    private static final int RATE = 22050;
    private final AudioTrack[] tracks = new AudioTrack[DemoRoom.SOUNDS];

    synchronized void start() {
        if (tracks[0] != null) return;
        // From one pitch to another, seconds, how much of it is noise, how loud.
        make(DemoRoom.SWING, 900, 300, 0.10f, 0.9f, 0.20f);
        make(DemoRoom.CUT, 520, 180, 0.10f, 0.5f, 0.45f);
        make(DemoRoom.KILL, 300, 1100, 0.22f, 0.25f, 0.40f);
        make(DemoRoom.HURT, 240, 90, 0.25f, 0.4f, 0.55f);
        make(DemoRoom.BLOCK, 1500, 1300, 0.14f, 0.1f, 0.40f);
        make(DemoRoom.ITEM, 660, 1320, 0.20f, 0, 0.35f);
        make(DemoRoom.SHOT, 1200, 500, 0.18f, 0.15f, 0.30f);
        make(DemoRoom.BOOM, 160, 40, 0.45f, 0.6f, 0.70f);
        make(DemoRoom.LOCK, 1000, 1500, 0.06f, 0, 0.25f);
        make(DemoRoom.WAVE, 220, 440, 0.60f, 0, 0.35f);
        make(DemoRoom.FALL, 400, 60, 0.90f, 0.2f, 0.55f);
    }

    private void make(int which, float from, float to, float seconds, float noise, float loud) {
        int count = (int) (RATE * seconds);
        short[] wave = new short[count];
        java.util.Random random = new java.util.Random(which);
        double phase = 0;
        for (int i = 0; i < count; i++) {
            float t = i / (float) count;
            phase += (from + (to - from) * t) / RATE;
            double tone = (phase % 1 < 0.5 ? 0.6 : -0.6) * 0.5 + Math.sin(phase * 2 * Math.PI) * 0.5;
            double value = tone * (1 - noise) + (random.nextDouble() * 2 - 1) * noise;
            double shape = Math.min(1, i / 60.0) * Math.pow(1 - t, 1.6);
            wave[i] = (short) (value * shape * loud * 20000);
        }
        try {
            AudioTrack track = new AudioTrack.Builder()
                    .setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build())
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE).setEncoding(AudioFormat.ENCODING_PCM_16BIT).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
                    .setTransferMode(AudioTrack.MODE_STATIC).setBufferSizeInBytes(count * 2).build();
            track.write(wave, 0, count);
            tracks[which] = track;
        } catch (RuntimeException e) {
            Log.w("ChronicleTwo", "demo: a sound could not be made", e);
        }
    }

    synchronized void play(int heard) {
        if (heard == 0) return;
        for (int i = 0; i < tracks.length; i++) {
            if ((heard & 1 << i) == 0 || tracks[i] == null) continue;
            tracks[i].stop();
            tracks[i].reloadStaticData();
            tracks[i].play();
        }
    }

    synchronized void stop() {
        for (int i = 0; i < tracks.length; i++) {
            if (tracks[i] != null) tracks[i].release();
            tracks[i] = null;
        }
    }
}
