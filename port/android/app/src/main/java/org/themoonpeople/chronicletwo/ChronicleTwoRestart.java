package org.themoonpeople.chronicletwo;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.util.Log;

/**
 * Starts the game in a process of its own after the disc was converted. The conversion takes up to 5 GB and its allocators keep
 * much of that; with the game's 2 GB on top, Android ended the first session of players whose Thor has less memory. This activity
 * lives in a second process (AndroidManifest.xml): it ends the first one, opens the game in a new one and goes.
 */
public final class ChronicleTwoRestart extends Activity {
    private static final String PID = "chronicle.restart.pid";

    static void game(Activity from, Intent game) {
        from.startActivity(new Intent(from, ChronicleTwoRestart.class)
                .putExtra(PID, Process.myPid())
                .putExtra(Intent.EXTRA_INTENT, game)
                .addFlags(Intent.FLAG_ACTIVITY_NO_ANIMATION));
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        int pid = getIntent().getIntExtra(PID, 0);
        Intent game = getIntent().getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
        if (pid > 0 && pid != Process.myPid()) {
            Process.killProcess(pid); // only this app's own can be
            ChronicleTwoCrashReport.expectedExit(this);
        }
        if (game != null) {
            Log.i("ChronicleTwo", "setup: the game starts in a new process");
            startActivity(game.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NO_ANIMATION));
        }
        finish();
        overridePendingTransition(0, 0);
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        Runtime.getRuntime().exit(0);
    }
}
