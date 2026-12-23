package org.themoonpeople.chronicletwo.demo;

import org.themoonpeople.chronicletwo.demo.DemoRoom.Act;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Drop;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Enemy;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Mood;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Note;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Shot;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Spark;

/**
 * Turns the install demo's room into lines on the screen (docs/INSTALL_DEMO.md): x and y from -1 to 1 and a colour for each end. Every
 * shape here is our own; nothing is the game's. No Android in here, and nothing is allocated while playing.
 */
public final class DemoLines {
    /** x, y, r, g, b, a for each end of each line. */
    public static final int EACH = 12;
    public final float[] out = new float[9000 * EACH];
    public int lines;

    private static final float FOV = (float) Math.tan(Math.toRadians(21)); // the game's 52 degrees across a 4:3 picture
    private static final float NEAR = 2, FAR = 620;

    private float aspect;
    private float eyeX, eyeY, eyeZ, rightX, rightZ, upX, upY, upZ, frontX, frontY, frontZ;
    private float r, g, b, a;

    private static final int TRAIL = DemoPose.TRAIL;
    private final DemoPose self = new DemoPose();
    private float faint = 1; // what is drawn now is this strong,
    private boolean grey;    // and without its colours: a ghost,
    private float offX;      // and this far to the side: another room

    /** The others in the room; none until there is a connection. */
    DemoOthers others = new DemoOthers();

    /** What the demo shows about the setup behind it; negative when there is none. */
    public float setup = -1;
    public String setupText = "";
    public boolean setupDone;

    public void build(DemoRoom room, float aspect, float now) {
        this.aspect = aspect;
        lines = 0;
        setupShown = setupShown < 0 || setupDone ? setup : Math.max(setupShown, setupShown + (setup - setupShown) * 0.015f);
        view(room);
        roomLines(room);
        screen(room, now);
        for (Drop d : room.drops) if (d.alive) drop(d, now);
        for (int i = 0; i < DemoRoom.ENEMIES; i++) if (room.enemies[i].alive) enemy(room.enemies[i], now);
        nextDoor(room, others.west, -1, now);
        nextDoor(room, others.east, 1, now);
        self.set(room);
        monica(self, now);
        for (Shot s : room.shots) if (s.alive) shot(s, now);
        for (Spark s : room.sparks) {
            if (s.life <= 0) continue;
            ink(s.r, s.g, s.b, Math.min(1, 1.4f * s.life / s.most));
            line(s.x - s.ax / 2, s.y - s.ay / 2, s.z - s.az / 2, s.x + s.ax / 2, s.y + s.ay / 2, s.z + s.az / 2);
        }
        if (room.locked && room.target >= 0) reticle(room.enemies[room.target], now);
        for (Note n : room.notes) if (n.life > 0) note(n);
        if (room.stage == DemoRoom.Stage.PLAY) hud(room, now); else title(room, now);
    }

    // ---- for tools/demo: two neighbours without a hub, a player in the west and a ghost in the east ----

    public void meet(int[] me, int first, int second, boolean ghost) {
        others.message(new byte[]{1, 1, (byte) me[0], (byte) me[1], 8, 1, 0, 2, 0, 0, 0, 0, 0});
        for (int i = 0; i < 2; i++) {
            byte[] card = new byte[23];
            card[0] = 2;
            card[1] = (byte) (i * 7);
            card[2] = (byte) (first - i * 9);
            card[3] = (byte) (second - i * 5);
            card[4] = (byte) (i == 1 && ghost ? 1 : 0);
            card[5] = 1;
            others.message(card);
        }
    }

    public void hear(int which, DemoRoom room) {
        byte[] scene = DemoOthers.scene(room), out = new byte[scene.length + 1];
        out[0] = 9;
        out[1] = (byte) (which * 7);
        System.arraycopy(scene, 1, out, 2, scene.length - 1);
        others.message(out);
    }

    /** What the room would tell the hub now. */
    public static byte[] said(DemoRoom room) {
        return DemoOthers.scene(room);
    }

    public void stepOthers() {
        others.step(DemoRoom.STEP);
    }

    // ---- the view ----

    private void view(DemoRoom room) {
        eyeX = room.camX;
        eyeY = room.camY;
        eyeZ = room.camZ;
        if (room.shake > 0) {
            eyeX += DemoRoom.sin(room.shake * 71) * room.shake * 2.2f;
            eyeY += DemoRoom.sin(room.shake * 97) * room.shake * 2.2f;
        }
        float dx = room.lookX - eyeX, dy = room.lookY - eyeY, dz = room.lookZ - eyeZ;
        float d = (float) Math.sqrt(dx * dx + dy * dy + dz * dz);
        frontX = dx / d;
        frontY = dy / d;
        frontZ = dz / d;
        float flat = DemoRoom.length(frontX, frontZ);
        rightX = frontZ / flat;
        rightZ = -frontX / flat;
        upX = -frontX * frontY / flat;
        upY = flat;
        upZ = -frontZ * frontY / flat;
    }

    private void ink(float r, float g, float b, float a) {
        if (grey) {
            float light = 0.35f * r + 0.45f * g + 0.2f * b;
            r = light * 0.85f;
            g = light * 0.95f;
            b = Math.min(1, light * 1.1f);
        }
        this.r = r;
        this.g = g;
        this.b = b;
        this.a = a * faint;
    }

    private void line(float x1, float y1, float z1, float x2, float y2, float z2) {
        x1 += offX - eyeX;
        y1 -= eyeY;
        z1 -= eyeZ;
        x2 += offX - eyeX;
        y2 -= eyeY;
        z2 -= eyeZ;
        float u1 = x1 * rightX + z1 * rightZ, v1 = x1 * upX + y1 * upY + z1 * upZ, w1 = x1 * frontX + y1 * frontY + z1 * frontZ;
        float u2 = x2 * rightX + z2 * rightZ, v2 = x2 * upX + y2 * upY + z2 * upZ, w2 = x2 * frontX + y2 * frontY + z2 * frontZ;
        if (w1 < NEAR && w2 < NEAR) return;
        if (w1 < NEAR) {
            float t = (NEAR - w1) / (w2 - w1);
            u1 += (u2 - u1) * t;
            v1 += (v2 - v1) * t;
            w1 = NEAR;
        } else if (w2 < NEAR) {
            float t = (NEAR - w2) / (w1 - w2);
            u2 += (u1 - u2) * t;
            v2 += (v1 - v2) * t;
            w2 = NEAR;
        }
        put(u1 / (w1 * FOV * aspect), v1 / (w1 * FOV), fade(w1), u2 / (w2 * FOV * aspect), v2 / (w2 * FOV), fade(w2));
    }

    private static float fade(float w) {
        return Math.max(0.12f, Math.min(1, 1.25f - w / FAR));
    }

