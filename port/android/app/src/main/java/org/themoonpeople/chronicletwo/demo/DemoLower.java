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

/** The install demo on the lower screen: the two items, used with a tap while the fight goes on, as on the game's own page. */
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
        private int pressed = -1;

        Page(Context context, DemoView game) {
            super(context);
            this.game = game;
            setBackgroundColor(0xff000000);
            paint.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        }

        @Override
        protected void onDraw(Canvas canvas) {
            float w = getWidth(), h = getHeight(), u = h / 1080;
            DemoRoom room = game.room;
            words(canvas, "ITEMS", w / 2, 110 * u, 56 * u, GOLD);
            words(canvas, "Tap one to use it. The fight goes on!", w / 2, 172 * u, 32 * u, PALE);
            for (int i = 0; i < 2; i++) {
                float left = w * (0.05f + 0.465f * i), right = left + w * 0.435f, top = 230 * u, bottom = 720 * u;
                boolean some = room.items[i] > 0;
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(pressed == i ? 0xff3a3018 : 0xff0c0d12);
                canvas.drawRoundRect(left, top, right, bottom, 24 * u, 24 * u, paint);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth((room.item == i ? 7 : 3) * u);
                paint.setColor(some ? GOLD : DIM);
                canvas.drawRoundRect(left, top, right, bottom, 24 * u, 24 * u, paint);
                float x = (left + right) / 2, y = top + 170 * u;
                paint.setStrokeWidth(5 * u);
                paint.setColor(some ? (i == 0 ? 0xffffc860 : 0xff80d8ff) : DIM);
                if (i == 0) {
                    canvas.drawOval(x - 110 * u, y - 60 * u, x + 110 * u, y + 60 * u, paint);
                    for (int k = -1; k <= 1; k++) canvas.drawLine(x + (k * 50 - 14) * u, y + 28 * u, x + (k * 50 + 14) * u, y - 30 * u, paint);
                } else {
                    canvas.drawLine(x - 70 * u, y + 70 * u, x + 70 * u, y + 70 * u, paint);
                    canvas.drawLine(x - 70 * u, y + 70 * u, x - 30 * u, y - 30 * u, paint);
                    canvas.drawLine(x + 70 * u, y + 70 * u, x + 30 * u, y - 30 * u, paint);
                    canvas.drawLine(x - 48 * u, y - 30 * u, x + 48 * u, y - 30 * u, paint);
                    canvas.drawLine(x - 30 * u, y - 30 * u, x - 48 * u, y - 76 * u, paint);
                    canvas.drawLine(x + 30 * u, y - 30 * u, x + 48 * u, y - 76 * u, paint);
                }
                words(canvas, "x" + room.items[i], x, y + 170 * u, 64 * u, some ? 0xffffffff : DIM);
                words(canvas, NAMES[i], x, y + 235 * u, 36 * u, some ? GOLD : DIM);
                words(canvas, HELP[i], x, y + 285 * u, 26 * u, some ? PALE : DIM);
            }
            words(canvas, game.lines.setupText, w / 2, 830 * u, 34 * u, game.lines.setupDone ? GOLD : PALE);
            if (game.lines.setup >= 0) {
                float left = w * 0.08f, right = w * 0.92f;
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xff1c2a30);
                canvas.drawRect(left, 860 * u, right, 876 * u, paint);
                paint.setColor(0xff60e8e0);
                canvas.drawRect(left, 860 * u, left + (right - left) * Math.min(1, game.lines.setup), 876 * u, paint);
            }
            words(canvas, "START: leave the room", w / 2, 960 * u, 28 * u, 0xff8090a0);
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
            float u = getHeight() / 1080f;
            boolean inside = event.getY() > 230 * u && event.getY() < 720 * u;
            int over = !inside ? -1 : event.getX() < getWidth() / 2f ? 0 : 1;
            if (event.getAction() == MotionEvent.ACTION_DOWN) {
                pressed = over;
            } else if (event.getAction() == MotionEvent.ACTION_UP) {
                if (over >= 0 && over == pressed) game.use(over);
                pressed = -1;
            } else if (event.getAction() == MotionEvent.ACTION_CANCEL) {
                pressed = -1;
            }
            invalidate();
            return true;
        }
    }
}
