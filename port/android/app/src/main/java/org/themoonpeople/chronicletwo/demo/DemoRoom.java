package org.themoonpeople.chronicletwo.demo;

import java.util.Random;

/**
 * The install demo's rules (docs/INSTALL_DEMO.md): Monica in one room, and one kind of enemy that keeps coming. No Android and no
 * drawing in here, so it also runs on a PC (tools/demo).
 *
 * How Monica moves and fights is the game's: speeds from CActionChara::HumanBattleMoveIF (ps2/src/actionchara.cpp), the combo's lunges,
 * hits and windows from port/src/luau/dungeon/act_script/monica_early.luau and lib/action, the lengths of her motions from
 * port/gameplay/character_clips.json. The enemies, the room and the scoring are the demo's own. Lengths are the game's units
 * (she is about 18 tall), times are seconds.
 */
public final class DemoRoom {
    // ---- the player's buttons, as the game names them ----

    /** One tick's input. Sticks are -1 to 1, right and up positive. The pressed ones are true for one tick. */
    public static final class Input {
        public float moveX, moveY, lookX, lookY;
        public boolean attack, attackHeld, lock, guardHeld, aimHeld, item, nextItem, behind;

        void clearPresses() {
            attack = lock = item = nextItem = behind = false;
        }
    }

    public enum Act { MOVE, COMBO, LUNGE, CHARGE, SLAM, GUARD, RECOIL, AIM, CAST, DODGE, HURT, DOWN, RISE, DEAD }

    static final Act[] ACTS = Act.values(); // their numbers go to the others: add at the end

    public static final float HALF = 230; // from the middle to a wall
    static final float STEP = 1f / 60;
    private static final float FRAME = 1f / 30; // the game's frame: motions and scripts count in these

    /** One hit of the combo: when the lunges and the blade act, as parts of the motion, and when the next hit may follow. */
    private static final class Hit {
        final float length, from, to, damage, windowFrom, windowTo;
        final float[] lunges; // from, to, speed

        Hit(int frames, float from, float to, float damage, float windowFrom, float windowTo, float... lunges) {
            this.length = frames * FRAME;
            this.from = from;
            this.to = to;
            this.damage = damage;
            this.windowFrom = windowFrom;
            this.windowTo = windowTo;
            this.lunges = lunges;
        }
    }

    private static final Hit[] COMBO = {
        new Hit(16, 0.360f, 0.478f, 1.00f, 0.500f, 0.562f, 0.309f, 0.394f, 4.75f, 0.647f, 1, 0.92f),
        new Hit(17, 0.265f, 0.371f, 1.10f, 0.476f, 0.529f, 0.238f, 0.418f, 2.56f),
        new Hit(15, 0.270f, 0.450f, 1.10f, 0.510f, 0.570f, 0.270f, 0.330f, 3.89f, 0.540f, 1, -0.919f),
        new Hit(17, 0.397f, 0.503f, 1.15f, 0.580f, 0.609f, 0.291f, 0.423f, 2.25f, 0.609f, 1, 0.57f),
        new Hit(24, 0.337f, 0.544f, 1.20f, 2, 2, 0.225f, 0.637f, 1.80f, 0.750f, 1, 0.825f),
    };
    private static final Hit LUNGE = new Hit(20, 0.35f, 0.46f, 1.2f, 2, 2, 0.137f, 0.495f, 6.0f);
    private static final Hit SLAM = new Hit(27, 0.62f, 0.72f, 2.5f, 2, 2, 0.12f, 0.626f, 0.6f);
    private static final float CAST = 8 * FRAME;
    private static final float DODGE = 18 * FRAME, DODGE_REST = 6 * FRAME;

    private static final float POWER = 10;
    public static final int MAX_HP = 48, MAX_SWORD = 80, MAX_ARMLET = 40;

    /** What was heard since the last look: bits, by these numbers. Whoever plays the sounds sets it back to 0. */
    public static final int SWING = 0, CUT = 1, KILL = 2, HURT = 3, BLOCK = 4, ITEM = 5, SHOT = 6, BOOM = 7, LOCK = 8, WAVE = 9, FALL = 10, SOUNDS = 11;
    public int heard;

    // ---- the player ----

    public float x, z, y, yaw;
    public float speed;               // how fast she goes now, for her legs
    public float moveYaw;             // which way, seen from the world
    public Act act = Act.MOVE;
    int begun; // how often she began something, for the others
    public int combo;                 // 0 to 4
    public float time;                // in this act
    public float part;                // of its motion, 0 to 1
    public float hp, sword, armlet;
    public float unhurt;              // cannot be hurt for this long
    public float held;                // the attack button, for the charge
    public float stride;
    public int target = -1;
    public boolean locked;
    private boolean queued;
    private boolean struck;
    private float accel, oldDirection, blowX, blowZ, blow, guardTime;

    // ---- the camera: a point it looks at and where from ----

    public float camYaw, camPitch = 0.30f, camDistance = 125, camX, camY, camZ;
    public float lookX, lookY, lookZ;

