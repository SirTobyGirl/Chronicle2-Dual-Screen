package org.themoonpeople.chronicletwo.demo;

import android.content.Context;
import android.content.SharedPreferences;
import android.opengl.GLES20;
import android.opengl.GLSurfaceView;
import android.view.KeyEvent;
import android.view.MotionEvent;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.FloatBuffer;
import javax.microedition.khronos.egl.EGL10;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.opengles.GL10;

/** The install demo on the top screen: runs the room sixty times a second and draws its lines, with the Thor's controls. */
final class DemoView extends GLSurfaceView implements GLSurfaceView.Renderer {
    private static final String BEST = "best";

    final DemoRoom room = new DemoRoom(System.nanoTime());
    final DemoLines lines = new DemoLines();
    private final DemoRoom.Input in = new DemoRoom.Input(); // under this view's lock
    private final DemoSound sound = new DemoSound();
    private final SharedPreferences kept;
    private final FloatBuffer buffer = ByteBuffer.allocateDirect(lines.out.length * 4).order(ByteOrder.nativeOrder()).asFloatBuffer();
    private int tapped = -1;
    private boolean hatHeld;
    private int program, place, ink, strength, widest = 1;
    private float aspect = 16f / 9;
    private int height = 1080;
    private long last;
    private double owed;
    private float now;

    DemoView(Context context) {
        super(context);
        kept = context.getSharedPreferences("demo", Context.MODE_PRIVATE);
        room.best = kept.getLong(BEST, 0);
        setEGLContextClientVersion(2);
        // Smooth edges where the device has them.
        setEGLConfigChooser((egl, display) -> {
            for (int samples : new int[]{4, 0}) {
                int[] want = {EGL10.EGL_RED_SIZE, 8, EGL10.EGL_GREEN_SIZE, 8, EGL10.EGL_BLUE_SIZE, 8, EGL10.EGL_RENDERABLE_TYPE, 4,
                        EGL10.EGL_SAMPLE_BUFFERS, samples > 0 ? 1 : 0, EGL10.EGL_SAMPLES, samples, EGL10.EGL_NONE};
                EGLConfig[] found = new EGLConfig[1];
                int[] count = new int[1];
                if (egl.eglChooseConfig(display, want, found, 1, count) && count[0] > 0) return found[0];
            }
            throw new IllegalArgumentException("no config to draw with");
        });
        setRenderer(this);
        setFocusable(true);
    }

    // ---- the controls: the same buttons as the game's ----

    boolean key(KeyEvent event) {
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN, first = down && event.getRepeatCount() == 0;
        synchronized (this) {
            switch (event.getKeyCode()) {
                case KeyEvent.KEYCODE_BUTTON_A:
                    in.attack |= first;
                    in.attackHeld = down;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_B:
                    in.lock |= first;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_Y:
                    in.item |= first;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_R1:
                    in.guardHeld = down;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_L1:
                    in.aimHeld = down;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_L2:
                    in.behind |= first;
                    return true;
                case KeyEvent.KEYCODE_DPAD_LEFT:
                case KeyEvent.KEYCODE_DPAD_RIGHT:
                    in.nextItem |= first;
                    return true;
                case KeyEvent.KEYCODE_BUTTON_X:
                case KeyEvent.KEYCODE_BUTTON_R2:
                case KeyEvent.KEYCODE_BUTTON_THUMBL:
                case KeyEvent.KEYCODE_BUTTON_THUMBR:
                case KeyEvent.KEYCODE_BUTTON_SELECT:
                case KeyEvent.KEYCODE_DPAD_UP:
                case KeyEvent.KEYCODE_DPAD_DOWN:
                    return true; // nothing here, and no way out by accident
                default:
                    return false;
            }
        }
    }

    boolean sticks(MotionEvent event) {
        if (event.getAction() != MotionEvent.ACTION_MOVE) return false;
        synchronized (this) {
            in.moveX = event.getAxisValue(MotionEvent.AXIS_X);
            in.moveY = -event.getAxisValue(MotionEvent.AXIS_Y);
            in.lookX = dead(event.getAxisValue(MotionEvent.AXIS_Z));
            in.lookY = dead(-event.getAxisValue(MotionEvent.AXIS_RZ));
            boolean hat = Math.abs(event.getAxisValue(MotionEvent.AXIS_HAT_X)) > 0.5f;
            in.nextItem |= hat && !hatHeld;
            hatHeld = hat;
        }
        return true;
    }

    private static float dead(float value) {
        return Math.abs(value) < 0.12f ? 0 : value;
    }

    /** From the lower screen. */
    synchronized void use(int kind) {
        tapped = kind;
    }