    private void put(float x1, float y1, float f1, float x2, float y2, float f2) {
        if (lines * EACH + EACH > out.length) return;
        int at = lines++ * EACH;
        out[at] = x1;
        out[at + 1] = y1;
        out[at + 2] = r;
        out[at + 3] = g;
        out[at + 4] = b;
        out[at + 5] = a * f1;
        out[at + 6] = x2;
        out[at + 7] = y2;
        out[at + 8] = r;
        out[at + 9] = g;
        out[at + 10] = b;
        out[at + 11] = a * f2;
    }

    // ---- the room ----

    private void roomLines(DemoRoom room) {
        float half = DemoRoom.HALF, step = half / 5;
        for (int i = -5; i <= 5; i++) {
            boolean edge = Math.abs(i) == 5;
            ink(0.16f, 0.62f, 0.70f, edge ? 0.9f : 0.34f);
            for (int j = -5; j < 5; j++) { // in pieces, so that each fades with its distance
                line(i * step, 0, j * step, i * step, 0, (j + 1) * step);
                line(j * step, 0, i * step, (j + 1) * step, 0, i * step);
            }
        }
        for (int side = 0; side < 4; side += 2) { // the other two are windows
            for (int i = -5; i <= 5; i++) {
                ink(0.20f, 0.42f, 0.72f, 0.34f);
                // Behind the screen there is no pattern, only the wall's ends.
                boolean behind = side == 0 && Math.abs(i * step) < DemoRoom.SCREEN_WIDE;
                boolean doorway = Math.abs(i) == 3 || (side == 2 && i == 0);
                if (!behind && !doorway) wall(side, i * step, 0, i * step, 96);
                if (i == 5) continue;
                ink(0.20f, 0.42f, 0.72f, 0.6f);
                wall(side, i * step, 96, (i + 1) * step, 96);
            }
        }
        // The doorways they come through.
        for (int gate = 0; gate < room.gates.length; gate++) {
            float glow = room.gates[gate], x = DemoRoom.GATE_X[gate];
            int side = DemoRoom.GATE_Z[gate] > 0 ? 0 : 2;
            ink(0.55f + 0.4f * glow, 0.35f, 0.95f, 0.45f + 0.55f * glow);
            for (int k = 0; k <= (glow > 0 ? 2 : 0); k++) {
                float w = 26 - k * 7 * glow, h = 40 - k * 7 * glow;
                wall(side, x - w, 0, x - w, h);
                wall(side, x + w, 0, x + w, h);
                wall(side, x - w, h, x, h + 14);
                wall(side, x + w, h, x, h + 14);
            }
        }
    }

    private void wall(int side, float u1, float y1, float u2, float y2) {
        float half = DemoRoom.HALF;
        switch (side) {
            case 0: line(u1, y1, half, u2, y2, half); break;
            case 1: line(half, y1, u1, half, y2, u2); break;
            case 2: line(u1, y1, -half, u2, y2, -half); break;
            default: line(-half, y1, u1, -half, y2, u2); break;
        }
    }

    // ---- things that turn: a place, a way to face and a tilt about a point ----

    private float atX, atY, atZ, yawS, yawC, tiltS, tiltC, tiltY;

    private void place(float x, float y, float z, float yaw, float tilt, float about) {
        atX = x * deep;
        atY = y;
        atZ = z;
        yawS = DemoRoom.sin(yaw);
        yawC = DemoRoom.cos(yaw);
        tiltS = DemoRoom.sin(tilt);
        tiltC = DemoRoom.cos(tilt);
        tiltY = about;
    }

    private final float[] p = new float[3];

    /** From her own right, up and front to the room's. */
    private void world(float x, float y, float z) {
        float up = y - tiltY;
        float front = (z * tiltC + up * tiltS) * large;
        up = (up * tiltC - z * tiltS + tiltY) * large;
        x *= large;
        p[0] = atX + x * yawC + front * yawS;
        p[1] = atY + up;
        p[2] = atZ - x * yawS + front * yawC;
    }

    private void own(float x1, float y1, float z1, float x2, float y2, float z2) {
        world(x1, y1, z1);
        float x = p[0], y = p[1], z = p[2];
        world(x2, y2, z2);
        line(x, y, z, p[0], p[1], p[2]);
    }

    private void ring(float x, float y, float z, float across, float up, int sides, boolean lying) {
        float px = x + across, py = y, pz = z;
        for (int i = 1; i <= sides; i++) {
            float t = i * 2 * (float) Math.PI / sides, c = DemoRoom.cos(t) * across, s = DemoRoom.sin(t) * up;
            float nx = x + c, ny = lying ? y : y + s, nz = lying ? z + s : z;
            own(px, py, pz, nx, ny, nz);
            px = nx;
            py = ny;
            pz = nz;
        }
    }

    // ---- Monica: a figure of lines, posed by what she does ----

    private float handX, handY, handZ, bladeX, bladeY, bladeZ;

    private static float mix(float from, float to, float t) {
        return from + (to - from) * Math.max(0, Math.min(1, t));
    }

    /** 0 before from, 1 after to, soft between. */
    private static float ease(float t, float from, float to) {
        t = Math.max(0, Math.min(1, (t - from) / (to - from)));
        return t * t * (3 - 2 * t);
    }

    /** Sword hand and blade by two angles about the shoulder: round (0 front, + right) and up. */
    private void sword(float round, float up, float reach, float bladeRound, float bladeUp) {
        handX = 2.2f + DemoRoom.sin(round) * DemoRoom.cos(up) * reach;
        handY = 14 + DemoRoom.sin(up) * reach;
        handZ = DemoRoom.cos(round) * DemoRoom.cos(up) * reach;
        bladeX = handX + DemoRoom.sin(bladeRound) * DemoRoom.cos(bladeUp) * 15;
        bladeY = handY + DemoRoom.sin(bladeUp) * 15;
        bladeZ = handZ + DemoRoom.cos(bladeRound) * DemoRoom.cos(bladeUp) * 15;
    }

    // Each swing of the combo: where the blade starts and ends (round, up).
    private static final float[][] SWINGS = {{1.9f, 0.5f, -1.5f, -0.2f}, {-1.8f, 0.1f, 1.6f, 0.2f}, {1.2f, -0.7f, -0.9f, 1.0f}, {-1.4f, 0.9f, 1.5f, -0.4f},
            {0.3f, 1.9f, -0.1f, -0.7f}};
    private static final float[][] CUTS = {{0.30f, 0.48f}, {0.22f, 0.38f}, {0.24f, 0.45f}, {0.36f, 0.51f}, {0.30f, 0.55f}};

