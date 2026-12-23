package org.themoonpeople.chronicletwo.demo;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * The others, each in a waiting room of their own, players and ghosts, and the high scores: the hub's messages (server/hub/PROTOCOL.md) and what is made of
 * them. No Android and no connection in here. Everything comes from outside, so nothing is believed: a strange message is left out.
 */
public final class DemoOthers {
    static final int ROOM = 6; // the hub's number for this place
    private static final int MAP = 900, VERSION = 1, MOVE = 18, LOOK = 18, TOP = 10;
    private static final float LATE = 0.25f; // seconds behind, so that there are two places to move between
    private static final int COMBO = 20; // the first of the combo's five hits, as a motion

    /** One of them. */
    static final class Other {
        final DemoPose pose = new DemoPose();
        boolean here, ghost, own;
        String name = "";
        int flair;
        float shown; // fades in
        long score;
        float hp;
        // Their enemies, gliding between the places heard; and a flash where one was beaten.
        final DemoRoom.Enemy[] enemies = new DemoRoom.Enemy[DemoRoom.ENEMIES];
        private final float[] toX = new float[DemoRoom.ENEMIES], toZ = new float[DemoRoom.ENEMIES], toYaw = new float[DemoRoom.ENEMIES];
        final float[] popX = new float[POPS], popZ = new float[POPS], pop = new float[POPS];
        private int nextPop;

        Other() {
            for (int i = 0; i < enemies.length; i++) enemies[i] = new DemoRoom.Enemy();
        }

        private long saidScore = -1;
        private String said = "";

        String said() {
            if (score != saidScore) {
                saidScore = score;
                said = Long.toString(score);
            }
            return said;
        }

        private void fight(ByteBuffer in) {
            long points = in.getInt() & 0xffffffffL;
            boolean more = points > score;
            score = points;
            hp = in.get() & 0xff;
            int count = in.get() & 0xff, seen = 0;
            for (int i = 0; i < count; i++) {
                int what = in.get() & 0xff, n = what >> 3 & 15;
                float x = in.get() * 2, z = in.get() * 2, yaw = (in.get() & 0xff) * (float) Math.PI / 128;
                DemoRoom.Enemy e = enemies[n];
                seen |= 1 << n;
                if (!e.alive) {
                    e.alive = true;
                    e.x = x;
                    e.z = z;
                    e.yaw = yaw;
                    e.mood = null;
                }
                toX[n] = x;
                toZ[n] = z;
                toYaw[n] = yaw;
                DemoRoom.Mood mood = MOODS[what & 7];
                if (mood != e.mood) {
                    e.mood = mood;
                    e.time = 0;
                    if (mood == DemoRoom.Mood.HURT) e.flash = 1;
                }
            }
            for (int n = 0; n < enemies.length; n++) {
                if (!enemies[n].alive || (seen >> n & 1) != 0) continue;
                enemies[n].alive = false;
                if (!more) continue;
                popX[nextPop] = enemies[n].x;
                popZ[nextPop] = enemies[n].z;
                pop[nextPop] = 1;
                nextPop = (nextPop + 1) % POPS;
            }
        }

        private void stepFight(float now, float by) {
            for (int n = 0; n < enemies.length; n++) {
                DemoRoom.Enemy e = enemies[n];
                if (!e.alive) continue;
                e.x += (toX[n] - e.x) * 0.16f;
                e.z += (toZ[n] - e.z) * 0.16f;
                e.yaw = DemoRoom.turn(e.yaw, toYaw[n], 0.16f);
                e.y = 10 + 2 * DemoRoom.sin(now * 3 + n);
                e.spin += by * (e.mood == DemoRoom.Mood.WIND ? 14 : 4);
                e.time += by;
                e.flash = Math.max(0, e.flash - by * 5);
            }
            for (int i = 0; i < POPS; i++) pop[i] = Math.max(0, pop[i] - by * 1.6f);
        }

