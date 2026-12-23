import java.awt.AlphaComposite;
import java.awt.BasicStroke;
import java.awt.Color;
import java.awt.Graphics2D;
import java.awt.RenderingHints;
import java.awt.geom.Line2D;
import java.awt.image.BufferedImage;
import java.io.File;
import javax.imageio.ImageIO;
import org.themoonpeople.chronicletwo.demo.DemoLines;
import org.themoonpeople.chronicletwo.demo.DemoRoom;
import org.themoonpeople.chronicletwo.demo.DemoRoom.Act;

/**
 * The install demo without a Thor (docs/INSTALL_DEMO.md): a simple player of its own plays it, to see how long people of some skill
 * last and what it looks like. tools/demo/run.sh play [skill 0-1] | shots OUT_DIR [second...] | scenes OUT_FILE SEED
 */
public final class DemoPreview {
    public static void main(String[] args) throws Exception {
        if (args[0].equals("play")) {
            for (float skill : new float[]{0.1f, 0.4f, 0.7f, 0.95f}) {
                double time = 0, score = 0, wave = 0;
                int runs = 40;
                int most = 0;
                DemoLines lines = new DemoLines();
                for (int run = 0; run < runs; run++) {
                    DemoRoom room = new DemoRoom(run);
                    start(room);
                    Bot bot = new Bot(skill, run);
                    int ticks = 0;
                    while (room.act != Act.DEAD && ticks++ < 60 * 900) {
                        room.tick(bot.think(room));
                        if (ticks % 20 == 0) {
                            lines.build(room, 16f / 9, ticks / 60f);
                            most = Math.max(most, lines.lines);
                        }
                    }
                    time += room.clock;
                    score += room.score;
                    wave += room.wave;
                }
                System.out.printf("skill %.2f: lasts %.0f s, score %.0f, wave %.1f, most lines %d%n", skill, time / runs, score / runs, wave / runs, most);
            }
            return;
        }
        if (args[0].equals("scenes")) { // ten a second of one player's games, each after its length: for a pretend neighbour
            DemoRoom room = new DemoRoom(Long.parseLong(args[2]));
            Bot bot = new Bot(0.8f, Long.parseLong(args[2]));
            start(room);
            try (java.io.DataOutputStream to = new java.io.DataOutputStream(new java.io.FileOutputStream(args[1]))) {
                for (int tick = 0; tick < 60 * 240; tick++) {
                    room.tick(bot.think(room));
                    if (room.act == Act.DEAD && room.deadTime > 2) room.restart();
                    if (tick % 6 != 0) continue;
                    byte[] scene = DemoLines.said(room);
                    to.writeByte(scene.length);
                    to.write(scene);
                }
            }
            return;
        }
        File out = new File(args[1]);
        out.mkdirs();
        DemoRoom room = new DemoRoom(5);
        room.best = 12400;
        room.open(true);
        DemoRoom.Input none = new DemoRoom.Input();
        Bot bot = new Bot(0.8f, 1);
        DemoLines lines = new DemoLines();
        lines.setup = 0.43f;
        String[] names = {"DUNGEON/ARTICLES/EFF01.CHR/C01TAME.CHR", "MAP/M06B/TEXTURE_012.PNG", "SND2/BGM_04.SOUND/BANK.JSON", "MAINCHR/C02_BASE.CHR/C02_BASE.MOT"};
        int next = 2;
        // The two next door, by the messages the hub would send.
        DemoRoom[] near = {new DemoRoom(21), new DemoRoom(22)};
        Bot[] theirs = {new Bot(0.6f, 3), new Bot(0.9f, 4)};
        for (int i = 0; i < 2; i++) start(near[i]);
        lines.meet(new int[]{8, 11}, 27, 24, true);
        for (int tick = 1; next < args.length; tick++) {
            if (tick % 20 == 0) {
                lines.log[lines.logged % DemoLines.LOG] = tick % 240 == 0 ? "> CONVERTING ASSETS IN PARALLEL" : (14000 + tick * 3) + "  " + names[tick / 20 % names.length];
                lines.logged++;
            }
            none.attack = room.stage == DemoRoom.Stage.TITLE && room.stageTime > 3;
            room.tick(room.stage == DemoRoom.Stage.PLAY ? bot.think(room) : none);
            for (int i = 0; i < 2; i++) {
                near[i].tick(theirs[i].think(near[i]));
                if (near[i].act == Act.DEAD) near[i].restart();
                if (tick % 6 == 0) lines.hear(i, near[i]);
            }
            lines.stepOthers();
            lines.setupSeconds = 190 + tick / 60f;
            lines.setup = 0.43f + tick * 0.00003f;
            lines.build(room, 16f / 9, tick / 60f); // every tick: the blade's trail needs it
            if (tick < Float.parseFloat(args[next]) * 60) continue;
            ImageIO.write(draw(lines, 1920, 1080), "png", new File(out, "demo-" + args[next] + ".png"));
            System.out.println(args[next] + ": " + room.act + " " + room.combo + " score " + room.score + " lines " + lines.lines);
            next++;
        }
    }