    // ---- before the fight: the setup's screen, which turns out to hang on the room's wall, then Monica and the start screen ----

    public enum Stage { SCREEN, PULL, TITLE, PLAY }

    public Stage stage = Stage.TITLE;
    public float stageTime;
    /** Whether to play with others: asked on the start screen until it is answered, changed there with Y afterwards. */
    public enum Together { NEVER, ASK, YES, NO }

    public Together together = Together.NEVER; // NEVER: there is nobody to connect to
    /** The screen on the north wall, 16 by 9: from its middle to its sides, and its middle's height. */
    public static final float SCREEN_WIDE = 80, SCREEN_HIGH = 45, SCREEN_Y = 48;
    private static final float SCREEN_LEAST = 7, PULL_TIME = 5.5f, BLEND_TIME = 1.4f;
    private static final float TITLE_YAW = 2.25f;
    private static final float[] AT_SCREEN = {0, SCREEN_Y, HALF - 122, 0, SCREEN_Y, HALF}; // where from, and at what
    private static final float[] AT_TITLE = {30, 11, -45, 14.5f, 14, 2.5f};
    private float blend; // from the start screen's view into the fight's

    /** As the setup begins: its screen first. Without a setup the start screen is there at once. */
    public void open(boolean setup) {
        restart();
        yaw = TITLE_YAW;
        unhurt = 0; // she blinks while it lasts
        stage = setup ? Stage.SCREEN : Stage.TITLE;
        stageTime = 0;
        look(setup ? 0 : 1);
    }

    private void look(float t) {
        t = t * t * t * (t * (t * 6 - 15) + 10); // starts and ends at rest
        camX = AT_SCREEN[0] + (AT_TITLE[0] - AT_SCREEN[0]) * t;
        camY = AT_SCREEN[1] + (AT_TITLE[1] - AT_SCREEN[1]) * t;
        camZ = AT_SCREEN[2] + (AT_TITLE[2] - AT_SCREEN[2]) * t;
        lookX = AT_SCREEN[3] + (AT_TITLE[3] - AT_SCREEN[3]) * t;
        lookY = AT_SCREEN[4] + (AT_TITLE[4] - AT_SCREEN[4]) * t;
        lookZ = AT_SCREEN[5] + (AT_TITLE[5] - AT_SCREEN[5]) * t;
    }

    private void before(Input in) {
        stageTime += STEP;
        switch (stage) {
            case SCREEN:
                look(0);
                if (stageTime > SCREEN_LEAST || (in.attack && stageTime > 1)) next(Stage.PULL);
                break;
            case PULL:
                look(Math.min(1, stageTime / PULL_TIME));
                if (stageTime > PULL_TIME || (in.attack && stageTime > 0.5f)) next(Stage.TITLE);
                break;
            default:
                look(1);
                camX += 1.6f * sin(stageTime * 0.5f); // never quite still
                if (in.item && stageTime > 0.3f) {
                    boolean asked = together == Together.ASK;
                    if (together == Together.YES || asked) together = Together.NO; else if (together == Together.NO) together = Together.YES;
                    hear(LOCK);
                    in.attack |= asked; // that was the answer: on to the room
                }
                if (in.attack && stageTime > 0.3f) {
                    if (together == Together.ASK) together = Together.YES;
                    restart();
                    yaw = TITLE_YAW;
                    next(Stage.PLAY);
                    blend = 1;
                    hear(WAVE);
                }
                break;
        }
        queued = false;
        in.clearPresses();
    }

    private void next(Stage stage) {
        this.stage = stage;
        stageTime = 0;
    }

    // ---- the others ----

    public static final int ENEMIES = 16, SHOTS = 8, SPARKS = 420, NOTES = 12, DROPS = 6;

    public enum Mood { IN, COME, CIRCLE, WIND, LEAP, REST, STUN, HURT }

    public static final class Enemy {
        public boolean alive;
        public Mood mood;
        public float x, y, z, yaw, hp, time, spin, flash, pushX, pushZ;
        float speed, side;
        int seen; // the swing that hit it last
    }

    public static final class Shot {
        public boolean alive;
        public float x, y, z, dx, dz, time;
        int target;
    }

    /** A loose line, flying and fading. */
    public static final class Spark {
        public float x, y, z, vx, vy, vz, ax, ay, az, life, most, r, g, b;
    }

    /** A word that rises from a place in the room. */
    public static final class Note {
        public float x, y, z, life;
        public String text = "";
    }

    public static final class Drop {
        public boolean alive;
        public int kind;
        public float x, z, time;
    }

    public final Enemy[] enemies = new Enemy[ENEMIES];
    public final Shot[] shots = new Shot[SHOTS];
    public final Spark[] sparks = new Spark[SPARKS];
    public final Note[] notes = new Note[NOTES];
    public final Drop[] drops = new Drop[DROPS];
    /** The doorways they come through: beside the screen on the north wall, and in the south one. The other two walls are the neighbours' windows. */
    static final float[] GATE_X = {-155, 155, -155, 0, 155}, GATE_Z = {HALF, HALF, -HALF, -HALF, -HALF};
    public final float[] gates = new float[GATE_X.length]; // how bright each is