        private final float[] at = new float[KEPT], x = new float[KEPT], y = new float[KEPT], z = new float[KEPT], yaw = new float[KEPT];
        private final int[] motion = new int[KEPT];
        private int count; // heard so far; the last KEPT are there
        private int did = -1;

        private void heard(float now, float x, float y, float z, float yaw, int motion) {
            // After a stand the way to the next place starts where the last message would have been.
            if (count > 0 && now - at[(count - 1) % KEPT] > 0.25f) keep(now - 0.1f, last(this.x), last(this.y), last(this.z), last(this.yaw), this.motion[(count - 1) % KEPT]);
            keep(now, x, y, z, yaw, motion);
        }

        private float last(float[] of) {
            return of[(count - 1) % KEPT];
        }

        private void keep(float now, float x, float y, float z, float yaw, int motion) {
            int i = count++ % KEPT;
            at[i] = now;
            this.x[i] = x;
            this.y[i] = y;
            this.z[i] = z;
            this.yaw[i] = yaw;
            this.motion[i] = motion;
        }

        private void step(float now, float by) {
            if (count == 0) return;
            stepFight(now, by);
            shown = Math.min(1, shown + by * 2);
            float when = now - LATE;
            int to = count - 1;
            while (to > 0 && to > count - KEPT + 1 && at[(to - 1) % KEPT] >= when) to--;
            int from = Math.max(to - 1, Math.max(0, count - KEPT));
            int a = from % KEPT, b = to % KEPT;
            float t = at[b] > at[a] ? Math.max(0, Math.min(1, (when - at[a]) / (at[b] - at[a]))) : 1;
            float nx = x[a] + (x[b] - x[a]) * t, nz = z[a] + (z[b] - z[a]) * t, dx = nx - pose.x, dz = nz - pose.z;
            float moved = DemoRoom.length(dx, dz);
            if (moved < 40) {
                pose.speed += (moved / by - pose.speed) * 0.25f;
                pose.stride += moved;
                if (moved > 0.05f) pose.moveYaw = DemoRoom.angle(dx, dz);
            }
            pose.x = nx;
            pose.z = nz;
            pose.y = y[a] + (y[b] - y[a]) * t;
            pose.yaw = DemoRoom.turn(yaw[a], yaw[b], t);
            int doing = motion[t >= 0.5f ? b : a], act = doing & 0xff;
            if (doing != did) {
                did = doing;
                pose.time = 0;
                pose.act = act >= COMBO ? DemoRoom.Act.COMBO : DemoRoom.ACTS[Math.min(act, DemoRoom.ACTS.length - 1)];
                pose.combo = act >= COMBO ? Math.min(4, act - COMBO) : 0;
            }
            pose.time += by;
            pose.part = Math.min(1, pose.time / DemoRoom.length(pose.act, pose.combo));
            if (pose.act != DemoRoom.Act.MOVE && pose.act != DemoRoom.Act.CHARGE && pose.act != DemoRoom.Act.AIM) pose.speed = 0;
        }
    }

    private static final int KEPT = 12, POPS = 6;
    private static final DemoRoom.Mood[] MOODS = DemoRoom.Mood.values(); // their numbers go to the others: add none, there are eight

    /** One line of the high scores. */
    static final class Row {
        String name = "";
        boolean own;
        int flair;
        long score;
        private String said;

        String said() {
            if (said == null) said = Long.toString(score);
            return said;
        }
    }

    final Other[] others = new Other[8];
    boolean connected;
    int group, players;
    String name = "";
    private byte[] numbers = new byte[0]; // the name as the hub's two numbers
    boolean named; // by a name of the player's own
    final List<Row> top = new ArrayList<>();
    int place;
    long placed; // the player's best, as the hub has it
    byte[] walk; // the number of the recording being made of this player, once
    private int id = -1;
    private float now;
    private int[] groups = new int[0], sizes = new int[0];

    DemoOthers() {
        for (int i = 0; i < others.length; i++) others[i] = new Other();
    }

