package org.themoonpeople.chronicletwo.demo;

import android.app.Activity;
import android.app.Presentation;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.view.Display;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;

/**
 * The install demo on the lower screen: the two items, used with a tap while the fight goes on, as on the game's own page,
 * the high scores and the group.
 */
final class DemoLower {
    private final Presentation screen;
    private final Page page;

    /** Null when there is no second display. */
    static DemoLower on(Activity activity, DemoView game) {
        for (Display display : activity.getSystemService(DisplayManager.class).getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            if (activity.getDisplay() != null && display.getDisplayId() == activity.getDisplay().getDisplayId()) continue;
            try {
                return new DemoLower(activity, display, game);
            } catch (WindowManager.InvalidDisplayException e) {
                return null; // it went away
            }
        }
        return null;
    }

    private DemoLower(Activity activity, Display display, DemoView game) {
        page = new Page(activity, game);
        screen = new Presentation(activity, display) {
            @Override
            protected void onCreate(Bundle state) {
                super.onCreate(state);
                // Never the focus: the controls stay with the top screen (CLAUDE.md constraint 5).
                getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_NOT_TOUCH_MODAL);
                setContentView(page);
            }
        };
        screen.show();
    }

    void refresh() {
        page.invalidate();
    }

    void close() {
        screen.dismiss();
    }

    private static final class Page extends View {
        private static final int GOLD = 0xffe8b64c, DIM = 0xff5a4a2a, PALE = 0xffd8e6ee;
        private static final String[] NAMES = {"BREAD", "REPAIR POWDER"}, HELP = {"Heals 24 HP", "Mends sword and armlet"};
        private final DemoView game;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private static final int ITEM_TOP = 90, ITEM_BOTTOM = 420, GROUP_TOP = 700, GROUP_BOTTOM = 800;
        private int pressed = -1; // an item, or 2 for the group's button

        Page(Context context, DemoView game) {
            super(context);
            this.game = game;
            setBackgroundColor(0xff000000);
            paint.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float w = getWidth(), h = getHeight(), u = h / 1080;
            synchronized (game) {
                DemoRoom room = game.room;
                words(canvas, "ITEMS: TAP ONE, THE FIGHT GOES ON", w / 2, 62 * u, 32 * u, GOLD);
                for (int i = 0; i < 2; i++) item(canvas, room, i, w, u);
                others(canvas, w, u);
                float y = 985 * u;
                words(canvas, game.lines.setupText, w / 2, y, 32 * u, game.lines.setupDone ? GOLD : PALE);
                if (game.lines.setup >= 0) {
                    float left = w * 0.06f, right = w * 0.94f;
                    paint.setStyle(Paint.Style.FILL);
                    paint.setColor(0xff1c2a30);
                    canvas.drawRect(left, y + 18 * u, right, y + 32 * u, paint);
                    paint.setColor(0xff60e8e0);
                    canvas.drawRect(left, y + 18 * u, left + (right - left) * Math.min(1, game.lines.setup), y + 32 * u, paint);
                }
                words(canvas, "START: leave the room", w / 2, 1060 * u, 24 * u, 0xff8090a0);
            }
        }

        private void item(Canvas canvas, DemoRoom room, int i, float w, float u) {
            float left = w * (0.05f + 0.465f * i), right = left + w * 0.435f, top = ITEM_TOP * u, bottom = ITEM_BOTTOM * u;
            boolean some = room.items[i] > 0;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(pressed == i ? 0xff3a3018 : 0xff0c0d12);
            canvas.drawRoundRect(left, top, right, bottom, 24 * u, 24 * u, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth((room.item == i ? 7 : 3) * u);
            paint.setColor(some ? GOLD : DIM);
            canvas.drawRoundRect(left, top, right, bottom, 24 * u, 24 * u, paint);
            float x = left + (right - left) * 0.30f, y = top + 130 * u;
            paint.setStrokeWidth(5 * u);
            paint.setColor(some ? (i == 0 ? 0xffffc860 : 0xff80d8ff) : DIM);
            if (i == 0) {
                canvas.drawOval(x - 90 * u, y - 50 * u, x + 90 * u, y + 50 * u, paint);
                for (int k = -1; k <= 1; k++) canvas.drawLine(x + (k * 42 - 12) * u, y + 24 * u, x + (k * 42 + 12) * u, y - 26 * u, paint);
            } else {
                canvas.drawLine(x - 60 * u, y + 60 * u, x + 60 * u, y + 60 * u, paint);
                canvas.drawLine(x - 60 * u, y + 60 * u, x - 26 * u, y - 26 * u, paint);
                canvas.drawLine(x + 60 * u, y + 60 * u, x + 26 * u, y - 26 * u, paint);
                canvas.drawLine(x - 42 * u, y - 26 * u, x + 42 * u, y - 26 * u, paint);
                canvas.drawLine(x - 26 * u, y - 26 * u, x - 42 * u, y - 64 * u, paint);
                canvas.drawLine(x + 26 * u, y - 26 * u, x + 42 * u, y - 64 * u, paint);
            }
            words(canvas, "x" + room.items[i], left + (right - left) * 0.76f, y + 24 * u, 72 * u, some ? 0xffffffff : DIM);
            words(canvas, NAMES[i], (left + right) / 2, bottom - 58 * u, 34 * u, some ? GOLD : DIM);
            words(canvas, HELP[i], (left + right) / 2, bottom - 22 * u, 24 * u, some ? PALE : DIM);
        }

        /** The scores, and which group this is, for a friend to come to. */
        private void others(Canvas canvas, float w, float u) {
            DemoOthers all = game.others;
            if (!all.connected) {
                words(canvas, "YOUR BEST: " + game.room.best, w / 2, 560 * u, 44 * u, PALE);
                String why = game.room.together == DemoRoom.Together.YES ? "Looking for neighbours..." : game.room.together == DemoRoom.Together.NO ? "Playing alone" : "";
                words(canvas, why, w / 2, 620 * u, 28 * u, 0xff8090a0);
                return;
            }
            words(canvas, "HIGH SCORES", w * 0.33f, 480 * u, 32 * u, GOLD);
            for (int i = 0; i < 8 && i < all.top.size(); i++) {
                DemoOthers.Row row = all.top.get(i);
                int colour = row.own ? 0xffffd24c : all.place == i + 1 ? 0xffffffff : 0xffa8dcd0;
                float y = (528 + i * 44) * u;
                paint.setTextSize(28 * u);
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(colour);
                paint.setTextAlign(Paint.Align.LEFT);
                canvas.drawText(i + 1 + "  " + row.name, w * 0.05f, y, paint);
                paint.setTextAlign(Paint.Align.RIGHT);
                canvas.drawText(row.said(), w * 0.62f, y, paint);
            }
            if (all.top.isEmpty()) words(canvas, "None yet. Be the first!", w * 0.33f, 560 * u, 28 * u, PALE);
            if (all.place > 0) words(canvas, "You: number " + all.place + " with " + all.placed, w * 0.33f, 905 * u, 28 * u, 0xffffffff);
            float x = w * 0.81f;
            words(canvas, "YOU ARE", x, 480 * u, 24 * u, 0xff8090a0);
            words(canvas, all.name, x, 520 * u, all.name.length() > 14 ? 24 * u : 28 * u, all.named ? 0xffffd24c : 0xffffffff);
            words(canvas, "GROUP " + all.group, x, 610 * u, 44 * u, GOLD);
            words(canvas, all.players + (all.players == 1 ? " player here" : " players here"), x, 654 * u, 26 * u, PALE);
            float left = w * 0.68f, right = w * 0.94f, top = GROUP_TOP * u, bottom = GROUP_BOTTOM * u;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(pressed == 2 ? 0xff3a3018 : 0xff0c0d12);
            canvas.drawRoundRect(left, top, right, bottom, 20 * u, 20 * u, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(3 * u);
            paint.setColor(all.nextGroup() >= 0 ? GOLD : DIM);
            canvas.drawRoundRect(left, top, right, bottom, 20 * u, 20 * u, paint);
            words(canvas, "CHANGE GROUP", x, (top + bottom) / 2 + 10 * u, 28 * u, all.nextGroup() >= 0 ? GOLD : DIM);
            words(canvas, "Meet a friend:", x, 850 * u, 24 * u, 0xff8090a0);
            words(canvas, "pick the same group", x, 882 * u, 24 * u, 0xff8090a0);
        }

        private void words(Canvas canvas, String text, float x, float y, float size, int colour) {
            paint.setStyle(Paint.Style.FILL);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTextSize(size);
            paint.setColor(colour);
            canvas.drawText(text, x, y, paint);
        }

        @Override
        public boolean onTouchEvent(MotionEvent event) {
            float y = event.getY() * 1080f / getHeight(), x = event.getX() / getWidth();
            int over = y > ITEM_TOP && y < ITEM_BOTTOM ? x < 0.5f ? 0 : 1 : y > GROUP_TOP && y < GROUP_BOTTOM && x > 0.66f ? 2 : -1;
            if (event.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = over;
            } else if (event.getAction() == MotionEvent.ACTION_UP) {
                if (over >= 0 && over == pressed) {
                    if (over == 2) game.changeGroup(); else game.use(over);
                }
                pressed = -1;
            } else if (event.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = -1;
            }
            invalidate();
            return true;
        }
    }
}