    // ---- the score and the pace ----

    public static final int BREAD = 0, POWDER = 1;
    public final int[] items = new int[2];
    public int item;
    public long score;
    public long best;
    public boolean record;
    public int times = 1; // what a kill counts for; grows until she is hurt
    public int kills, wave = 1;
    public float clock, shake, waveShown, deadTime;
    private int streak, swing, sinceDrop;
    private float spawn;
    private final Random random;
    private int nextSpark, nextNote;

    public DemoRoom(long seed) {
        random = new Random(seed);
        for (int i = 0; i < ENEMIES; i++) enemies[i] = new Enemy();
        for (int i = 0; i < SHOTS; i++) shots[i] = new Shot();
        for (int i = 0; i < SPARKS; i++) sparks[i] = new Spark();
        for (int i = 0; i < NOTES; i++) notes[i] = new Note();
        for (int i = 0; i < DROPS; i++) drops[i] = new Drop();
        restart();
    }

    public void restart() {
        x = z = y = yaw = speed = 0;
        hp = MAX_HP;
        sword = MAX_SWORD;
        armlet = MAX_ARMLET;
        items[BREAD] = 2;
        items[POWDER] = 1;
        score = 0;
        record = false;
        times = 1;
        kills = streak = sinceDrop = 0;
        wave = 1;
        clock = 0;
        waveShown = 2.5f;
        deadTime = 0;
        spawn = 1.2f;
        unhurt = 1;
        locked = false;
        target = -1;
        camYaw = 0;
        for (Enemy e : enemies) e.alive = false;
        for (Shot s : shots) s.alive = false;
        for (Drop d : drops) d.alive = false;
        begin(Act.MOVE);
    }

    // ---- one tick ----

    public void tick(Input in) {
        if (stage != Stage.PLAY) {
            before(in);
            return;
        }
        clock += act == Act.DEAD ? 0 : STEP;
        unhurt = Math.max(0, unhurt - STEP);
        shake = Math.max(0, shake - STEP * 3);
        waveShown = Math.max(0, waveShown - STEP);
        held = in.attackHeld ? held + STEP : 0;
        if (in.attack) queued = true;
        if (act != Act.DEAD) {
            pace();
            choose(in);
            useItem(in);
        }
        play(in);
        camera(in);
        for (int i = 0; i < ENEMIES; i++) if (enemies[i].alive) enemy(i);
        apart();
        shots();
        drops();
        for (Spark s : sparks) {
            if (s.life <= 0) continue;
            s.life -= STEP;
            s.x += s.vx * STEP;
            s.y += s.vy * STEP;
            s.z += s.vz * STEP;
            s.vy -= 130 * STEP;
            if (s.y < 0) {
                s.y = 0;
                s.vy *= -0.4f;
            }
        }
        for (Note n : notes) {
            n.life -= STEP;
            n.y += 14 * STEP;
        }
        for (int i = 0; i < gates.length; i++) gates[i] = Math.max(0, gates[i] - STEP * 1.2f);
        in.clearPresses();
    }

    /** More of them, more often and tougher, as the clock goes on. */
    private void pace() {
        int now = 1 + (int) (clock / 30);
        if (now > wave) {
            wave = now;
            waveShown = 2.5f;
            hear(WAVE);
        }
        int alive = 0;
        for (Enemy e : enemies) if (e.alive) alive++;
        spawn -= STEP;
        if (spawn > 0 || alive >= Math.min(ENEMIES, 3 + (int) (clock / 14))) return;
        spawn = Math.max(0.45f, 2.0f - clock * 0.011f);
        for (Enemy e : enemies) {
            if (e.alive) continue;
            int gate = random.nextInt(gates.length);
            float along = (random.nextFloat() - 0.5f) * 40;
            e.alive = true;
            e.mood = Mood.IN;
            e.time = 0;
            e.x = GATE_X[gate] + along * 0.5f;
            e.z = GATE_Z[gate];
            e.y = 9;
            e.yaw = angle(-e.x, -e.z);
            e.hp = 26 + clock * 0.12f;
            e.speed = Math.min(105, 55 + clock * 0.25f) * (0.85f + 0.3f * random.nextFloat());
            e.side = random.nextBoolean() ? 1 : -1;
            e.flash = e.pushX = e.pushZ = 0;
            e.seen = -1;
            gates[gate] = 1;
            return;
        }
    }

    // ---- Monica ----

    private void begin(Act next) {
        act = next;
        begun++;
        time = part = 0;
        struck = false;
        if (next == Act.COMBO || next == Act.LUNGE || next == Act.SLAM) {
            swing++;
            hear(SWING);
        }
        if (next != Act.COMBO) combo = 0;
    }

    /** Seconds that an act's motion takes. */
    static float length(Act act, int combo) {
        switch (act) {
            case COMBO: return COMBO[combo].length;
            case LUNGE: return LUNGE.length;
            case SLAM: return SLAM.length;
            case CAST: return CAST;
            case DODGE: return DODGE;
            case DOWN: return 13 * FRAME;
            case RISE: return 10 * FRAME;
            default: return 9 * FRAME;
        }
    }