    private void monica(DemoPose m, float now) {
        float hip = 9.4f, lean = 0, tilt = 0, sway = 0, footL = 0, footR = 0, liftL = 0, liftR = 0, wideL = -1.6f, wideR = 1.6f;
        float leftX = -4.2f, leftY = 10, leftZ = 2;
        float flying = 0;
        boolean cutting = false;
        float breath = DemoRoom.sin(now * 2.6f) * 0.25f;
        sword(0.9f, -0.75f, 5.2f, 0.35f, -0.35f);
        float run = Math.min(1, m.speed / 170);
        switch (m.act) {
            case MOVE:
            case AIM:
            case CHARGE:
                if (m.speed > 5) {
                    float phase = m.stride * (run > 0.7f ? 0.075f : 0.13f);
                    float s = DemoRoom.sin(phase), c = DemoRoom.cos(phase), far = 2.2f + 3.6f * run;
                    float along = DemoRoom.cos(m.moveYaw - m.yaw), across = DemoRoom.sin(m.moveYaw - m.yaw);
                    footL = s * far * along;
                    footR = -s * far * along;
                    wideL += s * far * across;
                    wideR -= s * far * across;
                    liftL = Math.max(0, c) * (1 + 3 * run);
                    liftR = Math.max(0, -c) * (1 + 3 * run);
                    lean = 0.28f * run * along;
                    hip -= Math.abs(s) * 0.7f * run;
                    leftZ = -s * 4 * run + 1;
                    leftY = 10 + Math.abs(s) * 1.5f * run;
                    sword(0.8f - 0.3f * s, -0.8f + 0.25f * s * run, 5.2f, 0.5f, -0.5f - 0.3f * run);
                } else {
                    footL = 2.6f;
                    footR = -1.8f;
                    hip -= 0.5f - breath * 0.4f;
                }
                if (m.act == Act.CHARGE) {
                    hip -= 1.2f;
                    sword(2.3f, -0.35f, 5, 2.7f, 0.15f);
                } else if (m.act == Act.AIM) {
                    leftX = -1.2f;
                    leftY = 14;
                    leftZ = 6;
                }
                break;
            case COMBO: {
                float[] w = SWINGS[m.combo], cut = CUTS[m.combo];
                float t = ease(m.part, cut[0], cut[1]);
                float wind = ease(m.part, 0, cut[0]);
                float rest = ease(m.part, 0.75f, 1);
                float round = mix(mix(0.9f, w[0], wind), w[2], t), up = mix(mix(-0.6f, w[1], wind), w[3], t);
                round = mix(round, 0.9f, rest);
                up = mix(up, -0.6f, rest);
                sword(round * 0.8f, up * 0.8f, 5.6f, round, up);
                sway = -round * 0.22f;
                lean = mix(-0.08f, 0.30f, t);
                footL = mix(2.6f, (m.combo & 1) == 0 ? 5.5f : -3, t);
                footR = mix(-1.8f, (m.combo & 1) == 0 ? -3.5f : 5, t);
                hip -= 0.9f * t;
                if (m.combo == 4) flying = 5 * DemoRoom.sin((float) Math.PI * Math.min(1, m.part / 0.5f));
                leftZ = -3 * t;
                cutting = m.part > cut[0] - 0.04f && m.part < cut[1] + 0.06f;
                break;
            }
            case LUNGE: {
                float t = ease(m.part, 0.28f, 0.46f);
                sword(0.2f, mix(1.9f, -0.35f, t), 5.8f, 0.05f, mix(2.3f, -0.45f, t));
                lean = mix(-0.15f, 0.55f, t);
                footL = 5;
                footR = -5;
                liftL = m.y > 1 ? 3 : 0;
                leftZ = -3;
                cutting = m.part > 0.25f && m.part < 0.55f;
                break;
            }
            case SLAM: {
                float t = ease(m.part, 0.52f, 0.66f);
                sword(0.05f, mix(2.0f, -0.6f, t), 5.8f, 0, mix(2.5f, -0.5f, t));
                lean = mix(-0.25f, 0.6f, t);
                hip -= 3.2f * t * (1 - ease(m.part, 0.8f, 1));
                footL = 4;
                footR = -4;
                liftL = liftR = Math.min(3.5f, m.y * 0.4f);
                leftX = -1;
                leftY = handY;
                leftZ = handZ - 1;
                cutting = m.part > 0.5f && m.part < 0.72f;
                break;
            }
            case GUARD:
            case RECOIL:
                sword(0.55f, 0.05f, 5, -1.45f, 0.42f);
                leftX = -2.5f;
                leftY = 15.5f;
                leftZ = 5;
                footL = 3.4f;
                footR = -2.8f;
                hip -= 1.4f;
                lean = m.act == Act.RECOIL ? -0.28f : 0.05f;
                break;
            case CAST:
                leftX = -0.6f;
                leftY = 14.5f;
                leftZ = m.part < 0.3f ? 4 : 7.4f;
                footL = 3.5f;
                footR = -2.5f;
                lean = 0.12f;
                break;
            case DODGE:
                tilt = 2 * (float) Math.PI * ease(m.part, 0.08f, 0.88f);
                liftL = liftR = 2.5f * DemoRoom.sin(m.part * (float) Math.PI);
                leftY = 18;
                leftZ = 0;
                break;
            case HURT:
                lean = -0.45f;
                leftX = -6;
                leftY = 13;
                footL = 2;
                footR = -3.5f;
                break;
            case DOWN:
                tilt = -1.5f * ease(m.part, 0, 0.8f);
                leftX = -7;
                leftY = 15;
                break;
            case RISE:
                tilt = -1.5f * (1 - ease(m.part, 0, 1));
                hip -= 3 * DemoRoom.sin(m.part * (float) Math.PI);
                break;
            case DEAD:
                tilt = -1.52f * ease(m.part, 0.2f, 1);
                hip -= 2 * ease(m.part, 0, 0.3f) * (1 - ease(m.part, 0.5f, 1));
                leftX = -7;
                leftY = 14;
                break;
        }
        if (m.unhurt > 0 && (m.act == Act.MOVE || m.act == Act.COMBO) && (int) (now * 14) % 2 == 0) return;
        float ground = m.act == Act.DODGE ? 9 : m.act == Act.DOWN || m.act == Act.DEAD || m.act == Act.RISE ? 1.5f : 9;
        place(m.x, m.y + flying, m.z, m.yaw + sway * 0.4f, tilt, ground);
        float chest = hip + 5.3f + breath * 0.2f, chestZ = lean * 5.3f, neck = chest + 1.3f, headY = chest + 3.4f, headZ = lean * 8.2f;
        // Lines that say where the ground is under her.
        ink(0.9f, 0.4f, 0.55f, 0.22f);
        float keep = atY;
        atY = 0.2f;
        float t0 = tiltS, t1 = tiltC;
        tiltS = 0;
        tiltC = 1;
        ring(0, 0, 0, 5, 5, 14, true);
        tiltS = t0;
        tiltC = t1;
        atY = keep;
        ink(1, 0.62f, 0.72f, 1);
        leg(-1.3f, hip, wideL, liftL, footL);
        leg(1.3f, hip, wideR, liftR, footR);
        ink(1, 0.82f, 0.88f, 1);
        // Hips, waist, chest and a short skirt.
        own(-1.5f, hip, 0, 1.5f, hip, 0);
        own(-1.5f, hip, 0, -0.9f, hip + 2.4f, lean * 2.4f);
        own(1.5f, hip, 0, 0.9f, hip + 2.4f, lean * 2.4f);
        own(-0.9f, hip + 2.4f, lean * 2.4f, -2.2f, chest, chestZ);
        own(0.9f, hip + 2.4f, lean * 2.4f, 2.2f, chest, chestZ);
        own(-2.2f, chest, chestZ, 2.2f, chest, chestZ);
        own(0, hip + 2.4f, lean * 2.4f + 0.8f, 0, chest, chestZ + 1.2f);
        own(-2.2f, chest, chestZ, 0, neck, chestZ + 0.2f);
        own(2.2f, chest, chestZ, 0, neck, chestZ + 0.2f);
        ink(0.95f, 0.45f, 0.60f, 0.9f);
        float flare = 2.6f + 0.5f * run, back = -1.2f - 1.4f * run;
        for (int i = 0; i < 8; i++) {
            float t = i * (float) Math.PI / 4, n = t + (float) Math.PI / 4;
            float x1 = DemoRoom.sin(t), z1 = DemoRoom.cos(t), x2 = DemoRoom.sin(n), z2 = DemoRoom.cos(n);
            own(x1 * flare, hip - 2.6f, z1 * flare + back * 0.4f, x2 * flare, hip - 2.6f, z2 * flare + back * 0.4f);
            if ((i & 1) == 0) own(x1 * 1.4f, hip + 0.4f, z1, x1 * flare, hip - 2.6f, z1 * flare + back * 0.4f);
        }
        // The head, a fringe and a long tail of hair that lags behind her.
        ink(1, 0.88f, 0.90f, 1);
        ring(0, headY, headZ + 0.2f, 1.5f, 1.9f, 10, false);
        own(0, headY - 1.9f, headZ + 0.2f, 0, headY - 0.4f, headZ + 1.6f);
        own(0, headY + 1.9f, headZ + 0.2f, 0, headY - 0.4f, headZ + 1.6f);
        ink(1, 0.36f, 0.30f, 1);
        for (int i = -1; i <= 1; i++) own(i * 0.9f, headY + 1.8f, headZ - 0.2f, i * 1.5f, headY + 0.3f, headZ + 1.3f);
        float hx = 0, hy = headY + 1.2f, hz = headZ - 1.6f;
        for (int i = 0; i < 6; i++) {
            float swing = DemoRoom.sin(now * 5 - i * 0.7f) * (0.25f + 0.5f * run);
            float nx = swing * i * 0.35f, ny = hy - 1.9f + 1.25f * run, nz = hz - 0.5f - 1.4f * run;
            float w = 0.9f - i * 0.12f;
            own(hx - w, hy, hz, nx - w + 0.12f, ny, nz);
            own(hx + w, hy, hz, nx + w - 0.12f, ny, nz);
            own(nx - w, ny, nz, nx + w, ny, nz);
            hx = nx;
            hy = ny;
            hz = nz;
        }
        // Arms. The left one has the armlet.
        ink(1, 0.82f, 0.88f, 1);
        limb(2.2f, chest, chestZ, handX, handY - 14 + chest, handZ + chestZ, 0.8f, -1.2f, -0.8f);
        limb(-2.2f, chest, chestZ, leftX, leftY - 14 + chest, leftZ + chestZ, -0.8f, -1.2f, -0.8f);
        boolean magic = m.act == Act.AIM || m.act == Act.CAST;
        ink(1, 0.6f, 0.35f, magic ? 1 : 0.7f);
        ring(leftX, leftY - 14 + chest, leftZ + chestZ - 0.8f, 0.9f, 0.9f, 6, false);
        if (magic) {
            float big = 1.6f + 0.5f * DemoRoom.sin(now * 20);
            for (int i = 0; i < 3; i++) {
                float t = now * 6 + i * 2.1f, s = DemoRoom.sin(t) * big, c = DemoRoom.cos(t) * big;
                own(leftX + s, leftY - 14 + chest + c, leftZ + chestZ + 2, leftX - s, leftY - 14 + chest - c, leftZ + chestZ + 2);
            }
        }
        blade(m, chest - 14, chestZ, cutting, now);
    }