    void step(float by) {
        now += by;
        for (Other o : others) if (o.here) o.step(now, by);
    }

    byte[] name() {
        return numbers;
    }

    void lost() {
        connected = false;
        players = 0;
        id = -1;
        for (Other o : others) o.here = false;
    }

    void message(byte[] data) {
        ByteBuffer in = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN);
        try {
            switch (in.get()) {
                case 1: { // welcome
                    lost();
                    id = in.get() & 0xff;
                    int first = in.get() & 0xff, second = in.get() & 0xff;
                    name = DemoWords.name(first, second);
                    named = DemoWords.own(first);
                    numbers = new byte[]{(byte) first, (byte) second};
                    in.get();
                    group = in.getShort() & 0xffff;
                    in.getShort();
                    walk = new byte[4];
                    in.get(walk);
                    connected = true;
                    players = 1;
                    break;
                }
                case 2: { // someone comes, or looks different now
                    int who = in.get() & 0xff, first = in.get() & 0xff, second = in.get() & 0xff;
                    boolean ghost = in.get() != 0;
                    if (who >= others.length || who == id) return;
                    in.position(in.position() + LOOK - 1);
                    Other o = others[who];
                    if (!o.here) {
                        o.count = 0;
                        o.did = -1;
                        o.shown = 0;
                        o.pose.trailUsed = 0;
                        o.score = 0;
                        for (DemoRoom.Enemy e : o.enemies) e.alive = false;
                        Arrays.fill(o.pop, 0);
                    }
                    o.here = true;
                    o.ghost = ghost;
                    o.name = DemoWords.name(first, second);
                    o.own = DemoWords.own(first);
                    o.flair = in.get() & 0xff;
                    count();
                    break;
                }
                case 3: { // goes
                    int who = in.get() & 0xff;
                    if (who < others.length) others[who].here = false;
                    count();
                    break;
                }
                case 9: { // where one is, and their fight
                    int who = in.get() & 0xff;
                    in.getShort();
                    float x = in.getFloat(), y = in.getFloat(), z = in.getFloat();
                    float yaw = (in.getShort() & 0xffff) * 2 * (float) Math.PI / 65536;
                    int motion = in.get() & 0xff | (in.get() & 0xff) << 8;
                    float most = DemoRoom.HALF;
                    if (who >= others.length || !others[who].here || !(Math.abs(x) <= most && Math.abs(z) <= most && y >= 0 && y < 60)) return;
                    others[who].heard(now, x, y, z, DemoRoom.wrap(yaw), motion);
                    others[who].fight(in);
                    break;
                }
                case 7: { // the groups
                    int count = in.get() & 0xff;
                    int[] numbers = new int[count], sizes = new int[count];
                    for (int i = 0; i < count; i++) {
                        numbers[i] = in.get() & 0xff;
                        sizes[i] = in.get() & 0xff;
                    }
                    groups = numbers;
                    this.sizes = sizes;
                    break;
                }
                case 8: { // the scores
                    int count = Math.min(TOP, in.get() & 0xff);
                    top.clear();
                    for (int i = 0; i < count; i++) {
                        Row row = new Row();
                        int first = in.get() & 0xff, second = in.get() & 0xff;
                        row.name = DemoWords.name(first, second);
                        row.own = DemoWords.own(first);
                        row.flair = in.get() & 0xff;
                        row.score = in.getInt() & 0xffffffffL;
                        top.add(row);
                    }
                    place = in.getShort() & 0xffff;
                    placed = in.getInt() & 0xffffffffL;
                    break;
                }
                default:
                    break;
            }
        } catch (java.nio.BufferUnderflowException | IllegalArgumentException e) {
            // not a message of the hub's: left out
        }
    }

    private void count() {
        players = 1;
        for (Other o : others) if (o.here && !o.ghost) players++;
        neighbours();
    }

    /** Who is in the rooms next door; null for an empty one. */
    Other west, east;

    /** The players in the order of their numbers stand in a ring, so that two who are next to each other both see so. Ghosts have what is left. */
    private void neighbours() {
        west = east = null;
        int up = -1, down = -1, least = -1, most = -1;
        for (int i = 0; i < others.length; i++) {
            if (!others[i].here || others[i].ghost) continue;
            if (least < 0) least = i;
            most = i;
            if (i < id) down = i;
            if (i > id && up < 0) up = i;
        }
        int right = up >= 0 ? up : least, left = down >= 0 ? down : most;
        if (right >= 0 && right == left) { // only one: on the one side for this player and on the other for them
            if (right > id) left = -1; else right = -1;
        }
        if (right >= 0) east = others[right];
        if (left >= 0) west = others[left];
        for (Other o : others) {
            if (!o.here || !o.ghost) continue;
            if (east == null) east = o; else if (west == null) west = o;
        }
    }

    /** The next group with room for a friend, or 0 for a new one; -1 when there is nowhere else to go. */
    int nextGroup() {
        int least = -1, next = -1;
        for (int i = 0; i < groups.length; i++) {
            if (groups[i] == group || sizes[i] >= others.length) continue;
            if (least < 0 || groups[i] < least) least = groups[i];
            if (groups[i] > group && (next < 0 || groups[i] < next)) next = groups[i];
        }
        return next >= 0 ? next : players > 1 ? 0 : least;
    }

    // ---- what the player's side says ----

    /** Monica in her usual clothes, with the player's mark, for a name of their own its key, and the made-up name they had here before. */
    static byte[] hello(int flair, byte[] key, byte[] name) {
        byte[] out = new byte[3 + LOOK + key.length + name.length];
        out[0] = 1;
        out[1] = VERSION;
        out[2] = ROOM;
        out[3] = 1;
        out[3 + LOOK - 1] = (byte) flair;
        System.arraycopy(key, 0, out, 3 + LOOK, key.length);
        System.arraycopy(name, 0, out, 3 + LOOK + key.length, name.length);
        return out;
    }

    /** Where she is, what she does, and her fight. */
    static byte[] scene(DemoRoom room) {
        int act = room.act == DemoRoom.Act.COMBO ? COMBO + room.combo : room.act.ordinal(), count = 0;
        for (DemoRoom.Enemy e : room.enemies) if (e.alive) count++;
        ByteBuffer out = ByteBuffer.allocate(1 + MOVE + 6 + 4 * count).order(ByteOrder.LITTLE_ENDIAN).put((byte) 9).putShort((short) MAP)
                .putFloat(room.x).putFloat(room.y).putFloat(room.z).putShort((short) Math.round(room.yaw * 65536 / (2 * Math.PI)))
                .put((byte) act).put((byte) room.begun).putInt((int) Math.min(room.score, Integer.MAX_VALUE)).put((byte) room.hp).put((byte) count);
        for (int i = 0; i < room.enemies.length; i++) {
            DemoRoom.Enemy e = room.enemies[i];
            if (!e.alive) continue;
            out.put((byte) (i << 3 | e.mood.ordinal())).put((byte) Math.round(e.x / 2)).put((byte) Math.round(e.z / 2)).put((byte) Math.round(e.yaw * 128 / Math.PI));
        }
        return out.array();
    }

    static byte[] score(byte[] device, long points) {
        return ByteBuffer.allocate(13).order(ByteOrder.LITTLE_ENDIAN).put((byte) 8).put(Arrays.copyOf(device, 8)).putInt((int) Math.min(points, Integer.MAX_VALUE)).array();
    }

    static byte[] go(int group) {
        return new byte[]{7, (byte) group};
    }

    static byte[] askGroups() {
        return new byte[]{6};
    }

    /** The numbers of this device's own recordings, so that nobody meets their own ghost. */
    static byte[] mine(byte[] numbers) {
        byte[] out = new byte[1 + numbers.length];
        out[0] = 5;
        System.arraycopy(numbers, 0, out, 1, numbers.length);
        return out;
    }
}