    private void hear(int sound) {
        heard |= 1 << sound;
    }

    private void play(Input in) {
        time += STEP;
        y = 0;
        switch (act) {
            case MOVE:
                walk(in, 1);
                if (in.guardHeld) {
                    begin(Act.GUARD);
                    guardTime = 0;
                } else if (in.aimHeld) {
                    begin(Act.AIM);
                    queued = false;
                } else if (queued) {
                    attack(in);
                }
                break;
            case COMBO:
                if (combo == 0 && held > 11 * FRAME) {
                    begin(Act.CHARGE);
                    break;
                }
                if (in.guardHeld) {
                    begin(Act.GUARD);
                    guardTime = 0;
                    break;
                }
                if (in.aimHeld) {
                    begin(Act.AIM);
                    queued = false;
                    break;
                }
                if (in.attack && stickBack(in)) {
                    begin(Act.DODGE);
                    break;
                }
                Hit hit = COMBO[combo];
                strike(hit, 30, 1.35f);
                if (part >= hit.windowFrom && part <= hit.windowTo && queued) {
                    int next = combo + 1;
                    begin(Act.COMBO);
                    combo = next;
                    queued = false;
                    face(60, 0.9f);
                } else if (part >= 1) {
                    begin(Act.MOVE);
                }
                break;
            case LUNGE:
                strike(LUNGE, 34, 0.9f);
                y = arc(0.137f, 0.495f, 7);
                if (part >= 1) begin(Act.MOVE);
                break;
            case CHARGE:
                walk(in, 0.35f);
                if (!in.attackHeld) {
                    if (time > 20 * FRAME) {
                        begin(Act.SLAM);
                        unhurt = Math.max(unhurt, 30 * FRAME);
                    } else {
                        begin(Act.MOVE);
                    }
                    queued = false;
                }
                break;
            case SLAM:
                y = arc(0.12f, 0.626f, 26);
                boolean before = struck;
                strike(SLAM, 62, (float) Math.PI);
                if (struck && !before) {
                    shake = 1;
                    hear(BOOM);
                    for (int i = 0; i < 40; i++) {
                        float a = i * (float) Math.PI / 20;
                        spark(x + sin(a) * 12, 1, z + cos(a) * 12, sin(a) * 150, 20, cos(a) * 150, 7, 0.45f, 0.5f, 0.95f, 1);
                    }
                }
                if (part >= 1) begin(Act.MOVE);
                break;
            case GUARD:
                guardTime += STEP;
                speed = 0;
                if (!in.guardHeld && time > 2 * FRAME) begin(Act.MOVE);
                queued = false;
                break;
            case RECOIL:
                slide();
                if (time > 0.22f) begin(in.guardHeld ? Act.GUARD : Act.MOVE);
                break;
            case AIM:
                walk(in, 0.25f);
                face(400, 0.35f);
                if (!in.aimHeld) {
                    begin(Act.MOVE);
                } else if (queued) {
                    begin(Act.CAST);
                    queued = false;
                }
                break;
            case CAST:
                part = Math.min(1, time / CAST);
                face(400, 0.35f);
                if (part >= 0.25f && !struck) {
                    struck = true;
                    fire();
                }
                if (part >= 1) begin(Act.AIM);
                break;
            case DODGE:
                part = Math.min(1, time / DODGE);
                if (time <= STEP * 1.5f) unhurt = Math.max(unhurt, 20 * FRAME);
                if (part > 0.18f && part < 0.8f) go(yaw + (float) Math.PI, 3.0f * 60);
                y = arc(0.1f, 0.85f, 9);
                if (time >= DODGE + DODGE_REST) begin(Act.MOVE);
                queued = false;
                break;
            case HURT:
                slide();
                if (time > 8 * FRAME) begin(Act.MOVE);
                queued = false;
                break;
            case DOWN:
                part = Math.min(1, time / (13 * FRAME));
                slide();
                y = arc(0, 1, 8);
                if (time > 23 * FRAME) begin(Act.RISE);
                queued = false;
                break;
            case RISE:
                part = Math.min(1, time / (10 * FRAME));
                if (time > 12 * FRAME) begin(Act.MOVE);
                queued = false;
                break;
            case DEAD:
                part = Math.min(1, time / (9 * FRAME));
                deadTime += STEP;
                if (deadTime > 1.2f && in.attack) restart();
                queued = false;
                break;
        }
        x = Math.max(8 - HALF, Math.min(HALF - 8, x));
        z = Math.max(8 - HALF, Math.min(HALF - 8, z));
    }

