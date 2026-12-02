package org.qtproject.qt.android;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

// Emulator-only fixture. This class is never packaged in production APKs.
// It creates genuine Android MotionEvents with a batched fast corner and sends
// them into the same Qt adapter that QtWindow.onTouchEvent uses.
public final class KomaAndroidMotionTest {
    private static MotionEvent event(long down, long at, int action, float x, float y, float pressure) {
        MotionEvent.PointerProperties p = new MotionEvent.PointerProperties();
        p.id = 0;
        p.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerCoords c = coords(x, y, pressure);
        return MotionEvent.obtain(down, at, action, 1, new MotionEvent.PointerProperties[]{p},
                new MotionEvent.PointerCoords[]{c}, 0, 0, 1, 1, 1, 0,
                InputDevice.SOURCE_TOUCHSCREEN, 0);
    }

    private static MotionEvent.PointerCoords coords(float x, float y, float pressure) {
        MotionEvent.PointerCoords c = new MotionEvent.PointerCoords();
        c.x = x; c.y = y; c.pressure = pressure; c.size = 0.5f;
        c.touchMajor = 4.0f; c.touchMinor = 3.0f;
        return c;
    }

    public static boolean send(View window, float x, float y, float scale) {
        if (window == null || scale <= 0) return false;
        int id = window.getId();
        long t = SystemClock.uptimeMillis() - 200;
        MotionEvent down = event(t, t, MotionEvent.ACTION_DOWN, x, y, 0.3f);
        MotionEvent move = event(t, t + 8, MotionEvent.ACTION_MOVE, x + 10.25f * scale, y, 0.4f);
        move.addBatch(t + 16, new MotionEvent.PointerCoords[]{coords(x + 10.25f * scale, y + 18.75f * scale, 0.6f)}, 0);
        move.addBatch(t + 24, new MotionEvent.PointerCoords[]{coords(x + 25.5f * scale, y + 18.75f * scale, 0.8f)}, 0);
        MotionEvent up = event(t, t + 32, MotionEvent.ACTION_UP, x + 30.5f * scale, y + 18.75f * scale, 0.0f);
        try {
            if (move.getHistorySize() != 2) return false;
            QtInputDelegate.sendTouchEvent(down, id);
            QtInputDelegate.sendTouchEvent(move, id);
            QtInputDelegate.sendTouchEvent(up, id);
            long second = t + 48;
            MotionEvent down2 = event(second, second, MotionEvent.ACTION_DOWN, x + 45 * scale, y, 0.5f);
            MotionEvent cancel = event(second, second + 8, MotionEvent.ACTION_CANCEL, x + 45 * scale, y, 0.5f);
            try {
                QtInputDelegate.sendTouchEvent(down2, id);
                QtInputDelegate.sendTouchEvent(cancel, id);
            } finally { down2.recycle(); cancel.recycle(); }
            return true;
        } finally { down.recycle(); move.recycle(); up.recycle(); }
    }
}