    private boolean opened;

    synchronized void setup(float part, String text, boolean done, int logged, float seconds, java.util.function.IntFunction<String> line) {
        for (int i = Math.max(lines.logged, logged - DemoLines.LOG); i < logged; i++) lines.log[i % DemoLines.LOG] = line.apply(i);
        lines.logged = logged;
        lines.setupSeconds = seconds;
        if (!opened) room.open(part >= 0 && !done);
        opened = true;
        lines.setup = part;
        lines.setupText = text;
        lines.setupDone = done;
    }

    void keepBest() {
        if (room.best > kept.getLong(BEST, 0)) kept.edit().putLong(BEST, room.best).apply();
    }

    @Override
    public void onPause() {
        super.onPause();
        keepBest();
        sound.stop();
        synchronized (this) {
            in.attackHeld = in.guardHeld = in.aimHeld = false;
            in.moveX = in.moveY = in.lookX = in.lookY = 0;
        }
    }

    @Override
    public void onResume() {
        last = 0;
        sound.start();
        super.onResume();
    }

    // ---- on the drawing thread ----

    @Override
    public void onSurfaceCreated(GL10 unused, EGLConfig config) {
        program = GLES20.glCreateProgram();
        shader(GLES20.GL_VERTEX_SHADER, "attribute vec2 place; attribute vec4 ink; varying vec4 shade; void main() { gl_Position = vec4(place, 0.0, 1.0); shade = ink; }");
        shader(GLES20.GL_FRAGMENT_SHADER, "precision mediump float; varying vec4 shade; uniform float strength; void main() { gl_FragColor = vec4(shade.rgb, shade.a * strength); }");
        GLES20.glLinkProgram(program);
        place = GLES20.glGetAttribLocation(program, "place");
        ink = GLES20.glGetAttribLocation(program, "ink");
        strength = GLES20.glGetUniformLocation(program, "strength");
        float[] range = new float[2];
        GLES20.glGetFloatv(GLES20.GL_ALIASED_LINE_WIDTH_RANGE, range, 0);
        widest = Math.max(1, (int) range[1]);
        GLES20.glClearColor(0, 0, 0, 1);
    }

    private void shader(int kind, String source) {
        int made = GLES20.glCreateShader(kind);
        GLES20.glShaderSource(made, source);
        GLES20.glCompileShader(made);
        GLES20.glAttachShader(program, made);
    }

    @Override
    public void onSurfaceChanged(GL10 unused, int width, int height) {
        GLES20.glViewport(0, 0, width, height);
        aspect = (float) width / height;
        this.height = height;
        // Sixty is what the room runs at: more would only take from the setup.
        getHolder().getSurface().setFrameRate(60, android.view.Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
    }

    @Override
    public void onDrawFrame(GL10 unused) {
        long time = System.nanoTime();
        owed += last == 0 ? 0 : Math.min(0.1, (time - last) / 1e9);
        last = time;
        int count;
        synchronized (this) {
            if (tapped >= 0) {
                room.use(tapped);
                tapped = -1;
            }
            while (owed >= DemoRoom.STEP) {
                owed -= DemoRoom.STEP;
                now += DemoRoom.STEP;
                boolean dead = room.act == DemoRoom.Act.DEAD;
                room.tick(in);
                if (!dead && room.act == DemoRoom.Act.DEAD) keepBest();
                lines.build(room, aspect, now);
            }
            sound.play(room.heard);
            room.heard = 0;
            count = lines.lines;
            buffer.position(0);
            buffer.put(lines.out, 0, count * DemoLines.EACH);
        }
        GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT);
        GLES20.glUseProgram(program);
        GLES20.glEnable(GLES20.GL_BLEND);
        GLES20.glBlendFunc(GLES20.GL_SRC_ALPHA, GLES20.GL_ONE); // light on light
        buffer.position(0);
        GLES20.glVertexAttribPointer(place, 2, GLES20.GL_FLOAT, false, 24, buffer);
        GLES20.glEnableVertexAttribArray(place);
        buffer.position(2);
        GLES20.glVertexAttribPointer(ink, 4, GLES20.GL_FLOAT, false, 24, buffer);
        GLES20.glEnableVertexAttribArray(ink);
        float unit = height / 1080f;
        pass(count, 7 * unit, 0.16f);
        pass(count, 2.2f * unit, 1);
    }

    private void pass(int count, float width, float strong) {
        GLES20.glLineWidth(Math.min(widest, width));
        GLES20.glUniform1f(strength, strong);
        GLES20.glDrawArrays(GLES20.GL_LINES, 0, count * 2);
    }
}