    /** HumanBattleMoveIF: 3 a tick, 1.8 locked on, up to speed in three frames, and a sharp turn costs speed. */
    private void walk(Input in, float times) {
        float stick = Math.min(1, length(in.moveX, in.moveY));
        if (stick < 0.15f) {
            accel = 0;
            speed = 0;
            if (locked && target >= 0) yaw = turn(yaw, angle(enemies[target].x - x, enemies[target].z - z), 0.11f);
            return;
        }
        float direction = camYaw + (float) Math.atan2(in.moveX, in.moveY);
        float top = locked ? 1.8f : 3.0f;
        accel = Math.min(1, accel + Math.min(0.5f, top / 8) / 2);
        accel = Math.max(0, accel - Math.min(1, 1.5f * Math.abs(wrap(oldDirection - direction)) / (float) Math.PI));
        oldDirection = direction;
        speed = accel * stick * top * 60 * times;
        moveYaw = direction;
        go(direction, speed);
        stride += speed * STEP;
        float facing = locked && target >= 0 ? angle(enemies[target].x - x, enemies[target].z - z) : direction;
        yaw = turn(yaw, facing, 0.11f);
    }

    /** Which attack the button means: the script's loop(). */
    private void attack(Input in) {
        queued = false;
        if (stickBack(in)) {
            begin(Act.DODGE);
            return;
        }
        if (target >= 0) {
            float dx = enemies[target].x - x, dz = enemies[target].z - z, distance = length(dx, dz);
            boolean forward = length(in.moveX, in.moveY) > 0.5f && Math.cos(stickAngle(in) - yaw) > 0.85;
            if (forward && distance > 40 && distance < 100) {
                face(100, 1);
                begin(Act.LUNGE);
                return;
            }
        }
        face(60, 1);
        begin(Act.COMBO);
    }

    private float stickAngle(Input in) {
        return camYaw + (float) Math.atan2(in.moveX, in.moveY);
    }

    private boolean stickBack(Input in) {
        return length(in.moveX, in.moveY) > 0.5f && Math.cos(stickAngle(in) - yaw) < -0.6;
    }

    /** Moves an attack on: its lunges, and its blade while that cuts. */
    private void strike(Hit hit, float reach, float wide) {
        part = Math.min(1, time / hit.length);
        speed = 0;
        for (int i = 0; i < hit.lunges.length; i += 3) {
            if (part >= hit.lunges[i] && part <= hit.lunges[i + 1]) go(yaw, hit.lunges[i + 2] * 60);
        }
        if (part < hit.from || part > hit.to) return;
        struck = true;
        boolean broken = sword <= 0;
        boolean any = false;
        for (Enemy e : enemies) {
            if (!e.alive || e.seen == swing) continue;
            float dx = e.x - x, dz = e.z - z, distance = length(dx, dz);
            if (distance > reach + 6 || (distance > 12 && Math.abs(wrap(angle(dx, dz) - yaw)) > wide)) continue;
            e.seen = swing;
            any = true;
            hear(CUT);
            wound(e, POWER * hit.damage * (broken ? 0.3f : 1), dx, dz, hit == SLAM ? 260 : hit == COMBO[4] ? 190 : 90);
        }
        if (any && !broken) {
            sword = Math.max(0, sword - 1);
            if (sword == 0) note(x, 24, z, "WEAPON BROKEN");
        }
    }

    private void fire() {
        if (armlet <= 0) {
            note(x, 24, z, "NO MAGIC LEFT");
            return;
        }
        armlet--;
        hear(SHOT);
        for (Shot s : shots) {
            if (s.alive) continue;
            s.alive = true;
            s.time = 0;
            s.target = target;
            s.dx = sin(yaw);
            s.dz = cos(yaw);
            s.x = x + s.dx * 9;
            s.z = z + s.dz * 9;
            s.y = 12;
            return;
        }
    }

    private void shots() {
        for (Shot s : shots) {
            if (!s.alive) continue;
            s.time += STEP;
            if (s.target >= 0 && enemies[s.target].alive) {
                float a = turn(angle(s.dx, s.dz), angle(enemies[s.target].x - s.x, enemies[s.target].z - s.z), 0.08f);
                s.dx = sin(a);
                s.dz = cos(a);
            }
            s.x += s.dx * 270 * STEP;
            s.z += s.dz * 270 * STEP;
            if ((int) (s.time * 60) % 2 == 0) spark(s.x, s.y, s.z, rnd(30), rnd(30), rnd(30), 3, 0.3f, 1, 0.55f, 0.35f);
            boolean gone = s.time > 2 || Math.abs(s.x) > HALF || Math.abs(s.z) > HALF;
            for (Enemy e : enemies) {
                if (gone || !e.alive || length(e.x - s.x, e.z - s.z) > 12) continue;
                wound(e, POWER * 0.9f, s.dx, s.dz, 70);
                gone = true;
            }
            if (gone) {
                s.alive = false;
                burst(s.x, s.y, s.z, 10, 70, 1, 0.55f, 0.35f);
            }
        }
    }