    private void leg(float x, float hip, float footX, float lift, float footZ) {
        limb(x, hip, 0, footX, lift + 0.4f, footZ, 0, 0.4f, 2.2f);
        own(footX, lift + 0.4f, footZ, footX, lift * 0.7f, footZ + 2);
    }

    /** Two bones with the joint pushed out one way. */
    private void limb(float x1, float y1, float z1, float x2, float y2, float z2, float outX, float outY, float outZ) {
        float mx = (x1 + x2) / 2 + outX, my = (y1 + y2) / 2 + outY, mz = (z1 + z2) / 2 + outZ;
        own(x1 - 0.35f, y1, z1, mx - 0.25f, my, mz);
        own(x1 + 0.35f, y1, z1, mx + 0.25f, my, mz);
        own(mx, my, mz, x2, y2, z2);
    }

    private void blade(DemoPose m, float up, float front, boolean cutting, float now) {
        float hy = handY + up, by = bladeY + up, hz = handZ + front, bz = bladeZ + front;
        boolean broken = m.sword <= 0, low = m.sword < DemoRoom.MAX_SWORD * 0.25f && (int) (now * 6) % 2 == 0;
        float length = broken ? 0.3f : 1;
        float bx = handX + (bladeX - handX) * length;
        by = hy + (by - hy) * length;
        bz = hz + (bz - hz) * length;
        boolean ready = m.act == Act.CHARGE && m.time > 20f / 30 && (int) (now * 16) % 2 == 0;
        if (ready) ink(1, 1, 0.5f, 1); else if (low || broken) ink(1, 0.4f, 0.3f, 1); else ink(0.65f, 0.95f, 1, 1);
        own(handX - 0.4f, hy, hz, bx, by, bz);
        own(handX + 0.4f, hy, hz, bx, by, bz);
        own(handX - 1.1f, hy + 0.3f, hz + 0.5f, handX + 1.1f, hy - 0.3f, hz + 0.5f);
        // The blade's way through the air.
        if (!cutting) {
            m.trailUsed = 0;
            return;
        }
        world(handX + (bx - handX) * 0.35f, hy + (by - hy) * 0.35f, hz + (bz - hz) * 0.35f);
        int at = m.trailAt * 6;
        m.trail[at] = p[0];
        m.trail[at + 1] = p[1];
        m.trail[at + 2] = p[2];
        world(bx, by, bz);
        m.trail[at + 3] = p[0];
        m.trail[at + 4] = p[1];
        m.trail[at + 5] = p[2];
        m.trailAt = (m.trailAt + 1) % TRAIL;
        m.trailUsed = Math.min(TRAIL, m.trailUsed + 1);
        for (int i = 1; i < m.trailUsed; i++) {
            int one = ((m.trailAt - i + TRAIL) % TRAIL) * 6, two = ((m.trailAt - i - 1 + TRAIL) % TRAIL) * 6;
            float strong = 0.9f * (1 - i / (float) TRAIL);
            ink(0.55f, 0.9f, 1, strong);
            line(m.trail[one + 3], m.trail[one + 4], m.trail[one + 5], m.trail[two + 3], m.trail[two + 4], m.trail[two + 5]);
            ink(0.45f, 0.8f, 1, strong * 0.45f);
            line(m.trail[one], m.trail[one + 1], m.trail[one + 2], m.trail[one + 3], m.trail[one + 4], m.trail[one + 5]);
        }
    }