    /** Past the start screen. */
    private static void start(DemoRoom room) {
        DemoRoom.Input in = new DemoRoom.Input();
        room.open(false);
        while (room.stage != DemoRoom.Stage.PLAY) {
            in.attack = true;
            room.tick(in);
        }
    }

    static BufferedImage draw(DemoLines l, int width, int height) {
        BufferedImage image = new BufferedImage(width, height, BufferedImage.TYPE_INT_RGB);
        Graphics2D g = image.createGraphics();
        g.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);
        g.setComposite(AlphaComposite.SrcOver);
        for (int pass = 0; pass < 2; pass++) {
            g.setStroke(new BasicStroke(pass == 0 ? 7 : 2.2f, BasicStroke.CAP_ROUND, BasicStroke.JOIN_ROUND));
            for (int i = 0; i < l.lines; i++) {
                int at = i * DemoLines.EACH;
                float[] v = l.out;
                float alpha = (v[at + 5] + v[at + 11]) / 2 * (pass == 0 ? 0.18f : 1);
                g.setColor(new Color(v[at + 2], v[at + 3], v[at + 4], Math.max(0, Math.min(1, alpha))));
                g.draw(new Line2D.Float((v[at] + 1) / 2 * width, (1 - v[at + 1]) / 2 * height, (v[at + 6] + 1) / 2 * width, (1 - v[at + 7]) / 2 * height));
            }
        }
        return image;
    }

    /** Runs at what is nearest and hits it; the better it is, the more often it blocks, flips away and uses the rest. */
    static final class Bot {
        private final float skill;
        private final java.util.Random random;
        private final DemoRoom.Input in = new DemoRoom.Input();
        private int guard, hold, aim;

        Bot(float skill, long seed) {
            this.skill = skill;
            random = new java.util.Random(seed * 31 + 7);
        }

        DemoRoom.Input think(DemoRoom m) {
            in.moveX = in.moveY = 0;
            in.guardHeld = in.aimHeld = in.attackHeld = false;
            if (m.act == Act.DEAD) return in;
            if (m.hp < 24 && random.nextFloat() < skill * 0.05f) m.use(DemoRoom.BREAD);
            if (m.sword < 10 && random.nextFloat() < skill * 0.05f) m.use(DemoRoom.POWDER);
            for (DemoRoom.Enemy e : m.enemies) {
                if (e.alive && e.mood == DemoRoom.Mood.WIND && e.time > 0.35f && guard == 0 && random.nextFloat() < skill * 0.09f) guard = 22;
            }
            if (guard > 0) {
                guard--;
                in.guardHeld = true;
                return in;
            }
            if (hold > 0) {
                in.attackHeld = --hold > 0;
                return in;
            }
            int t = m.target;
            if (t < 0) return in;
            float dx = m.enemies[t].x - m.x, dz = m.enemies[t].z - m.z, d = (float) Math.hypot(dx, dz);
            float a = (float) Math.atan2(dx, dz) - m.camYaw;
            if (!m.locked && random.nextFloat() < skill * 0.03f) in.lock = true;
            if (aim > 0) {
                aim--;
                in.aimHeld = true;
                in.attack = aim % 18 == 5;
                return in;
            }
            if (d > 120 && m.armlet > 5 && random.nextFloat() < skill * 0.01f) aim = 60;
            if (d > 24) {
                in.moveX = (float) Math.sin(a);
                in.moveY = (float) Math.cos(a);
            }
            if (d < 30 && random.nextFloat() < 0.10f + 0.12f * skill) {
                in.attack = true;
                if (random.nextFloat() < 0.08f * skill) hold = 48;
            } else if (d > 45 && d < 90 && random.nextFloat() < 0.04f * skill) {
                in.attack = true;
            }
            return in;
        }
    }
}