    private void hurt(Enemy by, float damage) {
        if (unhurt > 0 || act == Act.DEAD || act == Act.DOWN) return;
        float dx = x - by.x, dz = z - by.z;
        boolean front = Math.abs(wrap(angle(-dx, -dz) - yaw)) < 1.3f;
        if (front && (act == Act.GUARD || act == Act.RECOIL)) {
            boolean well = act == Act.GUARD && guardTime < 0.2f;
            by.mood = Mood.STUN;
            by.time = well ? -1.2f : 0; // STUN ends a second after 0
            push(by, -dx, -dz, 120);
            hear(BLOCK);
            score += well ? 50 : 10;
            note(x, 24, z, well ? "PERFECT BLOCK" : "BLOCK");
            burst((x + by.x) / 2, 12, (z + by.z) / 2, 14, 90, 1, 0.95f, 0.6f);
            begin(Act.RECOIL);
            knock(dx, dz, 60);
            return;
        }
        hp = Math.max(0, hp - damage);
        hear(hp <= 0 ? FALL : HURT);
        streak = 0;
        times = 1;
        shake = 0.7f;
        locked = locked && hp > 0;
        burst(x, 12, z, 16, 90, 1, 0.3f, 0.35f);
        yaw = angle(-dx, -dz);
        if (hp <= 0) {
            begin(Act.DEAD);
            deadTime = 0;
            record = score > best;
            best = Math.max(best, score);
        } else if (damage >= 9) {
            begin(Act.DOWN);
            knock(dx, dz, 135);
            unhurt = 1.9f;
        } else {
            begin(Act.HURT);
            knock(dx, dz, 150);
            unhurt = 0.8f;
        }
    }

    private void useItem(Input in) {
        if (in.nextItem) item = 1 - item;
        if (in.item) use(item);
    }

    /** From the button, or a tap on the lower screen. */
    public void use(int kind) {
        if (act == Act.DEAD || items[kind] == 0 || (kind == BREAD ? hp >= MAX_HP : sword >= MAX_SWORD && armlet >= MAX_ARMLET)) return;
        items[kind]--;
        hear(ITEM);
        if (kind == BREAD) {
            hp = Math.min(MAX_HP, hp + 24);
        } else {
            sword = MAX_SWORD;
            armlet = MAX_ARMLET;
        }
        note(x, 24, z, kind == BREAD ? "+24 HP" : "WEAPONS REPAIRED");
        for (int i = 0; i < 24; i++) spark(x + rnd(8), rnd(8) + 8, z + rnd(8), 0, 60, 0, 4, 0.6f, kind == BREAD ? 0.4f : 0.5f, 1, kind == BREAD ? 0.5f : 1);
    }

    /** Lock on as the game does it: the nearest in front, off again when she runs away from it, and the next one otherwise. */
    private void choose(Input in) {
        if (target >= 0 && (!enemies[target].alive || length(enemies[target].x - x, enemies[target].z - z) > 260)) {
            target = -1;
            if (locked) {
                target = nearest(-1);
                locked = target >= 0;
            }
        }
        if (in.lock) {
            if (!locked) {
                target = nearest(-1);
                locked = target >= 0;
                if (locked) hear(LOCK);
            } else if (length(in.moveX, in.moveY) > 0.5f
                    && Math.cos(stickAngle(in) - angle(enemies[target].x - x, enemies[target].z - z)) < -0.2) {
                locked = false;
            } else {
                int other = nearest(target);
                if (other >= 0) target = other; else locked = false;
            }
        }
        if (!locked) target = nearest(-1);
    }

    private int nearest(int but) {
        int found = -1;
        float least = 240;
        for (int i = 0; i < ENEMIES; i++) {
            Enemy e = enemies[i];
            if (!e.alive || i == but) continue;
            float dx = e.x - x, dz = e.z - z;
            float cost = length(dx, dz) * (1.5f - 0.5f * (float) Math.cos(angle(dx, dz) - yaw));
            if (cost < least) {
                least = cost;
                found = i;
            }
        }
        return found;
    }

    private void face(float within, float by) {
        if (target < 0) return;
        float dx = enemies[target].x - x, dz = enemies[target].z - z;
        if (length(dx, dz) < within) yaw = turn(yaw, angle(dx, dz), by);
    }

    private void go(float direction, float fast) {
        x += sin(direction) * fast * STEP;
        z += cos(direction) * fast * STEP;
    }

    private void knock(float dx, float dz, float fast) {
        float d = Math.max(0.01f, length(dx, dz));
        blowX = dx / d;
        blowZ = dz / d;
        blow = fast;
        speed = 0;
    }

    private void slide() {
        x += blowX * blow * STEP;
        z += blowZ * blow * STEP;
        blow *= 0.90f;
    }

    private float arc(float from, float to, float height) {
        return part <= from || part >= to ? 0 : height * sin((part - from) / (to - from) * (float) Math.PI);
    }