    // ---- next door: the side walls are windows on the rooms of two others, whose fights go on behind them ----

    // Their rooms are drawn shallower than they are, and they themselves larger, so that they can be made out from the middle of this one.
    private static final float DEEP = 0.5f, LARGE = 1.5f, NEXT = DemoRoom.HALF * (1 + DEEP) + 10; // from one room's middle to the next one's
    private float deep = 1, large = 1;

    private void nextDoor(DemoRoom room, DemoOthers.Other o, int side, float now) {
        float half = DemoRoom.HALF, wall = side * half;
        boolean lit = o != null && o.shown > 0;
        // The window's frame: brighter when somebody is there.
        ink(0.35f, 0.75f, 0.95f, lit ? 0.75f : 0.35f);
        line(wall, 96, -half, wall, 96, half);
        for (int k = -1; k <= 1; k += 2) line(wall, 0, k * half, wall, 96, k * half);
        if (!lit) return;
        // A glint on the glass.
        ink(0.6f, 0.85f, 1, 0.16f);
        for (int k = 0; k < 4; k++) {
            float z = -half * 0.72f + k * 11 + (k > 1 ? half * 1.05f : 0);
            line(wall, 24, z, wall, 78, z + 40);
        }
        offX = side * NEXT;
        faint = o.shown * (o.ghost ? 0.45f : 0.8f);
        grey = o.ghost;
        ink(0.16f, 0.62f, 0.70f, 0.45f);
        for (int i = -2; i <= 2; i++) {
            float at = i * half / 2;
            line(at * DEEP, 0, -half, at * DEEP, 0, half);
            line(-half * DEEP, 0, at, half * DEEP, 0, at);
        }
        deep = DEEP;
        large = LARGE;
        for (DemoRoom.Enemy e : o.enemies) if (e.alive && e.mood != null) enemy(e, now);
        for (int i = 0; i < o.pop.length; i++) {
            float left = o.pop[i];
            if (left <= 0) continue;
            ink(0.75f, 0.5f, 1, left);
            float far = 8 + 40 * (1 - left);
            for (int k = 0; k < 10; k++) {
                float t = k * 0.628f, s = DemoRoom.sin(t), c = DemoRoom.cos(t), up = 10 + 14 * DemoRoom.sin(k * 2.4f) * (1 - left);
                line(o.popX[i] * DEEP + s * far, up, o.popZ[i] + c * far, o.popX[i] * DEEP + s * (far + 9 * left), up, o.popZ[i] + c * (far + 9 * left));
            }
        }
        monica(o.pose, now);
        deep = large = 1;
        offX = 0;
        grey = false;
        faint = o.shown;
        // Who it is, on the glass.
        if (o.own) ink(1, 0.82f, 0.3f, 1); else if (o.ghost) ink(0.65f, 0.75f, 0.85f, 0.8f); else ink(0.75f, 1, 1, 1);
        glassText(side, o.name, 58, 8);
        ink(0.95f, 0.8f, 0.45f, o.ghost ? 0.6f : 0.95f);
        glassText(side, o.said(), 46, 8);
        if (o.ghost) {
            ink(0.6f, 0.7f, 0.8f, 0.6f);
            glassText(side, "GHOST", 69, 4.5f);
        }
        faint = 1;
    }

    /** Words in the middle of a side window, to be read from this room. */
    private void glassText(int side, String words, float y, float high) {
        float unit = high / 6, pen = -words.length() * 5.6f * unit / 2, x = side * (DemoRoom.HALF - 1);
        for (int i = 0; i < words.length(); i++) {
            char c = Character.toUpperCase(words.charAt(i));
            String s = c < 128 ? STROKES[c] : null;
            for (int k = 0; s != null && k + 3 < s.length(); k += 4) {
                line(x, y + (s.charAt(k + 1) - '0') * unit, -side * (pen + (s.charAt(k) - '0') * unit), x, y + (s.charAt(k + 3) - '0') * unit, -side * (pen + (s.charAt(k + 2) - '0') * unit));
            }
            pen += 5.6f * unit;
        }
    }

    // ---- the enemies and the rest ----

    private void enemy(Enemy e, float now) {
        float wind = e.mood == Mood.WIND ? Math.min(1, e.time / 0.6f) : 0;
        float long_ = e.mood == Mood.LEAP ? 1.6f : 1 + wind * 0.15f, thin = e.mood == Mood.LEAP ? 0.75f : 1 + wind * 0.3f;
        boolean stunned = e.mood == Mood.STUN;
        if (e.flash > 0.3f) ink(1, 1, 1, 1);
        else if (e.mood == Mood.WIND || e.mood == Mood.LEAP) ink(1, 0.75f - 0.45f * wind, 0.25f, 1);
        else if (stunned) ink(0.55f, 0.75f, 1, 0.8f);
        else ink(0.72f, 0.42f, 1, 1);
        place(e.x, e.y, e.z, e.yaw, stunned ? 0.7f + 0.2f * DemoRoom.sin(now * 9) : e.mood == Mood.LEAP ? 0.35f : 0, 0);
        // The body: a long diamond with a point to the front.
        float w = 4.6f * thin, h = 6 * thin, front = 8 * long_, back = -6;
        for (int i = 0; i < 4; i++) {
            float x = i == 0 ? w : i == 2 ? -w : 0, y = i == 1 ? h : i == 3 ? -h : 0;
            float nx = i == 3 ? w : i == 1 ? -w : 0, ny = i == 0 ? h : i == 2 ? -h : 0;
            own(x, y, 0, 0, 0, front);
            own(x, y, 0, 0, 0, back);
            own(x, y, 0, nx, ny, 0);
        }
        // Three blades that turn about it.
        for (int i = 0; i < 3; i++) {
            float t = e.spin + i * 2.094f, s = DemoRoom.sin(t), c = DemoRoom.cos(t);
            float in = 7.5f * thin, far = 11 * thin;
            own(s * in, 1.6f, c * in, s * far, 0, c * far);
            own(s * in, -1.6f, c * in, s * far, 0, c * far);
            own(s * in, 1.6f, c * in, s * in, -1.6f, c * in);
        }
        // Its eye.
        ink(1, 0.95f, 0.6f, 1);
        ring(0, 1, front * 0.55f, 1.3f, stunned ? 0.3f : 1.3f, 6, false);
        // Its shadow.
        ink(0.5f, 0.3f, 0.8f, 0.25f);
        place(e.x, 0.2f, e.z, e.yaw, 0, 0);
        ring(0, 0, 0, 6, 6, 8, true);
    }