    private void camera(Input in) {
        camYaw = wrap(camYaw + in.lookX * 2.6f * STEP);
        camPitch = Math.max(0.08f, Math.min(0.8f, camPitch - in.lookY * 1.6f * STEP));
        // Back to where the windows and the wall can be seen, once she runs and the player leaves it alone.
        if (in.lookY == 0 && speed > 60) camPitch += (0.30f - camPitch) * 0.012f;
        if (in.behind) camYaw = yaw;
        if (locked && target >= 0 && Math.abs(in.lookX) < 0.2f) {
            camYaw = turn(camYaw, angle(enemies[target].x - x, enemies[target].z - z), 0.035f);
        } else if (speed > 60 && Math.abs(in.lookX) < 0.2f && Math.abs(in.moveX) > 0.3f) {
            camYaw = wrap(camYaw + in.moveX * 0.5f * STEP); // drifts round behind her, as a follow camera does
        }
        float dx = sin(camYaw), dz = cos(camYaw), flat = (float) Math.cos(camPitch) * camDistance;
        camX = x - dx * flat;
        camZ = z - dz * flat;
        camY = 12 + sin(camPitch) * camDistance;
        // Inside the walls, coming closer rather than turning.
        float out = Math.max(Math.abs(camX), Math.abs(camZ));
        if (out > HALF - 4) {
            float t = 1;
            if (Math.abs(camX) > HALF - 4) t = Math.min(t, (HALF - 4 - Math.abs(x) * Math.signum(x) * Math.signum(camX)) / Math.abs(camX - x));
            if (Math.abs(camZ) > HALF - 4) t = Math.min(t, (HALF - 4 - Math.abs(z) * Math.signum(z) * Math.signum(camZ)) / Math.abs(camZ - z));
            t = Math.max(0.25f, Math.min(1, t));
            camX = x + (camX - x) * t;
            camZ = z + (camZ - z) * t;
            camY += (1 - t) * 40;
        }
        lookX = x;
        lookY = 13;
        lookZ = z;
        if (blend > 0) {
            blend = Math.max(0, blend - STEP / BLEND_TIME);
            float old = blend * blend * (3 - 2 * blend), now = 1 - old;
            camX = camX * now + AT_TITLE[0] * old;
            camY = camY * now + AT_TITLE[1] * old;
            camZ = camZ * now + AT_TITLE[2] * old;
            lookX = lookX * now + AT_TITLE[3] * old;
            lookY = lookY * now + AT_TITLE[4] * old;
            lookZ = lookZ * now + AT_TITLE[5] * old;
        }
    }

    // ---- the enemies: a floating shard that circles, winds up and leaps ----

    private void enemy(int index) {
        Enemy e = enemies[index];
        e.time += STEP;
        e.flash = Math.max(0, e.flash - STEP * 5);
        e.x += e.pushX * STEP;
        e.z += e.pushZ * STEP;
        e.pushX *= 0.88f;
        e.pushZ *= 0.88f;
        float dx = x - e.x, dz = z - e.z, distance = length(dx, dz), to = angle(dx, dz);
        e.y = 10 + 2 * sin(clock * 3 + index);
        e.spin += STEP * (e.mood == Mood.WIND ? 14 : e.mood == Mood.STUN ? 1 : 4);
        switch (e.mood) {
            case IN:
            case COME:
                e.yaw = turn(e.yaw, to, 0.08f);
                fly(e, e.yaw, e.speed);
                if (e.mood == Mood.IN && e.time > 0.6f) mood(e, Mood.COME);
                if (distance < 62) mood(e, Mood.CIRCLE);
                break;
            case CIRCLE:
                e.yaw = turn(e.yaw, to, 0.10f);
                fly(e, to + e.side * 1.5f, e.speed * 0.55f);
                if (distance < 42) fly(e, to, -e.speed * 0.6f);
                if (distance > 85) mood(e, Mood.COME);
                if (act != Act.DEAD && e.time > 0.5f && attacking() < 1 + Math.min(4, wave) && random.nextFloat() < 0.022f + wave * 0.003f) mood(e, Mood.WIND);
                break;
            case WIND:
                e.yaw = turn(e.yaw, to, 0.12f);
                e.y += 5 * Math.min(1, e.time * 2);
                fly(e, to, -14);
                if (e.time > 0.6f) mood(e, Mood.LEAP);
                break;
            case LEAP:
                fly(e, e.yaw, 215);
                e.y = 10;
                if (distance < 13 && y < 14) {
                    // Every fourth or so hits hard enough to knock her over.
                    hurt(e, 6 + (random.nextInt(4) == 0 ? 4 : 0));
                    if (e.mood == Mood.LEAP) mood(e, Mood.REST);
                } else if (e.time > 0.42f) {
                    mood(e, Mood.REST);
                }
                break;
            case REST:
                if (e.time > 0.8f) mood(e, Mood.COME);
                break;
            case STUN:
                e.y = 6;
                if (e.time > 1) mood(e, Mood.COME);
                break;
            case HURT:
                if (e.time > 0.35f) mood(e, Mood.COME);
                break;
        }
        float edge = HALF - 6;
        if (e.mood != Mood.IN) {
            e.x = Math.max(-edge, Math.min(edge, e.x));
            e.z = Math.max(-edge, Math.min(edge, e.z));
        }
    }

    private int attacking() {
        int count = 0;
        for (Enemy e : enemies) if (e.alive && (e.mood == Mood.WIND || e.mood == Mood.LEAP)) count++;
        return count;
    }

    private static void mood(Enemy e, Mood next) {
        e.mood = next;
        e.time = 0;
    }

    private static void fly(Enemy e, float direction, float fast) {
        e.x += sin(direction) * fast * STEP;
        e.z += cos(direction) * fast * STEP;
    }

    private static void push(Enemy e, float dx, float dz, float fast) {
        float d = Math.max(0.01f, length(dx, dz));
        e.pushX = dx / d * fast;
        e.pushZ = dz / d * fast;
    }

    /** They keep off each other and off her. */
    private void apart() {
        for (int i = 0; i < ENEMIES; i++) {
            Enemy a = enemies[i];
            if (!a.alive) continue;
            for (int j = i + 1; j < ENEMIES; j++) {
                Enemy b = enemies[j];
                if (!b.alive) continue;
                float dx = b.x - a.x, dz = b.z - a.z, d = length(dx, dz);
                if (d >= 18 || d < 0.01f) continue;
                float by = (18 - d) / d * 0.25f;
                a.x -= dx * by;
                a.z -= dz * by;
                b.x += dx * by;
                b.z += dz * by;
            }
            float dx = a.x - x, dz = a.z - z, d = length(dx, dz);
            if (d < 11 && d > 0.01f) {
                a.x = x + dx / d * 11;
                a.z = z + dz / d * 11;
            }
        }
    }

    private void wound(Enemy e, float damage, float dx, float dz, float back) {
        e.hp -= damage;
        e.flash = 1;
        push(e, dx, dz, back);
        burst(e.x, e.y, e.z, 8, 80, 0.8f, 1, 1);
        if (e.hp > 0) {
            if (e.mood != Mood.STUN) mood(e, Mood.HURT);
            return;
        }
        e.alive = false;
        kills++;
        hear(KILL);
        long worth = 100L * times;
        score += worth;
        note(e.x, e.y + 8, e.z, "+" + worth);
        if (++streak % 4 == 0 && times < 8) {
            times++;
            note(x, 28, z, "x" + times);
        }
        for (int i = 0; i < 22; i++) spark(e.x + rnd(5), e.y + rnd(6), e.z + rnd(5), rnd(110) + dx, 30 + rnd(60), rnd(110) + dz, 9, 0.8f, 0.75f, 0.45f, 1);
        if (++sinceDrop >= 7) {
            for (Drop d : drops) {
                if (d.alive) continue;
                sinceDrop = 0;
                d.alive = true;
                d.time = 0;
                d.kind = sword + armlet < (MAX_SWORD + MAX_ARMLET) * 0.4f && items[POWDER] == 0 ? POWDER : kills % 3 == 0 ? POWDER : BREAD;
                d.x = e.x;
                d.z = e.z;
                break;
            }
        }
    }

    private void drops() {
        for (Drop d : drops) {
            if (!d.alive) continue;
            d.time += STEP;
            if (d.time > 15) d.alive = false;
            if (act == Act.DEAD || length(d.x - x, d.z - z) > 14 || d.time < 0.3f) continue;
            d.alive = false;
            items[d.kind] = Math.min(9, items[d.kind] + 1);
            hear(ITEM);
            note(x, 24, z, d.kind == BREAD ? "BREAD" : "REPAIR POWDER");
        }
    }

    // ---- sparks and words ----

    private void burst(float x, float y, float z, int count, float fast, float r, float g, float b) {
        for (int i = 0; i < count; i++) spark(x, y, z, rnd(fast), rnd(fast) + 20, rnd(fast), 4, 0.4f, r, g, b);
    }

    private void spark(float x, float y, float z, float vx, float vy, float vz, float size, float life, float r, float g, float b) {
        Spark s = sparks[nextSpark];
        nextSpark = (nextSpark + 1) % SPARKS;
        s.x = x;
        s.y = y;
        s.z = z;
        s.vx = vx;
        s.vy = vy;
        s.vz = vz;
        float d = Math.max(1, (float) Math.sqrt(vx * vx + vy * vy + vz * vz));
        s.ax = vx / d * size;
        s.ay = vy / d * size;
        s.az = vz / d * size;
        s.life = s.most = life * (0.7f + 0.6f * random.nextFloat());
        s.r = r;
        s.g = g;
        s.b = b;
    }

    private void note(float x, float y, float z, String text) {
        Note n = notes[nextNote];
        nextNote = (nextNote + 1) % NOTES;
        n.x = x;
        n.y = y;
        n.z = z;
        n.text = text;
        n.life = 1;
    }

    private float rnd(float most) {
        return (random.nextFloat() * 2 - 1) * most;
    }

    static float sin(float a) {
        return (float) Math.sin(a);
    }

    static float cos(float a) {
        return (float) Math.cos(a);
    }

    static float length(float a, float b) {
        return (float) Math.sqrt(a * a + b * b);
    }

    /** The way to face to look along x, z. 0 is along z. */
    static float angle(float dx, float dz) {
        return (float) Math.atan2(dx, dz);
    }

    static float wrap(float a) {
        while (a > Math.PI) a -= 2 * (float) Math.PI;
        while (a < -Math.PI) a += 2 * (float) Math.PI;
        return a;
    }

    static float turn(float from, float to, float by) {
        return wrap(from + wrap(to - from) * by);
    }
}