    private void shot(Shot s, float now) {
        ink(1, 0.6f, 0.3f, 1);
        place(s.x, s.y, s.z, DemoRoom.angle(s.dx, s.dz), 0, 0);
        for (int i = 0; i < 4; i++) {
            float t = now * 15 + i * 0.785f, c = DemoRoom.cos(t) * 3, d = DemoRoom.sin(t) * 3;
            own(c, d, 0, -c, -d, 0);
        }
        own(0, 0, 4, 0, 0, -8);
    }

    private void drop(Drop d, float now) {
        if (d.time > 11 && (int) (now * 8) % 2 == 0) return;
        place(d.x, 4 + DemoRoom.sin(now * 3) * 1, d.z, now * 2, 0, 0);
        if (d.kind == DemoRoom.BREAD) {
            ink(1, 0.78f, 0.35f, 1);
            ring(0, 0, 0, 4, 2.2f, 10, false);
            for (int i = -1; i <= 1; i++) own(i * 1.7f - 0.5f, -0.9f, 0, i * 1.7f + 0.5f, 1.2f, 0);
        } else {
            ink(0.5f, 0.85f, 1, 1);
            own(-2.2f, -2.4f, 0, 2.2f, -2.4f, 0);
            own(-2.2f, -2.4f, 0, -1, 1.4f, 0);
            own(2.2f, -2.4f, 0, 1, 1.4f, 0);
            own(-1.6f, 1.4f, 0, 1.6f, 1.4f, 0);
            own(-1, 1.4f, 0, -1.6f, 3, 0);
            own(1, 1.4f, 0, 1.6f, 3, 0);
        }
    }

    private void reticle(Enemy e, float now) {
        if (!onScreen(e.x, e.y, e.z)) return;
        float size = Math.max(0.05f, 11 / (depth * FOV));
        ink(1, 0.85f, 0.35f, 1);
        float turn = now * 1.5f;
        for (int i = 0; i < 4; i++) {
            float t = turn + i * (float) Math.PI / 2, u = t + 0.7f;
            put(spotX + DemoRoom.sin(t) * size / aspect, spotY + DemoRoom.cos(t) * size, 1, spotX + DemoRoom.sin(u) * size / aspect, spotY + DemoRoom.cos(u) * size, 1);
        }
        float left = Math.min(1, e.hp / 26);
        ink(1, 0.35f, 0.35f, 0.9f);
        put(spotX - size / aspect, spotY + size * 1.25f, 1, spotX + (2 * left - 1) * size / aspect, spotY + size * 1.25f, 1);
    }

    private float spotX, spotY, depth;

    private boolean onScreen(float x, float y, float z) {
        x -= eyeX;
        y -= eyeY;
        z -= eyeZ;
        depth = x * frontX + y * frontY + z * frontZ;
        if (depth < NEAR) return false;
        spotX = (x * rightX + z * rightZ) / (depth * FOV * aspect);
        spotY = (x * upX + y * upY + z * upZ) / (depth * FOV);
        return true;
    }

    private void note(Note n) {
        if (!onScreen(n.x, n.y, n.z)) return;
        ink(1, 0.9f, 0.5f, Math.min(1, n.life * 2));
        text(n.text, spotX, spotY, 0.045f, 0.5f);
    }

    // ---- the words and the bars: y from -1 to 1, x in the same units before the aspect ----

    private void hud(DemoRoom m, float now) {
        float left = -0.95f, top = 0.90f;
        ink(1, 0.82f, 0.88f, 1);
        text("MONICA", left, top - 0.05f, 0.045f, 0);
        bar(left, top - 0.10f, 0.42f, m.hp / DemoRoom.MAX_HP, m.hp < 14 && (int) (now * 5) % 2 == 0 ? 2 : 0, "HP");
        bar(left, top - 0.16f, 0.34f, m.sword / DemoRoom.MAX_SWORD, 1, "SWORD");
        bar(left, top - 0.22f, 0.34f, m.armlet / DemoRoom.MAX_ARMLET, 3, "MAGIC");
        ink(1, 0.85f, 0.4f, 1);
        text(number(m.score), 0.95f, top - 0.06f, 0.075f, 1);
        ink(0.8f, 0.7f, 0.45f, 0.9f);
        text("BEST " + number(Math.max(m.best, m.score)), 0.95f, top - 0.13f, 0.035f, 1);
        if (m.times > 1) {
            ink(0.6f, 1, 0.7f, 1);
            text("x" + m.times, 0.95f, top - 0.22f, 0.065f, 1);
        }
        if (m.waveShown > 0 && m.act != Act.DEAD) {
            ink(0.85f, 0.75f, 1, Math.min(1, m.waveShown));
            text(m.wave == 1 ? "HERE THEY COME" : "WAVE " + m.wave, 0, -0.55f, 0.10f, 0.5f);
        }
        if (m.act == Act.DEAD) {
            float shown = Math.min(1, m.deadTime);
            ink(1, 0.5f, 0.55f, shown);
            text("MONICA HAS FALLEN", 0, 0.30f, 0.11f, 0.5f);
            ink(1, 0.85f, 0.4f, shown);
            text(m.record ? "NEW BEST: " + number(m.score) : "SCORE " + number(m.score), 0, 0.14f, 0.07f, 0.5f);
            if (others.connected && others.place > 0 && m.deadTime > 0.6f) {
                ink(1, 0.85f, 0.4f, shown);
                text(placeText(), 0, -0.13f, 0.045f, 0.5f);
            }
            if (setup >= 0 && !setupDone) {
                ink(0.45f, 1, 0.8f, shown);
                text("YOUR INSTALL IS STILL RUNNING", 0, -0.52f, 0.045f, 0.5f);
                text(percent() + "   " + clock(), 0, -0.63f, 0.065f, 0.5f);
            }
            if (m.deadTime > 1.2f && (int) (now * 2.5f) % 2 == 0) {
                ink(0.9f, 0.95f, 1, 1);
                text("PRESS A TO TRY AGAIN", 0, -0.02f, 0.055f, 0.5f);
            }
        } else if (m.clock < 14) {
            float shown = Math.min(1, 14 - m.clock) * 0.9f;
            ink(0.75f, 0.9f, 1, shown);
            text("A ATTACK   B LOCK ON   RB BLOCK   LB+A MAGIC   Y ITEM", 0, -0.74f, 0.038f, 0.5f);
            text("HOLD A TO CHARGE   STICK BACK + A TO FLIP AWAY", 0, -0.81f, 0.038f, 0.5f);
        }
        if (setupDone && (int) (now * 1.5f) % 3 != 2) {
            ink(1, 0.9f, 0.45f, 1);
            text(setupText, 0, -0.92f, 0.05f, 0.5f);
        } else if (setup >= 0 && !setupDone) {
            ink(0.5f, 0.75f, 0.8f, 0.6f);
            text(percent(), 0.95f, -0.95f, 0.034f, 1);
        }
    }

    private float setupShown = -1; // follows the setup softly: it tells in jumps, and a number that stands looks like a setup that stopped
    public float setupSeconds;
    private int clockSaid = -1;
    private String clockText = "";

    /** Minutes and seconds since it began. */
    private String clock() {
        int n = (int) setupSeconds;
        if (n != clockSaid) {
            clockSaid = n;
            clockText = (n / 60 < 10 ? "0" : "") + n / 60 + ":" + (n % 60 < 10 ? "0" : "") + n % 60;
        }
        return clockText;
    }

    private int placeSaid = -1;
    private String placeText = "";

    private String placeText() {
        if (others.place != placeSaid) {
            placeSaid = others.place;
            placeText = "YOUR BEST IS NUMBER " + placeSaid + " OF ALL PLAYERS";
        }
        return placeText;
    }

    private int percentSaid = -1;
    private String percentText = "";

    private String percent() {
        int n = (int) (setupShown * 10000);
        if (n != percentSaid) {
            percentSaid = n;
            percentText = n >= 10000 ? "100%" : n / 100 + (n % 100 < 10 ? ".0" : ".") + n % 100 + "%";
        }
        return percentText;
    }

    // ---- the screen on the wall: the setup's log and how far it is, or the best score when there is no setup ----

    /** The setup's last lines: line number n is at n modulo LOG. */
    public static final int LOG = 32;
    public final String[] log = new String[LOG];
    public int logged;
    private static final String[] PLACES = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "10"};
    private static final int SHOWN = 11;
    private float typed; // letters of the newest line, as they appear
    private int typing = -1;

    private void screen(DemoRoom room, float now) {
        float w = DemoRoom.SCREEN_WIDE, h = DemoRoom.SCREEN_HIGH, y = DemoRoom.SCREEN_Y;
        for (int i = 0; i < 2; i++) {
            ink(0.35f, 0.95f, 0.85f, i == 0 ? 0.9f : 0.35f);
            float in = i * 1.6f;
            panel(-w + in, -h + in, w - in, -h + in);
            panel(w - in, -h + in, w - in, h - in);
            panel(w - in, h - in, -w + in, h - in);
            panel(-w + in, h - in, -w + in, -h + in);
        }
        if (setup < 0 && !others.top.isEmpty()) {
            ink(1, 0.85f, 0.4f, 0.95f);
            wallText("HIGH SCORES", 0, h - 13, 7, 0.5f, 99);
            for (int i = 0; i < others.top.size(); i++) {
                DemoOthers.Row row = others.top.get(i);
                float line = h - 22 - i * 6.6f;
                boolean me = others.place == i + 1;
                if (row.own) ink(1, 0.82f, 0.3f, 1); else if (me) ink(1, 1, 1, 1); else ink(0.45f, 0.95f, 0.8f, 0.85f);
                wallText(PLACES[i], -w + 13, line, 4.2f, 1, 99);
                wallText(row.name, -w + 18, line, 4.2f, 0, 99);
                wallText(row.said(), w - 8, line, 4.2f, 1, 99);
            }
            return;
        }
        if (setup < 0) {
            ink(1, 0.85f, 0.4f, 0.95f);
            wallText("BEST", 0, 16, 11, 0.5f, 99);
            wallText(number(room.best), 0, -12, 22, 0.5f, 99);
            ink(0.45f, 0.9f, 0.85f, 0.8f);
            wallText("CAN YOU BEAT IT?", 0, -32, 6, 0.5f, 99);
            return;
        }
        ink(0.55f, 1, 0.9f, 1);
        wallText(setupDone ? "READY" : "SETTING UP", -w + 7, h - 14, 7, 0, 99);
        wallText(percent(), w - 7, h - 14, 7, 1, 99);
        // The bar, in blocks.
        float left = -w + 7, right = w - 7, top = h - 19, low = h - 26;
        ink(0.35f, 0.75f, 0.75f, 0.8f);
        panel(left, top, right, top);
        panel(right, top, right, low);
        panel(right, low, left, low);
        panel(left, low, left, top);
        int blocks = 48;
        float full = Math.min(1, setupShown) * blocks, each = (right - left - 2) / blocks;
        for (int i = 0; i < blocks; i++) {
            float bright = Math.min(1, full - i);
            if (bright <= 0) break;
            if (i == (int) full) bright *= 0.6f + 0.4f * DemoRoom.sin(now * 6);
            ink(0.45f, 1, 0.8f, bright);
            float x = left + 1 + i * each;
            for (int k = 0; k < 3; k++) panel(x + each * (0.2f + 0.3f * k), low + 1, x + each * (0.2f + 0.3f * k), top - 1);
        }
        ink(0.55f, 1, 0.9f, 0.7f);
        if (!setupDone) wallText(clock(), 14, h - 13.5f, 5.5f, 0.5f, 99);
        if (typing != logged) {
            typing = logged;
            typed = 0;
        }
        typed += 3;
        for (int i = 0; i < SHOWN && i < logged && i < LOG; i++) {
            String line = log[(logged - 1 - i) % LOG];
            if (line == null) continue;
            boolean step = line.startsWith(">");
            float strong = 1 - i * 0.06f;
            if (step) ink(1, 0.88f, 0.45f, strong); else ink(0.35f, 0.95f, 0.65f, strong * 0.9f);
            wallText(line, -w + 7, -h + 6 + i * 5, 3.1f, 0, i == 0 ? (int) typed : 99);
        }
    }

    private void panel(float x1, float y1, float x2, float y2) {
        float z = DemoRoom.HALF - 1;
        line(x1, y1 + DemoRoom.SCREEN_Y, z, x2, y2 + DemoRoom.SCREEN_Y, z);
    }

    private void wallText(String words, float x, float y, float high, float from, int most) {
        float unit = high / 6;
        int count = Math.min(words.length(), Math.min(most, 52));
        float pen = x - words.length() * 5.6f * unit * from;
        for (int i = 0; i < count; i++) {
            char c = Character.toUpperCase(words.charAt(i));
            String s = c < 128 ? STROKES[c] : null;
            for (int k = 0; s != null && k + 3 < s.length(); k += 4) {
                panel(pen + (s.charAt(k) - '0') * unit, y + (s.charAt(k + 1) - '0') * unit, pen + (s.charAt(k + 2) - '0') * unit, y + (s.charAt(k + 3) - '0') * unit);
            }
            pen += 5.6f * unit;
        }
    }

    private void title(DemoRoom room, float now) {
        if (room.stage != DemoRoom.Stage.TITLE) return;
        float shown = Math.min(1, room.stageTime * 1.5f);
        ink(1, 0.85f, 0.4f, shown);
        text("THE WAITING ROOM", 0.34f, -0.58f, 0.115f, 0.5f);
        ink(0.8f, 0.9f, 1, shown * 0.8f);
        text(setup < 0 ? "HOW LONG CAN MONICA HOLD OUT?" : "KEEP THEM OFF MONICA WHILE YOUR GAME IS MADE", 0.34f, -0.67f, 0.034f, 0.5f);
        switch (room.together) {
            case ASK:
                ink(1, 1, 1, shown);
                text("A  PLAY WITH NEIGHBOURS", 0.34f, -0.79f, 0.055f, 0.5f);
                text("Y  PLAY ALONE", 0.34f, -0.87f, 0.045f, 0.5f);
                ink(0.7f, 0.85f, 0.9f, shown * 0.8f);
                text("NEIGHBOURS SEE YOU, YOUR SCORE AND LATER YOUR GHOST, BY A MADE-UP NAME", 0, -0.96f, 0.028f, 0.5f);
                return;
            case YES:
                ink(0.55f, 1, 0.8f, shown * 0.9f);
                text(others.connected ? "YOU ARE " + others.name : "LOOKING FOR NEIGHBOURS", 0.34f, -0.92f, 0.030f, 0.5f);
                break;
            case NO:
                ink(0.7f, 0.8f, 0.85f, shown * 0.8f);
                text("PLAYING ALONE   Y: PLAY WITH NEIGHBOURS", 0.34f, -0.92f, 0.030f, 0.5f);
                break;
            default:
                break;
        }
        if ((int) (now * 2) % 3 != 2) {
            ink(1, 1, 1, shown);
            text("PRESS A TO START", 0.34f, -0.83f, 0.07f, 0.5f);
        }
    }

    private long said = -1;
    private String saidText = "";
    private long saidBest = -1;
    private String saidBestText = "";

    /** Numbers as text, made anew only when they change. */
    private String number(long n) {
        if (n == said) return saidText;
        if (n == saidBest) return saidBestText;
        String made = Long.toString(n);
        saidBest = said;
        saidBestText = saidText;
        said = n;
        saidText = made;
        return made;
    }

    private void bar(float x, float y, float width, float part, int colour, String name) {
        ink(0.55f, 0.6f, 0.7f, 0.7f);
        box(x, y - 0.014f, x + width, y + 0.014f);
        if (colour == 2) ink(1, 1, 1, 1); else if (colour == 0) ink(0.4f, 1, 0.55f, 1); else if (colour == 1) ink(0.6f, 0.9f, 1, 1); else ink(1, 0.65f, 0.35f, 1);
        float to = x + 0.004f + (width - 0.008f) * Math.max(0, Math.min(1, part));
        for (int i = -1; i <= 1; i++) if (part > 0) put(x + 0.004f, y + i * 0.006f, 1, to, y + i * 0.006f, 1);
        ink(0.7f, 0.75f, 0.85f, 0.9f);
        text(name, x + width + 0.012f, y - 0.012f, 0.026f, 0);
    }

    private void box(float x1, float y1, float x2, float y2) {
        put(x1, y1, 1, x2, y1, 1);
        put(x2, y1, 1, x2, y2, 1);
        put(x2, y2, 1, x1, y2, 1);
        put(x1, y2, 1, x1, y1, 1);
    }

    // Letters of strokes on a grid 4 wide and 6 high: pairs of points, each a digit for x and one for y.
    private static final String[] STROKES = new String[128];

    static {
        String[] all = {
            "A00040426264444400343", "B000606363645453434033442424141303000", "C460606000040", "D000606262644444242202000",
            "E4606060000400333", "F460606000333", "G46060600004040434323", "H000640460343", "I202610301636", "J4641413030101001",
            "K000646030340", "L06000040", "M0006062323464640", "N000606404046", "O0006064646404000", "P0006064646434303",
            "Q00060646464040002240", "R00060646464343031340", "S46060603034343404000", "T20260646", "U060000404046", "V06202046",
            "W0610102323303046", "X00460640", "Y062346232320", "Z064646000040", "000060646464040000046", "1152626201030",
            "206464643430303000040", "30646464040001343", "4060303434640", "546060603034343404000", "646060600004040434303", "706464610",
            "800060646464040000343", "943030306064646404000", ":21222425", ".2021", "-1333", "+13332224", "/0046", "x00440440",
            "!20212326", "?05060646464343232322", "%004606054140", "'2426", "_0040", ">05333301", ",2110", "=12323444", "#103630460242044", "(361414121230", ")163434323210"
        };
        for (String each : all) STROKES[each.charAt(0)] = each.substring(1);
    }

    /** Text of a height, from its left (0), about its middle (0.5) or up to its right (1). x is -1 to 1 across the screen. */
    private void text(String words, float x, float y, float high, float from) {
        float unit = high / 6, wide = unit / aspect, pen = x - words.length() * 5.6f * wide * from;
        for (int i = 0; i < words.length(); i++) {
            char c = words.charAt(i);
            String s = c < 128 ? STROKES[c] : null;
            if (s != null) {
                for (int k = 0; k + 3 < s.length(); k += 4) {
                    put(pen + (s.charAt(k) - '0') * wide, y + (s.charAt(k + 1) - '0') * unit, 1, pen + (s.charAt(k + 2) - '0') * wide, y + (s.charAt(k + 3) - '0') * unit, 1);
                }
            }
            pen += 5.6f * wide;
        }
    }
}
